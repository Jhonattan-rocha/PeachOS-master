#include "stdio/stdio.h"
#include "peachos.h"
#include "stdlib/stdlib.h"
#include "lib/string.h"

int putchar(int c)
{
    peachos_putchar((char)c);
    return (unsigned char)c;
}

int puts(const char* str)
{
    print(str);
    peachos_putchar('\n');
    return 0;
}

int getchar(void)
{
    return peachos_getkeyblock();
}

int vdprintf(int fd, const char* fmt, va_list ap)
{
    char buf[512];
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(buf, sizeof(buf), fmt, copy);
    va_end(copy);

    if (n < (int)sizeof(buf))
    {
        write(fd, buf, (size_t)n);
        return n;
    }

    /* Não coube: formata de novo num buffer do tamanho certo. */
    char* big = malloc((size_t)n + 1);
    if (!big)
    {
        write(fd, buf, sizeof(buf) - 1);
        return n;
    }
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    write(fd, big, (size_t)n);
    free(big);
    return n;
}

int dprintf(int fd, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vdprintf(fd, fmt, ap);
    va_end(ap);
    return n;
}

int vprintf(const char* fmt, va_list ap)
{
    return vdprintf(PEACHOS_STDOUT, fmt, ap);
}

int printf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vprintf(fmt, ap);
    va_end(ap);
    return n;
}
