/* Testes de lib/string.c — o mesmo código roda no kernel e na libpeach. */

#include "tests/unit/test.h"
#include "lib/string.h"
#include "lib/ctype.h"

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

int main(void)
{
    RUN(lengths);
    RUN(compare);
    RUN(copy_semantics);
    RUN(search);
    RUN(memory);
    RUN(ctype);
    return test_summary("string");
}
