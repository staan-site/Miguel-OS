#ifndef MIGUEL_PIC_H
#define MIGUEL_PIC_H

#include "types.h"

void     pic_init(void);
void     pic_mask(uint8_t irq);
void     pic_unmask(uint8_t irq);
void     pic_send_eoi(uint8_t irq);
uint16_t pic_get_isr(void);

#endif /* MIGUEL_PIC_H */
