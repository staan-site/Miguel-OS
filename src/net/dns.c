#include "net.h"
#include "vfs.h"
#include "pit.h"
#include "string.h"
#include "serial.h"

#define DNS_CACHE_MAX 16

typedef struct {
    bool     valid;
    char     host[128];
    uint32_t ip;
    uint64_t expires_ms;
} dns_entry_t;

typedef struct PACKED {
    uint16_t id;
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t nscount;
    uint16_t arcount;
} dns_hdr_t;

static dns_entry_t g_cache[DNS_CACHE_MAX];
static uint16_t    g_dns_id = 0x2001;

static bool check_hosts_file(const char *host, uint32_t *ip_out) {
    char buf[1024];
    if (!vfs_read_file("/etc/hosts", buf, sizeof(buf), NULL)) return false;
    char *p = buf;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r') {
            while (*p && *p != '\n') p++;
            if (*p == '\n') p++;
            continue;
        }
        char ip_tok[32];
        size_t i = 0;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && i + 1 < sizeof(ip_tok)) {
            ip_tok[i++] = *p++;
        }
        ip_tok[i] = '\0';
        uint32_t ip = 0;
        if (net_str_to_ip(ip_tok, &ip)) {
            while (*p && *p != '\n') {
                while (*p == ' ' || *p == '\t' || *p == '\r') p++;
                if (*p == '#' || *p == '\n' || *p == '\0') break;
                char htok[128];
                size_t hi = 0;
                while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && hi + 1 < sizeof(htok)) {
                    htok[hi++] = *p++;
                }
                htok[hi] = '\0';
                if (strcasecmp(htok, host) == 0) {
                    *ip_out = ip;
                    return true;
                }
            }
        }
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    return false;
}

static size_t skip_dns_name(const uint8_t *pkt, size_t pkt_len, size_t off) {
    int jumps = 0;
    while (off < pkt_len && jumps < 16) {
        uint8_t b = pkt[off];
        if (b == 0) return off + 1;
        if ((b & 0xC0U) == 0xC0U) return (off + 2 <= pkt_len) ? (off + 2) : pkt_len;
        off += (size_t)b + 1;
        jumps++;
    }
    return pkt_len;
}

static bool dns_query_server(uint32_t server_ip, const char *host, uint32_t *ip_out) {
    if (server_ip == 0) return false;
    uint8_t pkt[512];
    memset(pkt, 0, sizeof(pkt));

    uint16_t id = g_dns_id++;
    dns_hdr_t *h = (dns_hdr_t *)pkt;
    h->id      = htons(id);
    h->flags   = htons(0x0100); /* Standard query, RD=1 */
    h->qdcount = htons(1);

    size_t off = sizeof(dns_hdr_t);
    const char *p = host;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t label_len = dot ? (size_t)(dot - p) : strlen(p);
        if (label_len == 0 || label_len > 63 || off + 1 + label_len + 5 >= sizeof(pkt)) {
            return false;
        }
        pkt[off++] = (uint8_t)label_len;
        memcpy(pkt + off, p, label_len);
        off += label_len;
        if (!dot) break;
        p = dot + 1;
    }
    pkt[off++] = 0;
    pkt[off++] = 0; pkt[off++] = 1; /* QTYPE = A */
    pkt[off++] = 0; pkt[off++] = 1; /* QCLASS = IN */

    int sock = udp_bind(0);
    if (sock < 0) return false;

    bool ok = false;
    uint8_t rx[512];
    for (int retry = 0; retry < 2 && !ok; retry++) {
        if (!udp_send(sock, server_ip, 53, pkt, off)) break;
        uint64_t deadline = pit_get_uptime_ms() + 1800ULL;
        while (pit_get_uptime_ms() < deadline) {
            int n = udp_recv_timeout(sock, rx, sizeof(rx), NULL, NULL, 250);
            if (n < (int)sizeof(dns_hdr_t)) continue;
            dns_hdr_t *rh = (dns_hdr_t *)rx;
            if (ntohs(rh->id) != id) continue;
            if ((ntohs(rh->flags) & 0x000FU) != 0) break; /* NXDOMAIN / error */

            uint16_t qd = ntohs(rh->qdcount);
            uint16_t an = ntohs(rh->ancount);
            size_t roff = sizeof(dns_hdr_t);
            for (uint16_t q = 0; q < qd && roff < (size_t)n; q++) {
                roff = skip_dns_name(rx, (size_t)n, roff) + 4;
            }
            for (uint16_t a = 0; a < an && roff < (size_t)n; a++) {
                roff = skip_dns_name(rx, (size_t)n, roff);
                if (roff + 10 > (size_t)n) break;
                uint16_t rtype = ((uint16_t)rx[roff] << 8) | rx[roff + 1];
                uint16_t rcls  = ((uint16_t)rx[roff + 2] << 8) | rx[roff + 3];
                uint16_t rdlen = ((uint16_t)rx[roff + 8] << 8) | rx[roff + 9];
                roff += 10;
                if (roff + rdlen > (size_t)n) break;
                if (rtype == 1 && rcls == 1 && rdlen == 4) {
                    memcpy(ip_out, rx + roff, 4);
                    ok = true;
                    break;
                }
                roff += rdlen;
            }
            break;
        }
    }

    udp_unbind(sock);
    return ok;
}

bool net_dns_resolve(const char *host, uint32_t *ip_out) {
    if (!host || !host[0] || !ip_out) return false;
    if (net_str_to_ip(host, ip_out)) return true;
    if (strcasecmp(host, "localhost") == 0) {
        *ip_out = NET_IP(127, 0, 0, 1);
        return true;
    }
    if (check_hosts_file(host, ip_out)) return true;

    uint64_t now = pit_get_uptime_ms();
    for (int i = 0; i < DNS_CACHE_MAX; i++) {
        if (g_cache[i].valid && now < g_cache[i].expires_ms &&
            strcasecmp(g_cache[i].host, host) == 0) {
            *ip_out = g_cache[i].ip;
            return true;
        }
    }

    const net_state_t *ns = net_get_state();
    if (!ns->ready || ns->ip == 0) return false;

    uint32_t servers[3] = { ns->dns, NET_IP(1, 1, 1, 1), NET_IP(8, 8, 8, 8) };
    uint32_t ip = 0;
    for (int i = 0; i < 3; i++) {
        if (servers[i] == 0) continue;
        if (i > 0 && servers[i] == servers[0]) continue;
        if (dns_query_server(servers[i], host, &ip)) {
            int slot = 0;
            for (int c = 0; c < DNS_CACHE_MAX; c++) {
                if (!g_cache[c].valid || now >= g_cache[c].expires_ms) { slot = c; break; }
            }
            g_cache[slot].valid = true;
            strncpy(g_cache[slot].host, host, sizeof(g_cache[slot].host) - 1);
            g_cache[slot].ip = ip;
            g_cache[slot].expires_ms = now + 60000ULL;
            *ip_out = ip;
            return true;
        }
    }
    return false;
}
