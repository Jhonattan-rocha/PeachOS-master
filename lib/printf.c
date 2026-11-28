#include "lib/printf.h"
#include "lib/string.h"
#include <stdint.h>

/* Acumulador de saída: grava enquanto couber, mas conta tudo. */
struct out
{
    char* buf;
    size_t size;
    size_t len;
};

static void emit(struct out* o, char c)
{
    if (o->len + 1 < o->size)
    {
        o->buf[o->len] = c;
    }
    o->len++;
}

static void emit_padded(struct out* o, const char* s, size_t len, int width,
                        int left, char pad)
{
    int padding = width > (int)len ? width - (int)len : 0;

    if (!left)
    {
        /* Com zeros, o sinal vem antes do preenchimento: -0042 */
        if (pad == '0' && len > 0 && s[0] == '-')
        {
            emit(o, '-');
            s++;
            len--;
        }
        while (padding-- > 0)
        {
            emit(o, pad);
        }
    }
    for (size_t i = 0; i < len; i++)
    {
        emit(o, s[i]);
    }
    if (left)
    {
        while (padding-- > 0)
        {
            emit(o, ' ');
        }
    }
}

/* Converte para texto em `tmp` (preenchido do fim para o começo). */
static size_t format_unsigned(char* tmp_end, uint32_t value, unsigned base, int upper)
{
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    size_t n = 0;
    do
    {
        *--tmp_end = digits[value % base];
        value /= base;
        n++;
    } while (value);
    return n;
}

int vsnprintf(char* buf, size_t size, const char* fmt, va_list ap)
{
    struct out o = { .buf = buf, .size = size, .len = 0 };
    char tmp[16];

    for (const char* p = fmt; *p; p++)
    {
        if (*p != '%')
        {
            emit(&o, *p);
            continue;
        }

        p++;
        int left = 0;
        char pad = ' ';
        for (;; p++)
        {
            if (*p == '-')
            {
                left = 1;
            }
            else if (*p == '0')
            {
                pad = '0';
            }
            else
            {
                break;
            }
        }

        int width = 0;
        if (*p == '*')
        {
            width = va_arg(ap, int);
            if (width < 0)
            {
                left = 1;
                width = -width;
            }
            p++;
        }
        while (*p >= '0' && *p <= '9')
        {
            width = width * 10 + (*p++ - '0');
        }

        int precision = -1;
        if (*p == '.')
        {
            p++;
            precision = 0;
            while (*p >= '0' && *p <= '9')
            {
                precision = precision * 10 + (*p++ - '0');
            }
        }

        while (*p == 'l' || *p == 'h' || *p == 'z')
        {
            p++;   /* int, long e size_t têm 32 bits no i386 */
        }

        char* end = tmp + sizeof(tmp);
        switch (*p)
        {
        case 'd':
        case 'i':
        {
            int32_t v = va_arg(ap, int32_t);
            uint32_t mag = v < 0 ? (uint32_t)0 - (uint32_t)v : (uint32_t)v;
            size_t n = format_unsigned(end, mag, 10, 0);
            if (v < 0)
            {
                *(end - n - 1) = '-';
                n++;
            }
            emit_padded(&o, end - n, n, width, left, pad);
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o':
        {
            unsigned base = *p == 'u' ? 10 : (*p == 'o' ? 8 : 16);
            size_t n = format_unsigned(end, va_arg(ap, uint32_t), base, *p == 'X');
            emit_padded(&o, end - n, n, width, left, pad);
            break;
        }
        case 'p':
        {
            size_t n = format_unsigned(end, (uint32_t)(uintptr_t)va_arg(ap, void*), 16, 0);
            while (n < 8)
            {
                *(end - ++n) = '0';
            }
            emit(&o, '0');
            emit(&o, 'x');
            emit_padded(&o, end - n, n, width > 2 ? width - 2 : 0, left, ' ');
            break;
        }
        case 'c':
        {
            char c = (char)va_arg(ap, int);
            emit_padded(&o, &c, 1, width, left, ' ');
            break;
        }
        case 's':
        {
            const char* s = va_arg(ap, const char*);
            if (!s)
            {
                s = "(null)";
            }
            size_t n = precision >= 0 ? strnlen(s, (size_t)precision) : strlen(s);
            emit_padded(&o, s, n, width, left, ' ');
            break;
        }
        case '%':
            emit(&o, '%');
            break;
        case '\0':
            p--;   /* '%' no fim da string: ignora */
            break;
        default:
            emit(&o, '%');
            emit(&o, *p);
            break;
        }
    }

    if (size > 0)
    {
        o.buf[o.len < size ? o.len : size - 1] = '\0';
    }
    return (int)o.len;
}

int snprintf(char* buf, size_t size, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
