#include "memory/memory.h"
#include <stdint.h>

/*
 * `rep stosb` / `rep movsb` são as formas mais simples e, em CPUs modernas
 * (ERMSB), também das mais rápidas de preencher/copiar memória em x86.
 */

void* memset(void* ptr, int c, size_t size)
{
    void* dst = ptr;
    __asm__ volatile("rep stosb"
                     : "+D"(dst), "+c"(size)
                     : "a"(c)
                     : "memory");
    return ptr;
}

void* memcpy(void* restrict dest, const void* restrict src, size_t len)
{
    void* d = dest;
    __asm__ volatile("rep movsb"
                     : "+D"(d), "+S"(src), "+c"(len)
                     :
                     : "memory");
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

    /* Regiões sobrepostas com destino depois da origem: copia de trás
     * para frente (flag de direção ligada só durante a cópia). */
    const uint8_t* s_end = s + len - 1;
    uint8_t* d_end = d + len - 1;
    __asm__ volatile("std\n\trep movsb\n\tcld"
                     : "+D"(d_end), "+S"(s_end), "+c"(len)
                     :
                     : "memory");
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
