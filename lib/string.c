#include "lib/string.h"
#include "lib/ctype.h"
#include <stdint.h>

/*
 * Nos testes unitários (host), as funções de memória usam laços em C para
 * que o AddressSanitizer consiga instrumentar cada acesso. No PeachOS, usam
 * `rep stosb`/`rep movsb`, a forma mais simples e rápida em x86.
 */

void* memset(void* ptr, int c, size_t size)
{
#ifdef PEACHOS_HOST_TEST
    uint8_t* p = ptr;
    for (size_t i = 0; i < size; i++)
    {
        p[i] = (uint8_t)c;
    }
#else
    void* dst = ptr;
    __asm__ volatile("rep stosb" : "+D"(dst), "+c"(size) : "a"(c) : "memory");
#endif
    return ptr;
}

void* memcpy(void* restrict dest, const void* restrict src, size_t len)
{
#ifdef PEACHOS_HOST_TEST
    uint8_t* d = dest;
    const uint8_t* s = src;
    for (size_t i = 0; i < len; i++)
    {
        d[i] = s[i];
    }
#else
    void* d = dest;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(src), "+c"(len) : : "memory");
#endif
    return dest;
}

void* memmove(void* dest, const void* src, size_t len)
{
    uint8_t* d = dest;
    const uint8_t* s = src;

    if (d == s || len == 0)
    {
        return dest;
    }

    if (d < s || d >= s + len)
    {
        return memcpy(dest, src, len);
    }

    /* Sobreposição com destino depois da origem: copia de trás para frente. */
    for (size_t i = len; i > 0; i--)
    {
        d[i - 1] = s[i - 1];
    }
    return dest;
}

int memcmp(const void* s1, const void* s2, size_t count)
{
    const uint8_t* a = s1;
    const uint8_t* b = s2;

    for (size_t i = 0; i < count; i++)
    {
        if (a[i] != b[i])
        {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}

size_t strlen(const char* str)
{
    size_t len = 0;
    while (str[len])
    {
        len++;
    }
    return len;
}

size_t strnlen(const char* str, size_t max)
{
    size_t len = 0;
    while (len < max && str[len])
    {
        len++;
    }
    return len;
}

int strcmp(const char* s1, const char* s2)
{
    const unsigned char* a = (const unsigned char*)s1;
    const unsigned char* b = (const unsigned char*)s2;

    while (*a && *a == *b)
    {
        a++;
        b++;
    }
    return *a - *b;
}

int strncmp(const char* s1, const char* s2, size_t n)
{
    const unsigned char* a = (const unsigned char*)s1;
    const unsigned char* b = (const unsigned char*)s2;

    for (size_t i = 0; i < n; i++)
    {
        if (a[i] != b[i] || a[i] == '\0')
        {
            return a[i] - b[i];
        }
    }
    return 0;
}

char* strcpy(char* restrict dest, const char* restrict src)
{
    char* d = dest;
    while ((*d++ = *src++))
    {
    }
    return dest;
}

char* strncpy(char* restrict dest, const char* restrict src, size_t n)
{
    size_t i = 0;
    for (; i < n && src[i]; i++)
    {
        dest[i] = src[i];
    }
    for (; i < n; i++)
    {
        dest[i] = '\0';
    }
    return dest;
}

char* strcat(char* restrict dest, const char* restrict src)
{
    strcpy(dest + strlen(dest), src);
    return dest;
}

char* strchr(const char* str, int c)
{
    for (;; str++)
    {
        if (*str == (char)c)
        {
            return (char*)str;
        }
        if (*str == '\0')
        {
            return NULL;
        }
    }
}

char* strrchr(const char* str, int c)
{
    const char* last = NULL;
    for (;; str++)
    {
        if (*str == (char)c)
        {
            last = str;
        }
        if (*str == '\0')
        {
            return (char*)last;
        }
    }
}

char* strncat(char* restrict dest, const char* restrict src, size_t n)
{
    char* d = dest + strlen(dest);
    size_t i = 0;
    for (; i < n && src[i]; i++)
    {
        d[i] = src[i];
    }
    d[i] = '\0';
    return dest;
}

char* strstr(const char* haystack, const char* needle)
{
    size_t len = strlen(needle);
    if (len == 0)
    {
        return (char*)haystack;
    }
    for (; *haystack; haystack++)
    {
        if (*haystack == *needle && strncmp(haystack, needle, len) == 0)
        {
            return (char*)haystack;
        }
    }
    return NULL;
}

size_t strspn(const char* str, const char* accept)
{
    size_t n = 0;
    while (str[n] && strchr(accept, str[n]))
    {
        n++;
    }
    return n;
}

size_t strcspn(const char* str, const char* reject)
{
    size_t n = 0;
    while (str[n] && !strchr(reject, str[n]))
    {
        n++;
    }
    return n;
}

char* strpbrk(const char* str, const char* accept)
{
    str += strcspn(str, accept);
    return *str ? (char*)str : NULL;
}

void* memchr(const void* ptr, int c, size_t n)
{
    const uint8_t* p = ptr;
    for (size_t i = 0; i < n; i++)
    {
        if (p[i] == (uint8_t)c)
        {
            return (void*)(p + i);
        }
    }
    return NULL;
}

size_t strlcpy(char* restrict dest, const char* restrict src, size_t size)
{
    size_t src_len = strlen(src);
    if (size > 0)
    {
        size_t n = src_len < size - 1 ? src_len : size - 1;
        memcpy(dest, src, n);
        dest[n] = '\0';
    }
    return src_len;
}

size_t strlcat(char* restrict dest, const char* restrict src, size_t size)
{
    size_t dest_len = strnlen(dest, size);
    if (dest_len == size)
    {
        return size + strlen(src);
    }
    return dest_len + strlcpy(dest + dest_len, src, size - dest_len);
}

int istrncmp(const char* s1, const char* s2, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        int a = pl_tolower((unsigned char)s1[i]);
        int b = pl_tolower((unsigned char)s2[i]);
        if (a != b || a == '\0')
        {
            return a - b;
        }
    }
    return 0;
}

int istrcmp(const char* s1, const char* s2)
{
    return istrncmp(s1, s2, (size_t)-1);
}
