#include "drivers/rtc.h"
#include "io/io.h"

#define CMOS_ADDRESS 0x70
#define CMOS_DATA    0x71

static uint8_t cmos_read(uint8_t reg)
{
    outb(CMOS_ADDRESS, reg);
    return insb(CMOS_DATA);
}

static int update_in_progress(void)
{
    return cmos_read(0x0A) & 0x80;
}

static uint8_t bcd_to_bin(uint8_t v)
{
    return (uint8_t)((v & 0x0F) + (v >> 4) * 10);
}

void rtc_read(struct rtc_time* out)
{
    /* O CMOS atualiza os registradores uma vez por segundo; lemos fora
     * dessa janela para não pegar um valor "meio atualizado". */
    while (update_in_progress())
    {
    }

    uint8_t second = cmos_read(0x00);
    uint8_t minute = cmos_read(0x02);
    uint8_t hour = cmos_read(0x04);
    uint8_t day = cmos_read(0x07);
    uint8_t month = cmos_read(0x08);
    uint8_t year = cmos_read(0x09);
    uint8_t status_b = cmos_read(0x0B);

    if (!(status_b & 0x04))   /* valores em BCD */
    {
        second = bcd_to_bin(second);
        minute = bcd_to_bin(minute);
        hour = (uint8_t)(bcd_to_bin(hour & 0x7F) | (hour & 0x80));
        day = bcd_to_bin(day);
        month = bcd_to_bin(month);
        year = bcd_to_bin(year);
    }
    if (!(status_b & 0x02) && (hour & 0x80))   /* formato 12h, PM */
    {
        hour = (uint8_t)(((hour & 0x7F) + 12) % 24);
    }

    out->year = (uint16_t)(2000 + year);
    out->month = month;
    out->day = day;
    out->hour = hour;
    out->minute = minute;
    out->second = second;
}

void rtc_to_fat(const struct rtc_time* t, uint16_t* fat_date, uint16_t* fat_time)
{
    int year = t->year >= 1980 ? t->year - 1980 : 0;
    *fat_date = (uint16_t)((year << 9) | (t->month << 5) | t->day);
    *fat_time = (uint16_t)((t->hour << 11) | (t->minute << 5) | (t->second / 2));
}
