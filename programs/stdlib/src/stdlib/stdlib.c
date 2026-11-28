#include "stdlib/stdlib.h"
#include "peachos.h"
#include "lib/ctype.h"
#include "lib/printf.h"

void* malloc(size_t size)
{
    return peachos_malloc(size);
}

void free(void* ptr)
{
    peachos_free(ptr);
}

char* itoa(int i)
{
    static char text[12];
    snprintf(text, sizeof(text), "%d", i);
    return text;
}

int atoi(const char* str)
{
    while (pl_isspace((unsigned char)*str))
    {
        str++;
    }
    int sign = 1;
    if (*str == '-' || *str == '+')
    {
        sign = *str == '-' ? -1 : 1;
        str++;
    }
    int value = 0;
    while (pl_isdigit((unsigned char)*str))
    {
        value = value * 10 + (*str++ - '0');
    }
    return sign * value;
}

int abs(int value)
{
    return value < 0 ? -value : value;
}
