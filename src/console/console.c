#include "console/console.h"
#include "video/terminal.h"
#include "drivers/serial.h"
#include "lib/printf.h"
#include "lib/string.h"

void console_init(void)
{
    terminal_init();
}

void console_putchar(char c)
{
    terminal_putchar(c);
    serial_putchar(c);
}

void console_write(const char* str, size_t len)
{
    for (size_t i = 0; i < len; i++)
    {
        console_putchar(str[i]);
    }
}

void print(const char* str)
{
    console_write(str, strlen(str));
}

int kvprintf(const char* fmt, va_list ap)
{
    char buf[512];
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    print(buf);
    return n;
}

int kprintf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = kvprintf(fmt, ap);
    va_end(ap);
    return n;
}

int kprintf_color(uint8_t color, const char* fmt, ...)
{
    uint8_t old = terminal_get_color();
    terminal_set_color(color);
    va_list ap;
    va_start(ap, fmt);
    int n = kvprintf(fmt, ap);
    va_end(ap);
    terminal_set_color(old);
    return n;
}

void console_clear(void)
{
    terminal_clear();
    /* Sequência ANSI: limpa o terminal do outro lado da serial também. */
    const char* ansi_clear = "\x1b[2J\x1b[H";
    while (*ansi_clear)
    {
        serial_putchar(*ansi_clear++);
    }
}
