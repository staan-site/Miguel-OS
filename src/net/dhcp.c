#include "net.h"
#include "vfs.h"
#include "pit.h"
#include "string.h"
#include "serial.h"

#define DHCP_MAGIC 0x63538263U /* network byte order 99.130.83.99 */

typedef struct PACKED {
    uint8_t  op;
    uint8_t  htype;
    uint8_t  hlen;
    uint8_t  hops;
    uint32_t xid;
    uint16_t secs;
    uint16_t flags;
    uint32_t ciaddr;
    uint32_t yiaddr;
    uint32_t siaddr;
    uint32_t giaddr;
    uint8_t  chaddr[16];
    uint8_t  sname[64];
    uint8_t  file[128];
    uint32_t magic;
    uint8_t  options[308];
} dhcp_pkt_t;

static void dhcp_parse_options(const dhcp_pkt_t *p, size_t opt_len,
                               uint8_t *msg_type, uint32_t *server_id,
                               uint32_t *subnet, uint32_t *router, uint32_t *dns) {
    size_t i = 0;
    while (i < opt_len) {
        uint8_t code = p->options[i++];
        if (code == 0) continue;   /* Pad */
        if (code == 255) break;    /* End */
        if (i >= opt_len) break;
        uint8_t len = p->options[i++];
        if (i + len > opt_len) break;

        if (code == 53 && len == 1 && msg_type) *msg_type = p->options[i];
        else if (code == 54 && len == 4 && server_id) memcpy(server_id, &p->options[i], 4);
        else if (code == 1 && len == 4 && subnet) memcpy(subnet, &p->options[i], 4);
        else if (code == 3 && len >= 4 && router) memcpy(router, &p->options[i], 4);
        else if (code == 6 && len >= 4 && dns) memcpy(dns, &p->options[i], 4);
        i += len;
    }
}

bool net_dhcp_acquire(void) {
    net_state_t *ns = net_get_state_mut();
    if (!ns->ready) return false;

    int sock = udp_bind(68);
    if (sock < 0) return false;

    dhcp_pkt_t tx, rx;
    uint32_t xid = htonl(0x4D494700U ^ (uint32_t)pit_get_ticks());

    for (int attempt = 0; attempt < 2; attempt++) {
        memset(&tx, 0, sizeof(tx));
        tx.op    = 1; /* BOOTREQUEST */
        tx.htype = 1; /* Ethernet */
        tx.hlen  = 6;
        tx.xid   = xid;
        tx.flags = htons(0x8000); /* Broadcast reply */
        memcpy(tx.chaddr, ns->mac, 6);
        tx.magic = DHCP_MAGIC;

        size_t o = 0;
        tx.options[o++] = 53; tx.options[o++] = 1; tx.options[o++] = 1; /* DISCOVER */
        tx.options[o++] = 55; tx.options[o++] = 3; /* Parameter Request List */
        tx.options[o++] = 1;  tx.options[o++] = 3; tx.options[o++] = 6;
        tx.options[o++] = 255;

        ns->ip = 0;
        udp_send(sock, 0xFFFFFFFFU, 67, &tx, 240 + o);

        uint32_t offer_ip = 0, server_id = 0, subnet = 0, router = 0, dns = 0;
        uint64_t deadline = pit_get_uptime_ms() + 2500ULL;
        bool got_offer = false;

        while (pit_get_uptime_ms() < deadline) {
            int n = udp_recv_timeout(sock, &rx, sizeof(rx), NULL, NULL, 250);
            if (n >= 240 && rx.op == 2 && rx.xid == xid && rx.magic == DHCP_MAGIC) {
                uint8_t mtype = 0;
                dhcp_parse_options(&rx, (size_t)(n - 240), &mtype, &server_id, &subnet, &router, &dns);
                if (mtype == 2 && rx.yiaddr != 0) {
                    offer_ip = rx.yiaddr;
                    got_offer = true;
                    break;
                }
            }
        }
        if (!got_offer) continue;

        /* Send DHCP REQUEST */
        memset(&tx, 0, sizeof(tx));
        tx.op    = 1;
        tx.htype = 1;
        tx.hlen  = 6;
        tx.xid   = xid;
        tx.flags = htons(0x8000);
        memcpy(tx.chaddr, ns->mac, 6);
        tx.magic = DHCP_MAGIC;

        o = 0;
        tx.options[o++] = 53; tx.options[o++] = 1; tx.options[o++] = 3; /* REQUEST */
        tx.options[o++] = 50; tx.options[o++] = 4;
        memcpy(&tx.options[o], &offer_ip, 4); o += 4;
        if (server_id != 0) {
            tx.options[o++] = 54; tx.options[o++] = 4;
            memcpy(&tx.options[o], &server_id, 4); o += 4;
        }
        tx.options[o++] = 255;
        udp_send(sock, 0xFFFFFFFFU, 67, &tx, 240 + o);

        deadline = pit_get_uptime_ms() + 2500ULL;
        while (pit_get_uptime_ms() < deadline) {
            int n = udp_recv_timeout(sock, &rx, sizeof(rx), NULL, NULL, 250);
            if (n >= 240 && rx.op == 2 && rx.xid == xid && rx.magic == DHCP_MAGIC) {
                uint8_t mtype = 0;
                uint32_t s2 = 0, nm2 = 0, gw2 = 0, dns2 = 0;
                dhcp_parse_options(&rx, (size_t)(n - 240), &mtype, &s2, &nm2, &gw2, &dns2);
                if (mtype == 5) { /* DHCP ACK */
                    ns->ip      = rx.yiaddr;
                    ns->netmask = nm2 ? nm2 : (subnet ? subnet : NET_IP(255, 255, 255, 0));
                    ns->gateway = gw2 ? gw2 : router;
                    ns->dns     = dns2 ? dns2 : (dns ? dns : NET_IP(1, 1, 1, 1));
                    ns->dhcp_ok = true;
                    udp_unbind(sock);

                    char sip[20], snm[20], sgw[20], sdns[20];
                    net_ip_to_str(ns->ip, sip, sizeof(sip));
                    net_ip_to_str(ns->netmask, snm, sizeof(snm));
                    net_ip_to_str(ns->gateway, sgw, sizeof(sgw));
                    net_ip_to_str(ns->dns, sdns, sizeof(sdns));
                    klog("[NET] DHCP lease: ip=%s mask=%s gw=%s dns=%s", sip, snm, sgw, sdns);

                    char resolv[128];
                    snprintf(resolv, sizeof(resolv),
                             "# Generated by Miguel OS DHCP client\nnameserver %s\nnameserver 1.1.1.1\n",
                             sdns);
                    vfs_write_file("/etc/resolv.conf", resolv, strlen(resolv));
                    return true;
                }
            }
        }
    }

    udp_unbind(sock);
    klog("[NET] DHCP timed out (no lease received)");
    return false;
}
