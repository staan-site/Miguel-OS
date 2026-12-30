#ifndef MIGUEL_NETDEV_H
#define MIGUEL_NETDEV_H

#include "types.h"

typedef void (*netdev_rx_cb)(const uint8_t *frame, size_t len);

typedef struct {
    char     name[24];
    uint8_t  mac[6];
    bool     link_up;
    bool   (*send)(const void *data, size_t len);
    int    (*poll)(netdev_rx_cb cb);
} netdev_t;

bool      e1000_probe_and_init(netdev_t *out);
bool      rtl8139_probe_and_init(netdev_t *out);

bool      netdev_init(void);
netdev_t *netdev_get(void);

#endif /* MIGUEL_NETDEV_H */
