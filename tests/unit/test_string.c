/* Testes de lib/string.c — o mesmo código roda no kernel e na libpeach. */

#include "tests/unit/test.h"
#include "lib/string.h"
#include "lib/ctype.h"
#include "lib/convert.h"
#include <limits.h>

TEST(lengths)
{
    CHECK_EQ(strlen(""), 0);
    CHECK_EQ(strlen("peach"), 5);
    CHECK_EQ(strnlen("peach", 3), 3);
    CHECK_EQ(strnlen("pe", 10), 2);
}

TEST(compare)
{
    CHECK(strcmp("abc", "abc") == 0);
    CHECK(strcmp("abc", "abd") < 0);
    CHECK(strcmp("b", "abc") > 0);
    CHECK(strcmp("ab", "abc") < 0);
    CHECK(strcmp("\xff", "a") > 0);   /* compara como unsigned char */
    CHECK(strncmp("abcX", "abcY", 3) == 0);
    CHECK(strncmp("abc", "abd", 0) == 0);
    CHECK(istrcmp("HeLLo.TXT", "hello.txt") == 0);
    CHECK(istrncmp("BIN", "bin/x", 3) == 0);
    CHECK(istrcmp("a", "B") < 0);
}

TEST(copy_semantics)
{
    char buf[8];

    /* strncpy padrão: completa com '\0' e NÃO termina se truncar */
    memset(buf, 'X', sizeof(buf));
    strncpy(buf, "ab", 5);
    CHECK(memcmp(buf, "ab\0\0\0XXX", 8) == 0);
    memset(buf, 'X', sizeof(buf));
    strncpy(buf, "abcdef", 3);
    CHECK(memcmp(buf, "abcXXXXX", 8) == 0);

    /* strlcpy: sempre termina e devolve strlen(src) */
    CHECK_EQ(strlcpy(buf, "abcdefghij", sizeof(buf)), 10);
    CHECK_STR(buf, "abcdefg");
    CHECK_EQ(strlcpy(buf, "ok", sizeof(buf)), 2);
    CHECK_STR(buf, "ok");
    CHECK_EQ(strlcpy(buf, "x", 0), 1);

    CHECK_EQ(strlcat(buf, "12345678", sizeof(buf)), 10);
    CHECK_STR(buf, "ok12345");

    strcpy(buf, "a");
    strcat(buf, "bc");
    CHECK_STR(buf, "abc");
}

TEST(search)
{
    const char* s = "0:/DOCS/a.txt";
    CHECK(strchr(s, '/') == s + 2);
    CHECK(strrchr(s, '/') == s + 7);
    CHECK(strchr(s, '\0') == s + strlen(s));
    CHECK(strchr(s, 'z') == NULL);
    CHECK(strrchr("abc", 'z') == NULL);
}

TEST(memory)
{
    unsigned char buf[16];
    memset(buf, 0xAB, sizeof(buf));
    CHECK(buf[0] == 0xAB && buf[15] == 0xAB);

    char m[] = "0123456789";
    memmove(m + 2, m, 5);          /* sobreposição para frente */
    CHECK_STR(m, "0101234789");
    char n[] = "0123456789";
    memmove(n, n + 3, 5);          /* sobreposição para trás */
    CHECK_STR(n, "3456756789");

    CHECK(memcmp("abc", "abd", 3) < 0);
    CHECK(memcmp("abc", "abc", 3) == 0);
    CHECK(memcmp("\x80", "\x01", 1) > 0);
}

TEST(ctype)
{
    CHECK(pl_isdigit('7') && !pl_isdigit('a'));
    CHECK(pl_isalpha('Q') && !pl_isalpha('1'));
    CHECK(pl_toupper('a') == 'A' && pl_toupper('A') == 'A' && pl_toupper('1') == '1');
    CHECK(pl_tolower('Z') == 'z');
    CHECK(pl_isspace('\t') && !pl_isspace('x'));
}

TEST(search_extras)
{
    const char* manifest = "nome=editor\nversao=1.2.0\n";
    CHECK(strstr(manifest, "versao=") == manifest + 12);
    CHECK(strstr(manifest, "") == manifest);
    CHECK(strstr(manifest, "autor") == NULL);
    CHECK(strstr("aab", "ab") != NULL);          /* recomeça depois de um falso início */
    CHECK_EQ(strspn("   x", " "), 3);
    CHECK_EQ(strcspn("chave=valor", "="), 5);
    CHECK_EQ(strcspn("semigual", "="), 8);
    const char* list = "a,b;c";
    CHECK(strpbrk(list, ";,") == list + 1);
    CHECK(strpbrk("abc", "xyz") == NULL);
    const char bytes[] = { 1, 2, 0, 3 };
    CHECK(memchr(bytes, 3, sizeof(bytes)) == bytes + 3);
    CHECK(memchr(bytes, 9, sizeof(bytes)) == NULL);

    char buf[12] = "abc";
    strncat(buf, "defghij", 4);
    CHECK_STR(buf, "abcdefg");
}

TEST(number_conversion)
{
    char* end;
    CHECK_EQ(strtol("  42xyz", &end, 10), 42);
    CHECK_STR(end, "xyz");
    CHECK_EQ(strtol("-17", NULL, 10), -17);
    CHECK_EQ(strtol("+8", NULL, 10), 8);
    CHECK_EQ(strtol("0x1F", NULL, 0), 31);
    CHECK_EQ(strtol("0755", NULL, 0), 493);
    CHECK_EQ(strtol("ff", NULL, 16), 255);
    CHECK_EQ(strtol("101", NULL, 2), 5);
    CHECK_EQ(strtol("99999999999", NULL, 10), LONG_MAX);     /* satura */
    CHECK_EQ(strtol("-99999999999", NULL, 10), LONG_MIN);
    CHECK_EQ(strtoul("4294967295", NULL, 10), 4294967295UL);
    CHECK_EQ(strtoul("4294967296", NULL, 10), ULONG_MAX);

    const char* none = "abc";
    CHECK_EQ(strtol(none, &end, 10), 0);
    CHECK(end == none);                                       /* nenhum dígito */
    CHECK_EQ(strtol("0x", &end, 16), 0);                      /* "0" lido, "x" sobra */
    CHECK_STR(end, "x");
}

int main(void)
{
    RUN(lengths);
    RUN(compare);
    RUN(copy_semantics);
    RUN(search);
    RUN(memory);
    RUN(ctype);
    RUN(search_extras);
    RUN(number_conversion);
    return test_summary("string");
}
