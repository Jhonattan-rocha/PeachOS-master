/* Testes de lib/printf.c (kprintf no kernel, printf nos programas). */

#include "tests/unit/test.h"
#include "lib/printf.h"
#include <stdint.h>

static char out[128];

#define FMT(expected, ...)                                  \
    do                                                      \
    {                                                       \
        int _n = snprintf(out, sizeof(out), __VA_ARGS__);   \
        CHECK_STR(out, expected);                           \
        CHECK_EQ(_n, (int)strlen(expected));                \
    } while (0)

TEST(integers)
{
    FMT("42", "%d", 42);
    FMT("-42", "%i", -42);
    FMT("0", "%d", 0);
    FMT("-2147483648", "%d", INT32_MIN);
    FMT("4294967295", "%u", UINT32_MAX);
    FMT("ff FF 17", "%x %X %o", 255, 255, 15);
    FMT("  42|42  |00042", "%4d|%-4d|%05d", 42, 42, 42);
    FMT("-0042", "%05d", -42);
    FMT("   7", "%*d", 4, 7);
    FMT("12", "%ld", 12L);
}

TEST(strings_and_chars)
{
    FMT("ola", "%s", "ola");
    const char* volatile nothing = NULL;   /* volatile: o GCC não "vê" o NULL */
    FMT("(null)", "%s", nothing);
    FMT("  ab|ab  ", "%4s|%-4s", "ab", "ab");
    FMT("pea", "%.3s", "peach");
    FMT("x", "%c", 'x');
    FMT("100%", "%d%%", 100);
    FMT("0x000b800f", "%p", (void*)0xB800F);
}

TEST(truncation)
{
    char small[5];
    int n = snprintf(small, sizeof(small), "%s", "PeachOS");
    CHECK_STR(small, "Peac");
    CHECK_EQ(n, 7);                     /* tamanho que a saída completa teria */
    CHECK_EQ(snprintf(NULL, 0, "%d", 12345), 5);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat"
#pragma GCC diagnostic ignored "-Wformat-extra-args"
TEST(edge_cases)
{
    FMT("a", "a%");                     /* % no fim é ignorado */
    FMT("%q", "%q");                    /* formato desconhecido aparece como veio */
}
#pragma GCC diagnostic pop

int main(void)
{
    RUN(integers);
    RUN(strings_and_chars);
    RUN(truncation);
    RUN(edge_cases);
    return test_summary("printf");
}
