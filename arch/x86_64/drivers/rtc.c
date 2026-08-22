/*
 * Copyright (C) 2025 Roy Roy123ty@hotmail.com
 *
 * This file is part of Solum OS
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <stdint.h>
#include "drivers/port/port.h"
#include "drivers/rtc.h"

#define RTC_INDEX  0x70
#define RTC_DATA   0x71

#define RTC_SECONDS  0x00
#define RTC_MINUTES  0x02
#define RTC_HOURS    0x04
#define RTC_DAY      0x07
#define RTC_MONTH    0x08
#define RTC_YEAR     0x09
#define RTC_STATUS_B 0x0B

#define RTC_NMI_DISABLE 0x80

static uint8_t rtc_read(uint8_t reg) {
    outb(RTC_INDEX, RTC_NMI_DISABLE | reg);
    return inb(RTC_DATA);
}

static bool rtc_updating(void) {
    return (rtc_read(0x0A) & 0x80) != 0;
}

static uint8_t bcd_to_bin(uint8_t bcd) {
    return (bcd & 0x0F) + ((bcd >> 4) & 0x0F) * 10;
}

void rtc_read_time(struct rtc_time *t) {
    while (rtc_updating());

    uint8_t sec  = rtc_read(RTC_SECONDS);
    uint8_t min  = rtc_read(RTC_MINUTES);
    uint8_t hour = rtc_read(RTC_HOURS);
    uint8_t day  = rtc_read(RTC_DAY);
    uint8_t mon  = rtc_read(RTC_MONTH);
    uint8_t year = rtc_read(RTC_YEAR);

    uint8_t status_b = rtc_read(RTC_STATUS_B);
    bool is_24h = (status_b & 0x02) != 0;
    bool is_binary = (status_b & 0x04) != 0;

    if (!is_binary) {
        sec  = bcd_to_bin(sec);
        min  = bcd_to_bin(min);
        hour = bcd_to_bin(hour);
        day  = bcd_to_bin(day);
        mon  = bcd_to_bin(mon);
        year = bcd_to_bin(year);
    }

    if (!is_24h && (hour & 0x80)) {
        hour = (hour & 0x7F) + 12;
    }

    t->sec  = sec;
    t->min  = min;
    t->hour = hour;
    t->day  = day;
    t->mon  = mon;
    t->year = 2000 + year;
}

uint64_t rtc_to_epoch(struct rtc_time *t) {
    static const uint16_t days_before[] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
    };

    uint32_t y = t->year;
    uint32_t m = t->mon;
    uint32_t d = t->day;

    if (m < 1 || m > 12) m = 1;
    if (d < 1 || d > 31) d = 1;

    uint32_t days = (y - 1970) * 365;
    days += (y - 1969) / 4;
    days -= (y - 1901) / 100;
    days += (y - 1601) / 400;
    days += days_before[m - 1];
    if (m > 2 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0))) days++;
    days += d - 1;

    return (uint64_t)days * 86400 + t->hour * 3600 + t->min * 60 + t->sec;
}

uint64_t rtc_get_epoch(void) {
    struct rtc_time t;
    rtc_read_time(&t);
    return rtc_to_epoch(&t);
}
