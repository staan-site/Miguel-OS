#include "netdev.h"
#include "pci.h"
#include "pmm.h"
#include "io.h"
#include "string.h"
#include "serial.h"

#define RTL_RX_RING_SIZE 16384
#define RTL_RX_BUF_PAGES 6 /* 24 KiB >= 16384 + 16 + 1500 */
#define RTL_TX_BUF_SIZE  2048

static uint16_t g_io = 0;
static uint8_t *g_rx_buf = NULL;
static uint8_t *g_tx_bufs[4];
static uint32_t g_tx_phys[4];
static uint32_t g_rx_off = 0;
static uint8_t  g_tx_cur = 0;

static bool rtl8139_send(const void *data, size_t len) {
    if (!g_io || !data || len == 0 || len > 1514) return false;
    uint8_t idx = g_tx_cur;
    size_t send_len = (len < 60) ? 60 : len;

    memcpy(g_tx_bufs[idx], data, len);
    if (send_len > len) memset(g_tx_bufs[idx] + len, 0, send_len - len);

    outl((uint16_t)(g_io + 0x20 + idx * 4), g_tx_phys[idx]);
    outl((uint16_t)(g_io + 0x10 + idx * 4), (uint32_t)send_len);

    g_tx_cur = (uint8_t)((idx + 1) & 3);
    return true;
}

static int rtl8139_poll(netdev_rx_cb cb) {
    if (!g_io || !cb) return 0;
    int processed = 0;

    while (processed < 32 && (inb((uint16_t)(g_io + 0x37)) & 0x01U) == 0) {
        uint8_t *pkt = g_rx_buf + g_rx_off;
        uint16_t status = (uint16_t)pkt[0] | ((uint16_t)pkt[1] << 8);
        uint16_t pkt_len = (uint16_t)pkt[2] | ((uint16_t)pkt[3] << 8);

        if ((status & 0x01U) && pkt_len >= 18 && pkt_len <= 1522) {
            cb(pkt + 4, (size_t)(pkt_len - 4)); /* Strip 4-byte CRC */
        }

        g_rx_off = (g_rx_off + pkt_len + 4U + 3U) & ~3U;
        if (g_rx_off >= RTL_RX_RING_SIZE) g_rx_off -= RTL_RX_RING_SIZE;
        outw((uint16_t)(g_io + 0x38), (uint16_t)(g_rx_off - 16));
        processed++;
    }
    return processed;
}

bool rtl8139_probe_and_init(netdev_t *out) {
    const pci_device_t *dev = pci_find_device(0x10EC, 0x8139);
    if (!dev) return false;

    pci_enable_bus_master(dev);
    bool is_io = false;
    uint64_t bar0 = pci_get_bar(dev, 0, &is_io);
    if (!bar0 || !is_io) return false;
    g_io = (uint16_t)bar0;

    /* Power on and software reset */
    outb((uint16_t)(g_io + 0x52), 0x00);
    outb((uint16_t)(g_io + 0x37), 0x10);
    for (int i = 0; i < 100000; i++) {
        if ((inb((uint16_t)(g_io + 0x37)) & 0x10U) == 0) break;
        cpu_relax();
    }

    uint64_t rx_phys = pmm_alloc_contiguous(RTL_RX_BUF_PAGES);
    uint64_t tx_phys = pmm_alloc_contiguous(2); /* 8 KiB = 4 * 2048 B */
    if (!rx_phys || !tx_phys) return false;

    memset((void *)(uintptr_t)rx_phys, 0, RTL_RX_BUF_PAGES * PAGE_SIZE);
    memset((void *)(uintptr_t)tx_phys, 0, 2 * PAGE_SIZE);
    g_rx_buf = (uint8_t *)(uintptr_t)rx_phys;
    for (int i = 0; i < 4; i++) {
        g_tx_phys[i] = (uint32_t)(tx_phys + (uint64_t)i * RTL_TX_BUF_SIZE);
        g_tx_bufs[i] = (uint8_t *)(uintptr_t)g_tx_phys[i];
    }

    g_rx_off = 0;
    g_tx_cur = 0;

    outl((uint16_t)(g_io + 0x30), (uint32_t)rx_phys);
    outw((uint16_t)(g_io + 0x3C), 0x0000); /* Polling mode */
    /* RCR: 16K ring (1<<11) | WRAP (1<<7) | AB|AM|APM (0x0E) */
    outl((uint16_t)(g_io + 0x44), (1U << 11) | (1U << 7) | 0x0EU);
    outb((uint16_t)(g_io + 0x37), 0x0C); /* Enable RX & TX */

    uint8_t mac[6];
    for (int i = 0; i < 6; i++) {
        mac[i] = inb((uint16_t)(g_io + i));
    }

    strcpy(out->name, "rtl8139 (10ec:8139)");
    memcpy(out->mac, mac, 6);
    out->link_up = true;
    out->send = rtl8139_send;
    out->poll = rtl8139_poll;

    klog("[NET] %s ready io=0x%x mac=%02x:%02x:%02x:%02x:%02x:%02x",
         out->name, (unsigned)g_io,
         mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return true;
}
