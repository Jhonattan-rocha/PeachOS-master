#include "lib/convert.h"
#include "lib/ctype.h"
#include <limits.h>
#include <stdbool.h>

static int digit_value(int c)
{
    if (pl_isdigit(c))
    {
        return c - '0';
    }
    if (pl_isalpha(c))
    {
        return pl_tolower(c) - 'a' + 10;
    }
    return 99;
}

/* Núcleo comum: lê a magnitude sem sinal e informa sinal e estouro. */
static unsigned long parse(const char* str, char** end, int base, bool* negative, bool* overflow)
{
    const char* p = str;
    *negative = false;
    *overflow = false;

    while (pl_isspace((unsigned char)*p))
    {
        p++;
    }
    if (*p == '+' || *p == '-')
    {
        *negative = *p == '-';
        p++;
    }

    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') &&
        digit_value((unsigned char)p[2]) < 16)
    {
        p += 2;
        base = 16;
    }
    else if (base == 0)
    {
        base = p[0] == '0' ? 8 : 10;
    }

    unsigned long value = 0;
    const char* digits_start = p;
    if (base >= 2 && base <= 36)
    {
        for (int d; (d = digit_value((unsigned char)*p)) < base; p++)
        {
            if (value > (ULONG_MAX - (unsigned long)d) / (unsigned long)base)
            {
                *overflow = true;
            }
            value = value * (unsigned long)base + (unsigned long)d;
        }
    }

    if (end)
    {
        *end = (char*)(p == digits_start ? str : p);
    }
    return value;
}

long strtol(const char* str, char** end, int base)
{
    bool negative, overflow;
    unsigned long magnitude = parse(str, end, base, &negative, &overflow);

    if (negative)
    {
        if (overflow || magnitude > (unsigned long)LONG_MAX + 1)
        {
            return LONG_MIN;
        }
        return (long)(0 - magnitude);
    }
    if (overflow || magnitude > (unsigned long)LONG_MAX)
    {
        return LONG_MAX;
    }
    return (long)magnitude;
}

unsigned long strtoul(const char* str, char** end, int base)
{
    bool negative, overflow;
    unsigned long magnitude = parse(str, end, base, &negative, &overflow);
    if (overflow)
    {
        return ULONG_MAX;
    }
    return negative ? 0 - magnitude : magnitude;
}
