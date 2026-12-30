#include "net.h"
#include "heap.h"
#include "pit.h"
#include "io.h"
#include "string.h"
#include "serial.h"

#define TCP_FLAG_FIN  0x01
#define TCP_FLAG_SYN  0x02
#define TCP_FLAG_RST  0x04
#define TCP_FLAG_PSH  0x08
#define TCP_FLAG_ACK  0x10

#define TCP_RX_BUF_SZ 65536
#define TCP_MSS       1460

typedef enum {
    TCP_CLOSED = 0,
    TCP_SYN_SENT,
    TCP_ESTABLISHED,
    TCP_CLOSE_WAIT,
    TCP_FIN_WAIT_1,
    TCP_FIN_WAIT_2,
    TCP_LAST_ACK,
    TCP_TIME_WAIT
} tcp_state_t;

typedef struct PACKED {
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t seq;
    uint32_t ack;
    uint8_t  off_res;
    uint8_t  flags;
    uint16_t window;
    uint16_t checksum;
    uint16_t urgent;
} tcp_hdr_t;

typedef struct {
    bool        used;
    tcp_state_t state;
    uint32_t    remote_ip;
    uint16_t    local_port;
    uint16_t    remote_port;
    uint32_t    snd_nxt;
    uint32_t    snd_una;
    uint32_t    rcv_nxt;
    uint8_t    *rx_buf;
    size_t      rx_head;
    size_t      rx_tail;
    size_t      rx_count;
    bool        remote_fin;
    bool        reset;
    uint64_t    last_tx_ms;
    uint8_t     last_flags;
    uint8_t     tx_retry_buf[TCP_MSS];
    size_t      tx_retry_len;
    int         retries;
} tcp_conn_t;

static tcp_conn_t g_conns[MAX_TCP_CONNS];
static uint16_t   g_next_port = 50000;

static const char *tcp_state_str(tcp_state_t st) {
    switch (st) {
        case TCP_SYN_SENT:    return "SYN_SENT";
        case TCP_ESTABLISHED: return "ESTAB";
        case TCP_CLOSE_WAIT:  return "CLOSE_WAIT";
        case TCP_FIN_WAIT_1:  return "FIN_WAIT1";
        case TCP_FIN_WAIT_2:  return "FIN_WAIT2";
        case TCP_LAST_ACK:    return "LAST_ACK";
        case TCP_TIME_WAIT:   return "TIME_WAIT";
        default:              return "CLOSED";
    }
}

void tcp_init(void) {
    memset(g_conns, 0, sizeof(g_conns));
}

static bool tcp_send_seg(tcp_conn_t *c, uint8_t flags, const void *data, size_t len, uint32_t seq) {
    if (len > TCP_MSS) return false;
    uint8_t pkt[20 + TCP_MSS];
    tcp_hdr_t *th = (tcp_hdr_t *)pkt;
    th->src_port = htons(c->local_port);
    th->dst_port = htons(c->remote_port);
    th->seq      = htonl(seq);
    th->ack      = htonl(c->rcv_nxt);
    th->off_res  = 0x50; /* 20-byte header */
    th->flags    = flags;
    size_t free_win = (c->rx_count < TCP_RX_BUF_SZ) ? (TCP_RX_BUF_SZ - c->rx_count) : 0;
    if (free_win > 65535) free_win = 65535;
    th->window   = htons((uint16_t)free_win);
    th->checksum = 0;
    th->urgent   = 0;

    if (data && len > 0) memcpy(pkt + 20, data, len);

    uint32_t src_ip = (c->remote_ip == NET_IP(127, 0, 0, 1))
                      ? NET_IP(127, 0, 0, 1) : net_get_state()->ip;
    th->checksum = net_transport_checksum(src_ip, c->remote_ip, IP_PROTO_TCP, pkt, 20 + len);
    return net_ipv4_send(c->remote_ip, IP_PROTO_TCP, pkt, 20 + len);
}

static void rx_enqueue(tcp_conn_t *c, const uint8_t *data, size_t len) {
    if (!c->rx_buf) return;
    for (size_t i = 0; i < len && c->rx_count < TCP_RX_BUF_SZ; i++) {
        c->rx_buf[c->rx_head] = data[i];
        c->rx_head = (c->rx_head + 1) % TCP_RX_BUF_SZ;
        c->rx_count++;
    }
}

void tcp_rx(uint32_t src_ip, uint32_t dst_ip, const uint8_t *data, size_t len) {
    UNUSED(dst_ip);
    if (len < 20) return;
    const tcp_hdr_t *th = (const tcp_hdr_t *)data;
    size_t hdr_len = (size_t)((th->off_res >> 4) & 0x0FU) * 4U;
    if (hdr_len < 20 || hdr_len > len) return;

    uint16_t src_port = ntohs(th->src_port);
    uint16_t dst_port = ntohs(th->dst_port);
    uint32_t seq      = ntohl(th->seq);
    uint32_t ack      = ntohl(th->ack);
    uint8_t  flags    = th->flags;
    const uint8_t *payload = data + hdr_len;
    size_t plen = len - hdr_len;

    tcp_conn_t *c = NULL;
    for (int i = 0; i < MAX_TCP_CONNS; i++) {
        if (g_conns[i].used && g_conns[i].remote_ip == src_ip &&
            g_conns[i].remote_port == src_port && g_conns[i].local_port == dst_port) {
            c = &g_conns[i];
            break;
        }
    }
    if (!c) return;

    if (flags & TCP_FLAG_RST) {
        c->reset = true;
        c->state = TCP_CLOSED;
        return;
    }

    if (c->state == TCP_SYN_SENT) {
        if ((flags & (TCP_FLAG_SYN | TCP_FLAG_ACK)) == (TCP_FLAG_SYN | TCP_FLAG_ACK)) {
            if (ack == c->snd_nxt) {
                c->snd_una = ack;
                c->rcv_nxt = seq + 1;
                c->state   = TCP_ESTABLISHED;
                c->retries = 0;
                c->tx_retry_len = 0;
                tcp_send_seg(c, TCP_FLAG_ACK, NULL, 0, c->snd_nxt);
            }
        }
        return;
    }

    /* Update acknowledged sequence */
    if ((flags & TCP_FLAG_ACK) && (int32_t)(ack - c->snd_una) > 0) {
        c->snd_una = ack;
        if (c->snd_una == c->snd_nxt) {
            c->tx_retry_len = 0;
            c->retries = 0;
        }
        if (c->state == TCP_FIN_WAIT_1 && c->snd_una == c->snd_nxt) {
            c->state = TCP_FIN_WAIT_2;
        } else if (c->state == TCP_LAST_ACK && c->snd_una == c->snd_nxt) {
            c->state = TCP_CLOSED;
        }
    }

    bool need_ack = false;

    /* Handle payload BEFORE FIN so combined PSH+ACK+FIN never loses HTTP body */
    if (plen > 0 && (c->state == TCP_ESTABLISHED || c->state == TCP_FIN_WAIT_1 || c->state == TCP_FIN_WAIT_2)) {
        if (seq == c->rcv_nxt) {
            size_t avail = TCP_RX_BUF_SZ - c->rx_count;
            size_t take = MIN(plen, avail);
            rx_enqueue(c, payload, take);
            c->rcv_nxt += (uint32_t)take;
            need_ack = true;
        } else if ((int32_t)(seq - c->rcv_nxt) < 0 && (int32_t)(seq + (uint32_t)plen - c->rcv_nxt) > 0) {
            size_t skip = (size_t)(c->rcv_nxt - seq);
            size_t rem  = plen - skip;
            size_t avail = TCP_RX_BUF_SZ - c->rx_count;
            size_t take = MIN(rem, avail);
            rx_enqueue(c, payload + skip, take);
            c->rcv_nxt += (uint32_t)take;
            need_ack = true;
        } else {
            need_ack = true; /* Out-of-order: ACK current rcv_nxt to trigger fast resend */
        }
    }

    if (flags & TCP_FLAG_FIN) {
        uint32_t fin_seq = seq + (uint32_t)plen;
        if (fin_seq == c->rcv_nxt) {
            c->rcv_nxt += 1;
            c->remote_fin = true;
            need_ack = true;
            if (c->state == TCP_ESTABLISHED) c->state = TCP_CLOSE_WAIT;
            else if (c->state == TCP_FIN_WAIT_1 || c->state == TCP_FIN_WAIT_2) c->state = TCP_TIME_WAIT;
        } else {
            need_ack = true;
        }
    }

    if (need_ack) {
        tcp_send_seg(c, TCP_FLAG_ACK, NULL, 0, c->snd_nxt);
    }
}

void tcp_tick(void) {
    uint64_t now = pit_get_uptime_ms();
    for (int i = 0; i < MAX_TCP_CONNS; i++) {
        tcp_conn_t *c = &g_conns[i];
        if (!c->used) continue;

        if (c->state == TCP_SYN_SENT && now >= c->last_tx_ms + 600ULL) {
            if (c->retries < 4) {
                c->retries++;
                c->last_tx_ms = now;
                tcp_send_seg(c, TCP_FLAG_SYN, NULL, 0, c->snd_una);
            } else {
                c->state = TCP_CLOSED;
                c->reset = true;
            }
        } else if (c->state == TCP_ESTABLISHED && c->snd_una != c->snd_nxt &&
                   c->tx_retry_len > 0 && now >= c->last_tx_ms + 600ULL) {
            if (c->retries < 4) {
                c->retries++;
                c->last_tx_ms = now;
                tcp_send_seg(c, c->last_flags, c->tx_retry_buf, c->tx_retry_len, c->snd_una);
            } else {
                c->state = TCP_CLOSED;
                c->reset = true;
            }
        }
    }
}

int tcp_connect(uint32_t dst_ip, uint16_t dst_port, uint32_t timeout_ms) {
    int slot = -1;
    for (int i = 0; i < MAX_TCP_CONNS; i++) {
        if (!g_conns[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;

    uint8_t *rx_buf = (uint8_t *)kmalloc(TCP_RX_BUF_SZ);
    if (!rx_buf) return -1;

    tcp_conn_t *c = &g_conns[slot];
    memset(c, 0, sizeof(*c));
    c->used        = true;
    c->state       = TCP_SYN_SENT;
    c->remote_ip   = dst_ip;
    c->remote_port = dst_port;
    c->local_port  = g_next_port++;
    if (g_next_port < 50000) g_next_port = 50000;
    c->snd_una     = 0x4D490000U ^ (uint32_t)pit_get_ticks() ^ ((uint32_t)slot << 8);
    c->snd_nxt     = c->snd_una + 1;
    c->rx_buf      = rx_buf;
    c->last_tx_ms  = pit_get_uptime_ms();

    if (!tcp_send_seg(c, TCP_FLAG_SYN, NULL, 0, c->snd_una)) {
        kfree(rx_buf);
        memset(c, 0, sizeof(*c));
        return -1;
    }

    uint64_t deadline = pit_get_uptime_ms() + timeout_ms;
    while (pit_get_uptime_ms() < deadline) {
        net_poll();
        if (c->state == TCP_ESTABLISHED) return slot;
        if (c->state == TCP_CLOSED || c->reset) break;
        cpu_relax();
    }

    kfree(rx_buf);
    memset(c, 0, sizeof(*c));
    return -1;
}

int tcp_send(int id, const void *data, size_t len) {
    if (id < 0 || id >= MAX_TCP_CONNS || !g_conns[id].used) return -1;
    tcp_conn_t *c = &g_conns[id];
    if (c->state != TCP_ESTABLISHED && c->state != TCP_CLOSE_WAIT) return -1;

    const uint8_t *p = (const uint8_t *)data;
    size_t sent = 0;
    while (sent < len) {
        size_t chunk = MIN(len - sent, (size_t)TCP_MSS);
        uint32_t seq = c->snd_nxt;
        c->snd_una = seq;
        c->snd_nxt = seq + (uint32_t)chunk;
        c->last_flags = TCP_FLAG_ACK | TCP_FLAG_PSH;
        memcpy(c->tx_retry_buf, p + sent, chunk);
        c->tx_retry_len = chunk;
        c->retries = 0;
        c->last_tx_ms = pit_get_uptime_ms();

        if (!tcp_send_seg(c, c->last_flags, p + sent, chunk, seq)) {
            return (sent > 0) ? (int)sent : -1;
        }

        /* Wait for peer ACK of chunk */
        uint64_t deadline = pit_get_uptime_ms() + 3000ULL;
        while (c->snd_una != c->snd_nxt) {
            net_poll();
            if (c->reset || c->state == TCP_CLOSED) {
                return (sent > 0) ? (int)sent : -1;
            }
            if (pit_get_uptime_ms() >= deadline) {
                return (sent > 0) ? (int)sent : -1;
            }
            cpu_relax();
        }
        sent += chunk;
    }
    return (int)sent;
}

int tcp_recv(int id, void *buf, size_t max_len, uint32_t timeout_ms) {
    if (id < 0 || id >= MAX_TCP_CONNS || !g_conns[id].used || !buf || max_len == 0) return -1;
    tcp_conn_t *c = &g_conns[id];
    uint8_t *out = (uint8_t *)buf;
    uint64_t deadline = pit_get_uptime_ms() + timeout_ms;

    for (;;) {
        net_poll();
        if (c->rx_count > 0) {
            size_t n = MIN(max_len, c->rx_count);
            for (size_t i = 0; i < n; i++) {
                out[i] = c->rx_buf[c->rx_tail];
                c->rx_tail = (c->rx_tail + 1) % TCP_RX_BUF_SZ;
            }
            c->rx_count -= n;
            return (int)n;
        }
        if (c->remote_fin || c->state == TCP_CLOSE_WAIT || c->state == TCP_CLOSED) {
            return 0; /* Clean EOF after all buffered bytes drained */
        }
        if (c->reset) return -1;
        if (pit_get_uptime_ms() >= deadline) return -1;
        cpu_relax();
    }
}

void tcp_close(int id) {
    if (id < 0 || id >= MAX_TCP_CONNS || !g_conns[id].used) return;
    tcp_conn_t *c = &g_conns[id];
    if (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT) {
        c->state = (c->state == TCP_CLOSE_WAIT) ? TCP_LAST_ACK : TCP_FIN_WAIT_1;
        uint32_t seq = c->snd_nxt;
        c->snd_nxt += 1;
        tcp_send_seg(c, TCP_FLAG_FIN | TCP_FLAG_ACK, NULL, 0, seq);
        uint64_t deadline = pit_get_uptime_ms() + 300ULL;
        while (pit_get_uptime_ms() < deadline) {
            net_poll();
            if (c->state == TCP_CLOSED || c->state == TCP_TIME_WAIT) break;
            cpu_relax();
        }
    }
    if (c->rx_buf) kfree(c->rx_buf);
    memset(c, 0, sizeof(*c));
}

int tcp_list_sockets(tcp_sock_info_t *out, int max_count) {
    if (!out || max_count <= 0) return 0;
    int n = 0;
    for (int i = 0; i < MAX_TCP_CONNS && n < max_count; i++) {
        if (!g_conns[i].used) continue;
        out[n].id          = i;
        out[n].state       = tcp_state_str(g_conns[i].state);
        out[n].local_ip    = net_get_state()->ip;
        out[n].local_port  = g_conns[i].local_port;
        out[n].remote_ip   = g_conns[i].remote_ip;
        out[n].remote_port = g_conns[i].remote_port;
        n++;
    }
    return n;
}
