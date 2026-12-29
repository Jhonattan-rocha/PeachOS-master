/*
 * inet_pton e inet_ntop da libpeach (programs/stdlib/src/net/inet.c),
 * compilados no host com outros nomes para não colidir com os da glibc.
 */

#include "tests/unit/test.h"
#include "arpa/inet.h"
#include "errno.h"

int errno;   /* o da libpeach (renomeado para pl_errno pelo Makefile) */

static int parse(const char* text, uint8_t out[4])
{
    memset(out, 0xEE, 4);
    return inet_pton(AF_INET, text, out);
}

TEST(pton_valid)
{
    uint8_t b[4];
    CHECK_EQ(parse("10.0.2.15", b), 1);
    CHECK(b[0] == 10 && b[1] == 0 && b[2] == 2 && b[3] == 15);   /* ordem de rede */
    CHECK_EQ(parse("0.0.0.0", b), 1);
    CHECK(b[0] == 0 && b[3] == 0);
    CHECK_EQ(parse("255.255.255.255", b), 1);
    CHECK(b[0] == 255 && b[3] == 255);
    struct in_addr a;
    CHECK_EQ(inet_pton(AF_INET, "127.0.0.1", &a), 1);
    CHECK(a.s_addr == htonl(INADDR_LOOPBACK));
}

TEST(pton_invalid)
{
    static const char* const bad[] = {
        "", "1", "1.2.3", "1.2.3.4.5", "1..2.3", ".1.2.3", "1.2.3.", "256.0.0.1", "1.2.3.256",
        "1234.1.1.1", "01.2.3.4", "1.2.3.04", "1.2.3.4 ", " 1.2.3.4", "a.b.c.d", "1.2.3.-4", "1.2.3.4x",
        "0x1.2.3.4",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
    {
        uint8_t b[4];
        if (parse(bad[i], b) != 0)
        {
            FAIL_AT("aceitou \"%s\"", bad[i]);
        }
        if (b[0] != 0xEE || b[3] != 0xEE)
        {
            FAIL_AT("\"%s\" mexeu no destino", bad[i]);
        }
    }
    errno = 0;
    uint8_t b[4];
    CHECK_EQ(inet_pton(99, "1.2.3.4", b), -1);
    CHECK_EQ(errno, EAFNOSUPPORT);
}

TEST(ntop)
{
    char out[INET_ADDRSTRLEN];
    uint8_t a[4] = { 10, 0, 2, 15 };
    CHECK(inet_ntop(AF_INET, a, out, sizeof(out)) == out);
    CHECK_STR(out, "10.0.2.15");
    uint8_t max[4] = { 255, 255, 255, 255 };
    CHECK_STR(inet_ntop(AF_INET, max, out, sizeof(out)), "255.255.255.255");
    uint8_t mixed[4] = { 1, 20, 100, 0 };
    CHECK_STR(inet_ntop(AF_INET, mixed, out, sizeof(out)), "1.20.100.0");

    /* Ida e volta para todos os valores de um byte. */
    int round_trip_errors = 0;
    for (int v = 0; v < 256; v++)
    {
        uint8_t in[4] = { (uint8_t)v, (uint8_t)(255 - v), (uint8_t)(v / 2), 7 }, back[4];
        inet_ntop(AF_INET, in, out, sizeof(out));
        round_trip_errors += inet_pton(AF_INET, out, back) != 1 || memcmp(in, back, 4) != 0;
    }
    CHECK_EQ(round_trip_errors, 0);

    errno = 0;
    CHECK(inet_ntop(AF_INET, max, out, 15) == NULL);   /* precisa de 16 com o '\0' */
    CHECK_EQ(errno, ENOSPC);
    char small[8];
    uint8_t four[4] = { 1, 2, 3, 4 };
    CHECK_STR(inet_ntop(AF_INET, four, small, sizeof(small)), "1.2.3.4");   /* cabe exato */
    errno = 0;
    CHECK(inet_ntop(99, four, small, sizeof(small)) == NULL);
    CHECK_EQ(errno, EAFNOSUPPORT);
}

int main(void)
{
    RUN(pton_valid);
    RUN(pton_invalid);
    RUN(ntop);
    return test_summary("inet");
}
