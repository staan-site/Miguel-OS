#ifndef MIGUEL_PCI_H
#define MIGUEL_PCI_H

#include "types.h"

#define PCI_MAX_DEVICES 64

typedef struct {
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  revision;
} pci_device_t;

void                pci_init(void);
size_t              pci_get_device_count(void);
const pci_device_t *pci_get_device(size_t index);
const pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id);
const pci_device_t *pci_find_by_class(uint8_t class_code, uint8_t subclass);

uint32_t pci_cfg_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
void     pci_cfg_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val);
uint16_t pci_cfg_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
void     pci_cfg_write16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t val);
uint8_t  pci_cfg_read8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);

void     pci_enable_bus_master(const pci_device_t *dev);
uint64_t pci_get_bar(const pci_device_t *dev, int bar_idx, bool *is_io);
uint8_t  pci_get_irq(const pci_device_t *dev);

const char *pci_vendor_name(uint16_t vendor_id);
const char *pci_class_name(uint8_t class_code, uint8_t subclass);

#endif /* MIGUEL_PCI_H */
