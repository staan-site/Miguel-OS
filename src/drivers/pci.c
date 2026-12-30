#include "pci.h"
#include "io.h"
#include "serial.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static pci_device_t g_devices[PCI_MAX_DEVICES];
static size_t g_device_count = 0;

static uint32_t pci_cfg_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t addr = 0x80000000U
                  | ((uint32_t)bus << 16)
                  | ((uint32_t)(slot & 0x1F) << 11)
                  | ((uint32_t)(func & 0x07) << 8)
                  | ((uint32_t)(offset & 0xFC));
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

static void pci_probe_func(uint8_t bus, uint8_t slot, uint8_t func) {
    if (g_device_count >= PCI_MAX_DEVICES) return;
    uint32_t id = pci_cfg_read32(bus, slot, func, 0x00);
    uint16_t vendor = (uint16_t)(id & 0xFFFF);
    if (vendor == 0xFFFF || vendor == 0x0000) return;

    uint32_t cls = pci_cfg_read32(bus, slot, func, 0x08);
    pci_device_t *d = &g_devices[g_device_count++];
    d->bus        = bus;
    d->slot       = slot;
    d->func       = func;
    d->vendor_id  = vendor;
    d->device_id  = (uint16_t)((id >> 16) & 0xFFFF);
    d->revision   = (uint8_t)(cls & 0xFF);
    d->prog_if    = (uint8_t)((cls >> 8) & 0xFF);
    d->subclass   = (uint8_t)((cls >> 16) & 0xFF);
    d->class_code = (uint8_t)((cls >> 24) & 0xFF);
}

void pci_init(void) {
    g_device_count = 0;
    for (uint8_t slot = 0; slot < 32; slot++) {
        uint32_t id = pci_cfg_read32(0, slot, 0, 0x00);
        if ((id & 0xFFFF) == 0xFFFF) continue;

        pci_probe_func(0, slot, 0);
        uint32_t hdr = pci_cfg_read32(0, slot, 0, 0x0C);
        uint8_t hdr_type = (uint8_t)((hdr >> 16) & 0xFF);
        if (hdr_type & 0x80) {
            for (uint8_t func = 1; func < 8; func++) {
                pci_probe_func(0, slot, func);
            }
        }
    }
    klog("[PCI] Enumerated %u devices on bus 0", (unsigned)g_device_count);
}

size_t pci_get_device_count(void) {
    return g_device_count;
}

const pci_device_t *pci_get_device(size_t index) {
    if (index >= g_device_count) return NULL;
    return &g_devices[index];
}

const char *pci_vendor_name(uint16_t vendor_id) {
    switch (vendor_id) {
        case 0x8086: return "Intel";
        case 0x1022: return "AMD";
        case 0x1234: return "QEMU/Bochs";
        case 0x1AF4: return "Red Hat/VirtIO";
        case 0x1B36: return "Red Hat/QEMU";
        case 0x10EC: return "Realtek";
        case 0x15AD: return "VMware";
        case 0x80EE: return "VirtualBox";
        case 0x10DE: return "NVIDIA";
        case 0x1002: return "AMD/ATI";
        default:     return "Unknown";
    }
}

const char *pci_class_name(uint8_t class_code, uint8_t subclass) {
    switch (class_code) {
        case 0x01:
            if (subclass == 0x01) return "IDE Storage";
            if (subclass == 0x06) return "SATA/AHCI";
            if (subclass == 0x08) return "NVMe Storage";
            return "Mass Storage";
        case 0x02:
            if (subclass == 0x00) return "Ethernet NIC";
            if (subclass == 0x80) return "Wireless NIC";
            return "Network";
        case 0x03:
            if (subclass == 0x00) return "VGA Display";
            return "Display";
        case 0x04: return "Multimedia";
        case 0x05: return "Memory Ctrl";
        case 0x06:
            if (subclass == 0x00) return "Host Bridge";
            if (subclass == 0x01) return "ISA Bridge";
            if (subclass == 0x04) return "PCI Bridge";
            return "Bridge";
        case 0x07: return "Comm Ctrl";
        case 0x08: return "System Periph";
        case 0x0C:
            if (subclass == 0x03) return "USB Ctrl";
            if (subclass == 0x05) return "SMBus Ctrl";
            return "Serial Bus";
        default:   return "Device";
    }
}
