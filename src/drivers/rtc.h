#ifndef PEACHOS_DRIVERS_RTC_H
#define PEACHOS_DRIVERS_RTC_H

/**
 * @file rtc.h
 * @brief Relógio de tempo real (CMOS), usado para datar arquivos no FAT16.
 */

#include <stdint.h>

struct rtc_time
{
    uint16_t year;    /* ex.: 2026 */
    uint8_t month;    /* 1–12      */
    uint8_t day;      /* 1–31      */
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
};

/** Lê a data/hora atual do CMOS. */
void rtc_read(struct rtc_time* out);

/** Converte para os campos de data/hora do FAT (2 segundos de resolução). */
void rtc_to_fat(const struct rtc_time* t, uint16_t* fat_date, uint16_t* fat_time);

#endif
