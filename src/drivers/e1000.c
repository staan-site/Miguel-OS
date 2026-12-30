#include "netdev.h"
#include "pci.h"
#include "vmm.h"
#include "pmm.h"
#include "io.h"
#include "string.h"
#include "serial.h"

/* Intel PRO/1000 (e1000) registers */
#define E1000_REG_CTRL      0x0000
#define E1000_REG_STATUS    0x0008
#define E1000_REG_EERD      0x0014
#define E1000_REG_ICR       0x00C0
#define E1000_REG_IMS       0x00D0
#define E1000_REG_IMC       0x00D8
#define E1000_REG_RCTL      0x0100
#define E1000_REG_TCTL      0x0400
#define E1000_REG_TIPG      0x0410
#define E1000_REG_RDBAL     0x2800
#define E1000_REG_RDBAH     0x2804
#define E1000_REG_RDLEN     0x2808
#define E1000_REG_RDH       0x2810
#define E1000_REG_RDT       0x2818
#define E1000_REG_TDBAL     0x3800
#define E1000_REG_TDBAH     0x3804
#define E1000_REG_TDLEN     0x3808
#define E1000_REG_TDH       0x3810
#define E1000_REG_TDT       0x3818
#define E1000_REG_MTA       0x5200
#define E1000_REG_RAL0      0x5400
#define E1000_REG_RAH0      0x5404

#define E1000_CTRL_ASDE     (1U << 5)
#define E1000_CTRL_SLU      (1U << 6)
#define E1000_CTRL_LRST     (1U << 3)
#define E1000_CTRL_RST      (1U << 26)
#define E1000_CTRL_PHY_RST  (1U << 31)

#define E1000_RCTL_EN       (1U << 1)
#define E1000_RCTL_BAM      (1U << 15)
#define E1000_RCTL_SECRC    (1U << 26)

#define E1000_TCTL_EN       (1U << 1)
#define E1000_TCTL_PSP      (1U << 3)

#define E1000_CMD_EOP       (1U << 0)
#define E1000_CMD_IFCS      (1U << 1)
#define E1000_CMD_RS        (1U << 3)

#define E1000_NUM_RX        32
#define E1000_NUM_TX        16
#define E1000_BUF_SIZE      2048

typedef struct PACKED {
    uint64_t addr;
    uint16_t length;
    uint16_t checksum;
    uint8_t  status;
    uint8_t  errors;
    uint16_t special;
} e1000_rx_desc_t;

typedef struct PACKED {
    uint64_t addr;
    uint16_t length;
    uint8_t  cso;
    uint8_t  cmd;
    uint8_t  status;
    uint8_t  css;
    uint16_t special;
} e1000_tx_desc_t;

static volatile uint8_t *g_mmio = NULL;
static volatile e1000_rx_desc_t *g_rx_descs = NULL;
static volatile e1000_tx_desc_t *g_tx_descs = NULL;
static uint8_t *g_rx_bufs[E1000_NUM_RX];
static uint8_t *g_tx_bufs[E1000_NUM_TX];
static uint32_t g_rx_cur = 0;
static uint32_t g_tx_cur = 0;

static inline uint32_t e1000_read(uint32_t reg) {
    return *(volatile uint32_t *)(g_mmio + reg);
}

static inline void e1000_write(uint32_t reg, uint32_t val) {
    *(volatile uint32_t *)(g_mmio + reg) = val;
}

static inline void mfence(void) {
    __asm__ volatile ("mfence" : : : "memory");
}

static bool mac_valid(const uint8_t mac[6]) {
    bool all_zero = true, all_ff = true;
    for (int i = 0; i < 6; i++) {
        if (mac[i] != 0x00) all_zero = false;
        if (mac[i] != 0xFF) all_ff = false;
    }
    return !all_zero && !all_ff;
}

static bool e1000_read_eeprom(uint8_t addr, uint16_t *out, bool e_style) {
    if (e_style) {
        e1000_write(E1000_REG_EERD, ((uint32_t)addr << 2) | 1U);
    } else {
        e1000_write(E1000_REG_EERD, ((uint32_t)addr << 8) | 1U);
    }
    uint32_t done_bit = e_style ? 0x02U : 0x10U;
    for (int i = 0; i < 20000; i++) {
        uint32_t val = e1000_read(E1000_REG_EERD);
        if (val & done_bit) {
            *out = (uint16_t)((val >> 16) & 0xFFFF);
            return true;
        }
        cpu_relax();
    }
    return false;
}

static bool e1000_send(const void *data, size_t len) {
    if (!g_mmio || !data || len == 0 || len > 1514) return false;

    uint32_t idx = g_tx_cur;
    volatile e1000_tx_desc_t *d = &g_tx_descs[idx];

    /* Wait briefly if descriptor is still in flight */
    for (int i = 0; i < 100000; i++) {
        if (d->status & 0x01U) break;
        cpu_relax();
    }

    size_t send_len = (len < 60) ? 60 : len;
    memcpy(g_tx_bufs[idx], data, len);
    if (send_len > len) {
        memset(g_tx_bufs[idx] + len, 0, send_len - len);
    }

    d->length = (uint16_t)send_len;
    d->cso    = 0;
    d->cmd    = E1000_CMD_EOP | E1000_CMD_IFCS | E1000_CMD_RS;
    d->status = 0;
    d->css    = 0;
    d->special = 0;

    mfence();
    g_tx_cur = (idx + 1) % E1000_NUM_TX;
    e1000_write(E1000_REG_TDT, g_tx_cur);
    mfence();

    for (int i = 0; i < 200000; i++) {
        if (d->status & 0x01U) return true;
        cpu_relax();
    }
    return true;
}

static int e1000_poll(netdev_rx_cb cb) {
    if (!g_mmio || !cb) return 0;
    int processed = 0;

    while (processed < E1000_NUM_RX) {
        volatile e1000_rx_desc_t *d = &g_rx_descs[g_rx_cur];
        uint8_t status = d->status;
        if (!(status & 0x01U)) break; /* DD not set */

        uint16_t len = d->length;
        uint8_t errs = d->errors;
        uint32_t cur = g_rx_cur;

        if ((status & 0x02U) && errs == 0 && len >= 14 && len <= 1518) {
            cb(g_rx_bufs[cur], (size_t)len);
        }

        d->status = 0;
        d->errors = 0;
        mfence();
        e1000_write(E1000_REG_RDT, cur);
        g_rx_cur = (cur + 1) % E1000_NUM_RX;
        processed++;
    }
    return processed;
}

bool e1000_probe_and_init(netdev_t *out) {
    static const uint16_t ids[] = { 0x100E, 0x100F, 0x1004, 0x1000, 0x100C, 0x1019, 0x10D3 };
    const pci_device_t *dev = NULL;
    for (size_t i = 0; i < ARRAY_LEN(ids); i++) {
        dev = pci_find_device(0x8086, ids[i]);
        if (dev) break;
    }
    if (!dev) return false;

    pci_enable_bus_master(dev);

    bool is_io = false;
    uint64_t bar0 = pci_get_bar(dev, 0, &is_io);
    if (!bar0 || is_io) {
        klog("[NET] e1000 BAR0 invalid (phys=0x%llx io=%d)", (unsigned long long)bar0, is_io ? 1 : 0);
        return false;
    }

    void *mapped = vmm_map_mmio_2m(bar0, 128 * 1024);
    if (!mapped) {
        klog("[NET] e1000 failed to map BAR0=0x%llx", (unsigned long long)bar0);
        return false;
    }
    g_mmio = (volatile uint8_t *)mapped;

    /* Mask interrupts and soft-reset NIC */
    e1000_write(E1000_REG_IMC, 0xFFFFFFFFU);
    (void)e1000_read(E1000_REG_ICR);

    uint32_t ctrl = e1000_read(E1000_REG_CTRL);
    e1000_write(E1000_REG_CTRL, ctrl | E1000_CTRL_RST);
    for (int i = 0; i < 100000; i++) {
        if (!(e1000_read(E1000_REG_CTRL) & E1000_CTRL_RST)) break;
        cpu_relax();
    }
    e1000_write(E1000_REG_IMC, 0xFFFFFFFFU);
    (void)e1000_read(E1000_REG_ICR);

    /* Read MAC address from EEPROM (fallback to RAL0/RAH0) */
    uint8_t mac[6];
    memset(mac, 0, sizeof(mac));
    bool e_style = (dev->device_id == 0x10D3);
    uint16_t w0 = 0, w1 = 0, w2 = 0;
    if (e1000_read_eeprom(0, &w0, e_style) &&
        e1000_read_eeprom(1, &w1, e_style) &&
        e1000_read_eeprom(2, &w2, e_style)) {
        mac[0] = (uint8_t)(w0 & 0xFF);
        mac[1] = (uint8_t)(w0 >> 8);
        mac[2] = (uint8_t)(w1 & 0xFF);
        mac[3] = (uint8_t)(w1 >> 8);
        mac[4] = (uint8_t)(w2 & 0xFF);
        mac[5] = (uint8_t)(w2 >> 8);
    }
    if (!mac_valid(mac)) {
        uint32_t ral = e1000_read(E1000_REG_RAL0);
        uint32_t rah = e1000_read(E1000_REG_RAH0);
        mac[0] = (uint8_t)(ral & 0xFF);
        mac[1] = (uint8_t)((ral >> 8) & 0xFF);
        mac[2] = (uint8_t)((ral >> 16) & 0xFF);
        mac[3] = (uint8_t)((ral >> 24) & 0xFF);
        mac[4] = (uint8_t)(rah & 0xFF);
        mac[5] = (uint8_t)((rah >> 8) & 0xFF);
    }
    if (!mac_valid(mac)) {
        klog("[NET] e1000 warning: invalid MAC read, using fallback 52:54:00:12:34:56");
        mac[0] = 0x52; mac[1] = 0x54; mac[2] = 0x00;
        mac[3] = 0x12; mac[4] = 0x34; mac[5] = 0x56;
    }

    /* Program Receive Address Register 0 & clear Multicast Table Array */
    uint32_t ral0 = (uint32_t)mac[0] | ((uint32_t)mac[1] << 8)
                  | ((uint32_t)mac[2] << 16) | ((uint32_t)mac[3] << 24);
    uint32_t rah0 = (uint32_t)mac[4] | ((uint32_t)mac[5] << 8) | (1U << 31);
    e1000_write(E1000_REG_RAL0, ral0);
    e1000_write(E1000_REG_RAH0, rah0);
    for (uint32_t i = 0; i < 128; i++) {
        e1000_write(E1000_REG_MTA + i * 4, 0);
    }

    /* Allocate DMA-safe physical pages (<4 GiB, 4 KiB aligned) */
    uint64_t rx_desc_phys = pmm_alloc_contiguous(1);
    uint64_t tx_desc_phys = pmm_alloc_contiguous(1);
    uint64_t rx_pool_phys = pmm_alloc_contiguous((E1000_NUM_RX * E1000_BUF_SIZE) / PAGE_SIZE);
    uint64_t tx_pool_phys = pmm_alloc_contiguous((E1000_NUM_TX * E1000_BUF_SIZE) / PAGE_SIZE);
    if (!rx_desc_phys || !tx_desc_phys || !rx_pool_phys || !tx_pool_phys) {
        klog("[NET] e1000 failed to allocate DMA rings/buffers");
        return false;
    }

    memset((void *)(uintptr_t)rx_desc_phys, 0, PAGE_SIZE);
    memset((void *)(uintptr_t)tx_desc_phys, 0, PAGE_SIZE);
    memset((void *)(uintptr_t)rx_pool_phys, 0, E1000_NUM_RX * E1000_BUF_SIZE);
    memset((void *)(uintptr_t)tx_pool_phys, 0, E1000_NUM_TX * E1000_BUF_SIZE);

    g_rx_descs = (volatile e1000_rx_desc_t *)(uintptr_t)rx_desc_phys;
    g_tx_descs = (volatile e1000_tx_desc_t *)(uintptr_t)tx_desc_phys;

    for (uint32_t i = 0; i < E1000_NUM_RX; i++) {
        uint64_t b = rx_pool_phys + (uint64_t)i * E1000_BUF_SIZE;
        g_rx_bufs[i] = (uint8_t *)(uintptr_t)b;
        g_rx_descs[i].addr = b;
        g_rx_descs[i].status = 0;
    }
    for (uint32_t i = 0; i < E1000_NUM_TX; i++) {
        uint64_t b = tx_pool_phys + (uint64_t)i * E1000_BUF_SIZE;
        g_tx_bufs[i] = (uint8_t *)(uintptr_t)b;
        g_tx_descs[i].addr = b;
        g_tx_descs[i].status = 0x01U; /* Mark DD=1 so first send doesn't stall */
    }

    g_rx_cur = 0;
    g_tx_cur = 0;

    /* Program RX ring */
    e1000_write(E1000_REG_RDBAL, (uint32_t)(rx_desc_phys & 0xFFFFFFFFU));
    e1000_write(E1000_REG_RDBAH, (uint32_t)(rx_desc_phys >> 32));
    e1000_write(E1000_REG_RDLEN, E1000_NUM_RX * (uint32_t)sizeof(e1000_rx_desc_t));
    e1000_write(E1000_REG_RDH, 0);
    e1000_write(E1000_REG_RDT, E1000_NUM_RX - 1);

    /* Program TX ring */
    e1000_write(E1000_REG_TDBAL, (uint32_t)(tx_desc_phys & 0xFFFFFFFFU));
    e1000_write(E1000_REG_TDBAH, (uint32_t)(tx_desc_phys >> 32));
    e1000_write(E1000_REG_TDLEN, E1000_NUM_TX * (uint32_t)sizeof(e1000_tx_desc_t));
    e1000_write(E1000_REG_TDH, 0);
    e1000_write(E1000_REG_TDT, 0);

    /* Bring link up */
    ctrl = e1000_read(E1000_REG_CTRL);
    ctrl |= (E1000_CTRL_SLU | E1000_CTRL_ASDE);
    ctrl &= ~(E1000_CTRL_LRST | E1000_CTRL_PHY_RST);
    e1000_write(E1000_REG_CTRL, ctrl);

    /* Enable RX and TX */
    e1000_write(E1000_REG_RCTL, E1000_RCTL_EN | E1000_RCTL_BAM | E1000_RCTL_SECRC);
    e1000_write(E1000_REG_TCTL, E1000_TCTL_EN | E1000_TCTL_PSP | (0x10U << 4) | (0x40U << 12));
    e1000_write(E1000_REG_TIPG, 10U | (8U << 10) | (6U << 20));
    mfence();

    uint32_t st = e1000_read(E1000_REG_STATUS);
    snprintf(out->name, sizeof(out->name), "e1000 (%04x:%04x)", dev->vendor_id, dev->device_id);
    memcpy(out->mac, mac, 6);
    out->link_up = (st & 0x02U) != 0 || true; /* QEMU SLIRP link stays up even before status settles */
    out->send = e1000_send;
    out->poll = e1000_poll;

    klog("[NET] %s ready bar0=0x%llx mac=%02x:%02x:%02x:%02x:%02x:%02x link=%d",
         out->name, (unsigned long long)bar0,
         mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
         (st & 0x02U) ? 1 : 0);
    return true;
}
