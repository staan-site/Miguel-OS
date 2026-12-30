#include "rtc.h"
#include "io.h"

#define CMOS_ADDR 0x70
#define CMOS_DATA 0x71

static uint8_t cmos_read(uint8_t reg) {
    outb(CMOS_ADDR, (uint8_t)(reg | 0x80)); /* Keep NMI disabled while reading */
    return inb(CMOS_DATA);
}

static bool rtc_updating(void) {
    return (cmos_read(0x0A) & 0x80) != 0;
}

static uint8_t bcd_to_bin(uint8_t bcd) {
    return (uint8_t)((bcd & 0x0F) + ((bcd >> 4) * 10));
}

void rtc_read(rtc_time_t *out) {
    if (!out) return;

    uint8_t sec, min, hour, day, mon, yr, regb;
    uint8_t sec2, min2, hour2, day2, mon2, yr2;

    for (int tries = 0; tries < 10000; tries++) {
        if (!rtc_updating()) break;
    }

    sec  = cmos_read(0x00);
    min  = cmos_read(0x02);
    hour = cmos_read(0x04);
    day  = cmos_read(0x07);
    mon  = cmos_read(0x08);
    yr   = cmos_read(0x09);

    for (int tries = 0; tries < 5; tries++) {
        for (int u = 0; u < 10000; u++) {
            if (!rtc_updating()) break;
        }
        sec2  = cmos_read(0x00);
        min2  = cmos_read(0x02);
        hour2 = cmos_read(0x04);
        day2  = cmos_read(0x07);
        mon2  = cmos_read(0x08);
        yr2   = cmos_read(0x09);
        if (sec == sec2 && min == min2 && hour == hour2 &&
            day == day2 && mon == mon2 && yr == yr2) {
            break;
        }
        sec = sec2; min = min2; hour = hour2;
        day = day2; mon = mon2; yr = yr2;
    }

    regb = cmos_read(0x0B);
    outb(CMOS_ADDR, 0x0C); /* Re-enable NMI */
    (void)inb(CMOS_DATA);

    if (!(regb & 0x04)) {
        sec  = bcd_to_bin(sec);
        min  = bcd_to_bin(min);
        hour = (uint8_t)(bcd_to_bin((uint8_t)(hour & 0x7F)) | (hour & 0x80));
        day  = bcd_to_bin(day);
        mon  = bcd_to_bin(mon);
        yr   = bcd_to_bin(yr);
    }

    if (!(regb & 0x02) && (hour & 0x80)) {
        hour = (uint8_t)(((hour & 0x7F) + 12) % 24);
    }

    out->second = sec;
    out->minute = min;
    out->hour   = hour;
    out->day    = day;
    out->month  = mon;
    out->year   = (uint16_t)(2000 + yr);
}
