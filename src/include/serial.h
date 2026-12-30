#ifndef MIGUEL_SERIAL_H
#define MIGUEL_SERIAL_H

#include "types.h"

void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);
void klog(const char *fmt, ...);

#endif /* MIGUEL_SERIAL_H */
