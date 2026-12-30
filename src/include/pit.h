#ifndef MIGUEL_PIT_H
#define MIGUEL_PIT_H

#include "types.h"

#define PIT_HZ 100

void     pit_init(uint32_t hz);
uint64_t pit_get_ticks(void);
uint64_t pit_get_uptime_ms(void);
void     pit_sleep_ms(uint32_t ms);

#endif /* MIGUEL_PIT_H */
