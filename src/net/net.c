#include "net.h"
#include "netdev.h"
#include "heap.h"
#include "pit.h"
#include "io.h"
#include "string.h"
#include "serial.h"

#define UDP_MAX_SOCKS  16
#define UDP_QUEUE_LEN  4
#define UDP_MAX_PKT    1500

typedef struct PACKED {
    uint8_t  dst[6];
    uint8_t  src[6];
    uint16_t eth_type;
} eth_hdr_t;

typedef struct PACKED {
    uint16_t htype;
    uint16_t ptype;
    uint8_t  hlen;
    uint8_t  plen;
    uint16_t oper;
    uint8_t  sha[6];
    uint32_t spa;
    uint8_t  tha[6];
    uint32_t tpa;
} arp_pkt_t;

typedef struct PACKED {
    uint8_t  ver_ihl;
    uint8_t  tos;
    uint16_t total_len;
    uint16_t id;
    uint16_t flags_frag;
    uint8_t  ttl;
    uint8_t  proto;
    uint16_t checksum;
    uint32_t src_ip;
    uint32_t dst_ip;
} ipv4_hdr_t;

typedef struct PACKED {
    uint8_t  type;
    uint8_t  code;
    uint16_t checksum;
    uint16_t id;
    uint16_t seq;
} icmp_hdr_t;

typedef struct PACKED {
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t len;
    uint16_t checksum;
} udp_hdr_t;

typedef struct {
    uint32_t src_ip;
    uint16_t src_port;
    uint16_t len;
    uint8_t  data[UDP_MAX_PKT];
} udp_dgram_t;

typedef struct {
    bool         used;
    uint16_t     port;
    uint32_t     head;
    uint32_t     tail;
    uint32_t     count;
    udp_dgram_t *queue;
} udp_sock_t;

static netdev_t    g_netdev;
static bool        g_has_netdev = false;
static net_state_t g_net;
static arp_entry_t g_arp[ARP_CACHE_MAX];
static uint16_t    g_ip_id = 1;
static uint16_t    g_ephem_port = 49152;
static udp_sock_t  g_udp[UDP_MAX_SOCKS];

static volatile bool     g_ping_got = false;
static volatile uint16_t g_ping_id  = 0;
static volatile uint16_t g_ping_seq = 0;

static const uint8_t BROADCAST_MAC[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

bool netdev_init(void) {
    memset(&g_netdev, 0, sizeof(g_netdev));
    if (e1000_probe_and_init(&g_netdev)) {
        g_has_netdev = true;
        return true;
    }
    if (rtl8139_probe_and_init(&g_netdev)) {
        g_has_netdev = true;
        return true;
    }
    g_has_netdev = false;
    klog("[NET] No supported Ethernet NIC detected (supports Intel e1000 / Realtek RTL8139)");
    return false;
}

netdev_t *netdev_get(void) {
    return g_has_netdev ? &g_netdev : NULL;
}

void net_ip_to_str(uint32_t ip, char *out, size_t sz) {
    if (!out || sz == 0) return;
    snprintf(out, sz, "%u.%u.%u.%u",
             (unsigned)(ip & 0xFFU),
             (unsigned)((ip >> 8) & 0xFFU),
             (unsigned)((ip >> 16) & 0xFFU),
             (unsigned)((ip >> 24) & 0xFFU));
}

bool net_str_to_ip(const char *s, uint32_t *out) {
    if (!s || !out) return false;
    uint32_t octets[4];
    const char *p = s;
    for (int i = 0; i < 4; i++) {
        if (*p < '0' || *p > '9') return false;
        uint32_t val = 0;
        while (*p >= '0' && *p <= '9') {
            val = val * 10 + (uint32_t)(*p - '0');
            if (val > 255) return false;
            p++;
        }
        octets[i] = val;
        if (i < 3) {
            if (*p != '.') return false;
            p++;
        }
    }
    if (*p != '\0') return false;
    *out = NET_IP(octets[0], octets[1], octets[2], octets[3]);
    return true;
}

uint16_t net_checksum(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0;
    while (len > 1) {
        uint16_t w = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
        sum += w;
        p += 2;
        len -= 2;
    }
    if (len == 1) {
        sum += (uint16_t)p[0];
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFU) + (sum >> 16);
    }
    return (uint16_t)(~sum & 0xFFFFU);
}

uint16_t net_transport_checksum(uint32_t src_ip, uint32_t dst_ip, uint8_t proto,
                                const void *data, size_t len) {
    uint32_t sum = 0;
    const uint8_t *s = (const uint8_t *)&src_ip;
    const uint8_t *d = (const uint8_t *)&dst_ip;
    sum += (uint16_t)s[0] | ((uint16_t)s[1] << 8);
    sum += (uint16_t)s[2] | ((uint16_t)s[3] << 8);
    sum += (uint16_t)d[0] | ((uint16_t)d[1] << 8);
    sum += (uint16_t)d[2] | ((uint16_t)d[3] << 8);
    sum += (uint16_t)((uint16_t)proto << 8);
    uint16_t nlen = htons((uint16_t)len);
    sum += nlen;

    const uint8_t *p = (const uint8_t *)data;
    size_t rem = len;
    while (rem > 1) {
        uint16_t w = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
        sum += w;
        p += 2;
        rem -= 2;
    }
    if (rem == 1) {
        sum += (uint16_t)p[0];
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFU) + (sum >> 16);
    }
    return (uint16_t)(~sum & 0xFFFFU);
}

static void arp_update(uint32_t ip, const uint8_t mac[6]) {
    if (ip == 0) return;
    for (int i = 0; i < ARP_CACHE_MAX; i++) {
        if (g_arp[i].valid && g_arp[i].ip == ip) {
            memcpy(g_arp[i].mac, mac, 6);
            return;
        }
    }
    for (int i = 0; i < ARP_CACHE_MAX; i++) {
        if (!g_arp[i].valid) {
            g_arp[i].valid = true;
            g_arp[i].ip = ip;
            memcpy(g_arp[i].mac, mac, 6);
            return;
        }
    }
    /* Overwrite slot 0 when full */
    g_arp[0].ip = ip;
    memcpy(g_arp[0].mac, mac, 6);
    g_arp[0].valid = true;
}

int arp_get_table(arp_entry_t *out, int max_count) {
    if (!out || max_count <= 0) return 0;
    int n = 0;
    for (int i = 0; i < ARP_CACHE_MAX && n < max_count; i++) {
        if (g_arp[i].valid) out[n++] = g_arp[i];
    }
    return n;
}

bool net_eth_send(const uint8_t dst_mac[6], uint16_t eth_type,
                  const void *payload, size_t len) {
    if (!g_has_netdev || !payload || len > 1500) return false;
    uint8_t frame[1514];
    eth_hdr_t *eth = (eth_hdr_t *)frame;
    memcpy(eth->dst, dst_mac, 6);
    memcpy(eth->src, g_net.mac, 6);
    eth->eth_type = htons(eth_type);
    memcpy(frame + sizeof(eth_hdr_t), payload, len);
    size_t total = sizeof(eth_hdr_t) + len;
    if (g_netdev.send(frame, total)) {
        g_net.tx_packets++;
        g_net.tx_bytes += total;
        return true;
    }
    return false;
}

static void arp_send_packet(uint16_t oper, uint32_t target_ip, const uint8_t target_mac[6]) {
    arp_pkt_t pkt;
    pkt.htype = htons(1);
    pkt.ptype = htons(ETH_TYPE_IP);
    pkt.hlen  = 6;
    pkt.plen  = 4;
    pkt.oper  = htons(oper);
    memcpy(pkt.sha, g_net.mac, 6);
    pkt.spa   = g_net.ip;
    memcpy(pkt.tha, target_mac, 6);
    pkt.tpa   = target_ip;
    net_eth_send(oper == 1 ? BROADCAST_MAC : target_mac, ETH_TYPE_ARP, &pkt, sizeof(pkt));
}

bool arp_resolve(uint32_t ip, uint8_t mac_out[6]) {
    if (ip == 0xFFFFFFFFU) {
        memcpy(mac_out, BROADCAST_MAC, 6);
        return true;
    }
    if (ip == g_net.ip) {
        memcpy(mac_out, g_net.mac, 6);
        return true;
    }
    for (int i = 0; i < ARP_CACHE_MAX; i++) {
        if (g_arp[i].valid && g_arp[i].ip == ip) {
            memcpy(mac_out, g_arp[i].mac, 6);
            return true;
        }
    }
    if (!g_has_netdev) return false;

    uint8_t zero_mac[6] = {0};
    for (int attempt = 0; attempt < 3; attempt++) {
        arp_send_packet(1, ip, zero_mac);
        uint64_t deadline = pit_get_uptime_ms() + 300ULL;
        while (pit_get_uptime_ms() < deadline) {
            net_poll();
            for (int i = 0; i < ARP_CACHE_MAX; i++) {
                if (g_arp[i].valid && g_arp[i].ip == ip) {
                    memcpy(mac_out, g_arp[i].mac, 6);
                    return true;
                }
            }
            cpu_relax();
        }
    }
    return false;
}

static void arp_rx(const uint8_t *data, size_t len) {
    if (len < sizeof(arp_pkt_t)) return;
    const arp_pkt_t *arp = (const arp_pkt_t *)data;
    if (ntohs(arp->htype) != 1 || ntohs(arp->ptype) != ETH_TYPE_IP) return;

    uint16_t oper = ntohs(arp->oper);
    arp_update(arp->spa, arp->sha);

    if (oper == 1 && g_net.ip != 0 && arp->tpa == g_net.ip) {
        arp_send_packet(2, arp->spa, arp->sha);
    }
}

static void icmp_rx(uint32_t src_ip, const uint8_t *data, size_t len) {
    if (len < sizeof(icmp_hdr_t)) return;
    const icmp_hdr_t *ic = (const icmp_hdr_t *)data;

    if (ic->type == 8 && ic->code == 0) {
        /* Echo Request -> send Echo Reply */
        uint8_t reply[1480];
        if (len > sizeof(reply)) return;
        memcpy(reply, data, len);
        icmp_hdr_t *rh = (icmp_hdr_t *)reply;
        rh->type = 0;
        rh->code = 0;
        rh->checksum = 0;
        rh->checksum = net_checksum(reply, len);
        net_ipv4_send(src_ip, IP_PROTO_ICMP, reply, len);
    } else if (ic->type == 0 && ic->code == 0) {
        if (ntohs(ic->id) == g_ping_id && ntohs(ic->seq) == g_ping_seq) {
            g_ping_got = true;
        }
    }
}

static void ipv4_rx(const uint8_t *data, size_t len) {
    if (len < sizeof(ipv4_hdr_t)) return;
    const ipv4_hdr_t *ip = (const ipv4_hdr_t *)data;
    uint8_t ver = (ip->ver_ihl >> 4) & 0x0FU;
    uint8_t ihl = (ip->ver_ihl & 0x0FU) * 4U;
    if (ver != 4 || ihl < 20 || ihl > len) return;

    uint16_t total = ntohs(ip->total_len);
    if (total < ihl || total > len) return;

    const uint8_t *payload = data + ihl;
    size_t plen = (size_t)(total - ihl);

    switch (ip->proto) {
        case IP_PROTO_ICMP: icmp_rx(ip->src_ip, payload, plen); break;
        case IP_PROTO_UDP:  udp_rx(ip->src_ip, ip->dst_ip, payload, plen); break;
        case IP_PROTO_TCP:  tcp_rx(ip->src_ip, ip->dst_ip, payload, plen); break;
        default: break;
    }
}

static void eth_rx(const uint8_t *frame, size_t len) {
    if (len < sizeof(eth_hdr_t)) return;
    g_net.rx_packets++;
    g_net.rx_bytes += len;

    const eth_hdr_t *eth = (const eth_hdr_t *)frame;
    uint16_t type = ntohs(eth->eth_type);
    const uint8_t *payload = frame + sizeof(eth_hdr_t);
    size_t plen = len - sizeof(eth_hdr_t);

    if (type == ETH_TYPE_ARP) {
        arp_rx(payload, plen);
    } else if (type == ETH_TYPE_IP) {
        ipv4_rx(payload, plen);
    }
}

bool net_ipv4_send(uint32_t dst_ip, uint8_t proto, const void *payload, size_t len) {
    if (!payload || len > 1480) return false;

    uint8_t pkt[1500];
    ipv4_hdr_t *ip = (ipv4_hdr_t *)pkt;
    ip->ver_ihl    = 0x45;
    ip->tos        = 0;
    ip->total_len  = htons((uint16_t)(sizeof(ipv4_hdr_t) + len));
    ip->id         = htons(g_ip_id++);
    ip->flags_frag = 0;
    ip->ttl        = 64;
    ip->proto      = proto;
    ip->checksum   = 0;
    ip->src_ip     = (dst_ip == NET_IP(127, 0, 0, 1)) ? NET_IP(127, 0, 0, 1) : g_net.ip;
    ip->dst_ip     = dst_ip;
    ip->checksum   = net_checksum(ip, sizeof(ipv4_hdr_t));
    memcpy(pkt + sizeof(ipv4_hdr_t), payload, len);

    /* Loopback shortcut */
    if (dst_ip == NET_IP(127, 0, 0, 1)) {
        ipv4_rx(pkt, sizeof(ipv4_hdr_t) + len);
        return true;
    }

    if (!g_has_netdev) return false;

    uint8_t dst_mac[6];
    if (dst_ip == 0xFFFFFFFFU) {
        memcpy(dst_mac, BROADCAST_MAC, 6);
    } else {
        uint32_t next_hop = dst_ip;
        if (g_net.netmask != 0 && (dst_ip & g_net.netmask) != (g_net.ip & g_net.netmask)) {
            next_hop = g_net.gateway;
        }
        if (next_hop == 0 || !arp_resolve(next_hop, dst_mac)) {
            return false;
        }
    }

    return net_eth_send(dst_mac, ETH_TYPE_IP, pkt, sizeof(ipv4_hdr_t) + len);
}

bool net_ping(uint32_t dst_ip, uint16_t seq, uint32_t *rtt_ms, uint32_t timeout_ms) {
    uint8_t buf[64];
    memset(buf, 0, sizeof(buf));
    icmp_hdr_t *ic = (icmp_hdr_t *)buf;
    ic->type = 8;
    ic->code = 0;
    ic->id   = htons(0x4D47U);
    ic->seq  = htons(seq);
    memcpy(buf + sizeof(icmp_hdr_t), "MIGUEL-OS-PING-PAYLOAD-123456789", 32);
    ic->checksum = 0;
    ic->checksum = net_checksum(buf, sizeof(icmp_hdr_t) + 32);

    g_ping_id  = 0x4D47U;
    g_ping_seq = seq;
    g_ping_got = false;

    uint64_t t0 = pit_get_uptime_ms();
    if (!net_ipv4_send(dst_ip, IP_PROTO_ICMP, buf, sizeof(icmp_hdr_t) + 32)) {
        return false;
    }

    uint64_t deadline = t0 + timeout_ms;
    while (pit_get_uptime_ms() < deadline) {
        net_poll();
        if (g_ping_got) {
            if (rtt_ms) *rtt_ms = (uint32_t)(pit_get_uptime_ms() - t0);
            return true;
        }
        cpu_relax();
    }
    return false;
}

int udp_bind(uint16_t port) {
    int slot = -1;
    for (int i = 0; i < UDP_MAX_SOCKS; i++) {
        if (!g_udp[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;

    udp_dgram_t *q = (udp_dgram_t *)kcalloc(UDP_QUEUE_LEN, sizeof(udp_dgram_t));
    if (!q) return -1;

    if (port == 0) {
        port = g_ephem_port++;
        if (g_ephem_port < 49152) g_ephem_port = 49152;
    }
    g_udp[slot].used  = true;
    g_udp[slot].port  = port;
    g_udp[slot].head  = 0;
    g_udp[slot].tail  = 0;
    g_udp[slot].count = 0;
    g_udp[slot].queue = q;
    return slot;
}

void udp_unbind(int id) {
    if (id < 0 || id >= UDP_MAX_SOCKS || !g_udp[id].used) return;
    if (g_udp[id].queue) kfree(g_udp[id].queue);
    memset(&g_udp[id], 0, sizeof(g_udp[id]));
}

bool udp_send(int id, uint32_t dst_ip, uint16_t dst_port, const void *data, size_t len) {
    if (id < 0 || id >= UDP_MAX_SOCKS || !g_udp[id].used || len > 1472) return false;
    uint8_t pkt[1480];
    udp_hdr_t *uh = (udp_hdr_t *)pkt;
    uh->src_port = htons(g_udp[id].port);
    uh->dst_port = htons(dst_port);
    uh->len      = htons((uint16_t)(sizeof(udp_hdr_t) + len));
    uh->checksum = 0;
    if (data && len > 0) memcpy(pkt + sizeof(udp_hdr_t), data, len);
    uint32_t src_ip = (dst_ip == NET_IP(127, 0, 0, 1)) ? NET_IP(127, 0, 0, 1) : g_net.ip;
    uh->checksum = net_transport_checksum(src_ip, dst_ip, IP_PROTO_UDP, pkt, sizeof(udp_hdr_t) + len);
    return net_ipv4_send(dst_ip, IP_PROTO_UDP, pkt, sizeof(udp_hdr_t) + len);
}

void udp_rx(uint32_t src_ip, uint32_t dst_ip, const uint8_t *data, size_t len) {
    UNUSED(dst_ip);
    if (len < sizeof(udp_hdr_t)) return;
    const udp_hdr_t *uh = (const udp_hdr_t *)data;
    uint16_t dst_port = ntohs(uh->dst_port);
    uint16_t src_port = ntohs(uh->src_port);
    uint16_t ulen = ntohs(uh->len);
    if (ulen < sizeof(udp_hdr_t) || ulen > len) return;
    size_t plen = (size_t)(ulen - sizeof(udp_hdr_t));
    if (plen > UDP_MAX_PKT) plen = UDP_MAX_PKT;

    for (int i = 0; i < UDP_MAX_SOCKS; i++) {
        if (g_udp[i].used && g_udp[i].port == dst_port && g_udp[i].count < UDP_QUEUE_LEN) {
            udp_dgram_t *dg = &g_udp[i].queue[g_udp[i].head];
            dg->src_ip = src_ip;
            dg->src_port = src_port;
            dg->len = (uint16_t)plen;
            memcpy(dg->data, data + sizeof(udp_hdr_t), plen);
            g_udp[i].head = (g_udp[i].head + 1) % UDP_QUEUE_LEN;
            g_udp[i].count++;
        }
    }
}

int udp_recv_timeout(int id, void *buf, size_t max_len,
                     uint32_t *src_ip_out, uint16_t *src_port_out, uint32_t timeout_ms) {
    if (id < 0 || id >= UDP_MAX_SOCKS || !g_udp[id].used) return -1;
    uint64_t deadline = pit_get_uptime_ms() + timeout_ms;
    for (;;) {
        net_poll();
        if (g_udp[id].count > 0) {
            udp_dgram_t *dg = &g_udp[id].queue[g_udp[id].tail];
            size_t copy = MIN((size_t)dg->len, max_len);
            if (buf && copy > 0) memcpy(buf, dg->data, copy);
            if (src_ip_out) *src_ip_out = dg->src_ip;
            if (src_port_out) *src_port_out = dg->src_port;
            g_udp[id].tail = (g_udp[id].tail + 1) % UDP_QUEUE_LEN;
            g_udp[id].count--;
            return (int)copy;
        }
        if (pit_get_uptime_ms() >= deadline) return -1;
        cpu_relax();
    }
}

void net_poll(void) {
    if (g_has_netdev && g_netdev.poll) {
        g_netdev.poll(eth_rx);
    }
    tcp_tick();
}

const net_state_t *net_get_state(void) {
    return &g_net;
}

net_state_t *net_get_state_mut(void) {
    return &g_net;
}

bool net_init(void) {
    memset(&g_net, 0, sizeof(g_net));
    memset(g_arp, 0, sizeof(g_arp));
    memset(g_udp, 0, sizeof(g_udp));
    tcp_init();

    if (!netdev_init()) {
        return false;
    }

    g_net.ready = true;
    strncpy(g_net.nic_name, g_netdev.name, sizeof(g_net.nic_name) - 1);
    memcpy(g_net.mac, g_netdev.mac, 6);
    return true;
}
