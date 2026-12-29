/*
 * inet_pton e inet_ntop (arpa/inet.h): só IPv4, só a forma com quatro
 * números. Código puro: também roda nos testes de host (tests/unit).
 */

#include "arpa/inet.h"
#include "errno.h"

int inet_pton(int family, const char* src, void* dst)
{
    if (family != AF_INET)
    {
        errno = EAFNOSUPPORT;
        return -1;
    }
    uint8_t bytes[4];
    for (int part = 0; part < 4; part++)
    {
        if (part > 0 && *src++ != '.')
        {
            return 0;
        }
        if (*src < '0' || *src > '9')
        {
            return 0;
        }
        if (src[0] == '0' && src[1] >= '0' && src[1] <= '9')
        {
            return 0;   /* "010" seria octal em outras funções: recusa, como o glibc */
        }
        unsigned value = 0;
        int digits = 0;
        while (*src >= '0' && *src <= '9')
        {
            value = value * 10 + (unsigned)(*src++ - '0');
            if (++digits > 3 || value > 255)
            {
                return 0;
            }
        }
        bytes[part] = (uint8_t)value;
    }
    if (*src != '\0')
    {
        return 0;
    }
    uint8_t* out = dst;
    for (int i = 0; i < 4; i++)
    {
        out[i] = bytes[i];   /* o primeiro número é o primeiro byte: ordem de rede */
    }
    return 1;
}

/* Escreve @p value em decimal; devolve o fim. */
static char* put_number(char* p, unsigned value)
{
    if (value >= 100)
    {
        *p++ = (char)('0' + value / 100);
    }
    if (value >= 10)
    {
        *p++ = (char)('0' + value / 10 % 10);
    }
    *p++ = (char)('0' + value % 10);
    return p;
}

const char* inet_ntop(int family, const void* src, char* dst, socklen_t size)
{
    if (family != AF_INET)
    {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    const uint8_t* b = src;
    char text[INET_ADDRSTRLEN];
    char* p = text;
    for (int i = 0; i < 4; i++)
    {
        if (i)
        {
            *p++ = '.';
        }
        p = put_number(p, b[i]);
    }
    *p++ = '\0';
    socklen_t len = (socklen_t)(p - text);
    if (len > size)
    {
        errno = ENOSPC;
        return NULL;
    }
    for (socklen_t i = 0; i < len; i++)
    {
        dst[i] = text[i];
    }
    return dst;
}
