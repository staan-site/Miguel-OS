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
const char         *pci_vendor_name(uint16_t vendor_id);
const char         *pci_class_name(uint8_t class_code, uint8_t subclass);

#endif /* MIGUEL_PCI_H */
