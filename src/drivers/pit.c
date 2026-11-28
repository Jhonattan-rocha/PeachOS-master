#include "drivers/pit.h"
#include "io/io.h"

#define PIT_CHANNEL0  0x40
#define PIT_COMMAND   0x43
#define PIT_BASE_HZ   1193182

static volatile uint32_t ticks = 0;
static uint32_t frequency = 18;   /* padrão da BIOS: ~18,2 Hz */

void pit_init(uint32_t hz)
{
    uint32_t divisor = PIT_BASE_HZ / hz;
    frequency = hz;

    /* canal 0, byte baixo e depois alto, modo 3 (onda quadrada), binário */
    outb(PIT_COMMAND, 0x36);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (uint8_t)(divisor >> 8));
}

void pit_tick(void)
{
    ticks++;
}

uint32_t pit_ticks(void)
{
    return ticks;
}

uint32_t pit_uptime_ms(void)
{
    return (uint32_t)((uint64_t)ticks * 1000 / frequency);
}
