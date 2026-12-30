#ifndef MIGUEL_NET_H
#define MIGUEL_NET_H

#include "types.h"

#define NET_IP(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

#define ETH_TYPE_IP   0x0800U
#define ETH_TYPE_ARP  0x0806U

#define IP_PROTO_ICMP 1
#define IP_PROTO_TCP  6
#define IP_PROTO_UDP  17

#define ARP_CACHE_MAX 16
#define MAX_TCP_CONNS 8

static inline uint16_t htons(uint16_t v) {
    return (uint16_t)((v >> 8) | (v << 8));
}
static inline uint16_t ntohs(uint16_t v) { return htons(v); }

static inline uint32_t htonl(uint32_t v) {
    return ((v & 0x000000FFU) << 24) |
           ((v & 0x0000FF00U) << 8)  |
           ((v & 0x00FF0000U) >> 8)  |
           ((v & 0xFF000000U) >> 24);
}
static inline uint32_t ntohl(uint32_t v) { return htonl(v); }

typedef struct {
    bool     ready;
    bool     dhcp_ok;
    char     nic_name[24];
    uint8_t  mac[6];
    uint32_t ip;
    uint32_t netmask;
    uint32_t gateway;
    uint32_t dns;
    uint64_t rx_packets;
    uint64_t tx_packets;
    uint64_t rx_bytes;
    uint64_t tx_bytes;
} net_state_t;

typedef struct {
    uint32_t ip;
    uint8_t  mac[6];
    bool     valid;
} arp_entry_t;

typedef struct {
    int         id;
    const char *state;
    uint32_t    local_ip;
    uint16_t    local_port;
    uint32_t    remote_ip;
    uint16_t    remote_port;
} tcp_sock_info_t;

/* Core networking */
bool              net_init(void);
void              net_poll(void);
const net_state_t *net_get_state(void);
net_state_t      *net_get_state_mut(void);
void              net_ip_to_str(uint32_t ip, char *out, size_t sz);
bool              net_str_to_ip(const char *s, uint32_t *out);
uint16_t          net_checksum(const void *data, size_t len);
uint16_t          net_transport_checksum(uint32_t src_ip, uint32_t dst_ip, uint8_t proto,
                                         const void *data, size_t len);
bool              net_ipv4_send(uint32_t dst_ip, uint8_t proto, const void *payload, size_t len);
bool              net_eth_send(const uint8_t dst_mac[6], uint16_t eth_type,
                               const void *payload, size_t len);

/* ARP */
bool arp_resolve(uint32_t ip, uint8_t mac_out[6]);
int  arp_get_table(arp_entry_t *out, int max_count);

/* ICMP */
bool net_ping(uint32_t dst_ip, uint16_t seq, uint32_t *rtt_ms, uint32_t timeout_ms);

/* UDP */
int  udp_bind(uint16_t port);
void udp_unbind(int id);
bool udp_send(int id, uint32_t dst_ip, uint16_t dst_port, const void *data, size_t len);
int  udp_recv_timeout(int id, void *buf, size_t max_len,
                      uint32_t *src_ip_out, uint16_t *src_port_out, uint32_t timeout_ms);
void udp_rx(uint32_t src_ip, uint32_t dst_ip, const uint8_t *data, size_t len);

/* DHCP & DNS */
bool net_dhcp_acquire(void);
bool net_dns_resolve(const char *host, uint32_t *ip_out);

/* TCP */
void tcp_init(void);
void tcp_tick(void);
void tcp_rx(uint32_t src_ip, uint32_t dst_ip, const uint8_t *data, size_t len);
int  tcp_connect(uint32_t dst_ip, uint16_t dst_port, uint32_t timeout_ms);
int  tcp_send(int id, const void *data, size_t len);
int  tcp_recv(int id, void *buf, size_t max_len, uint32_t timeout_ms);
void tcp_close(int id);
int  tcp_list_sockets(tcp_sock_info_t *out, int max_count);

#endif /* MIGUEL_NET_H */
