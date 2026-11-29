/* SHA-256 da libpkg: vetores do FIPS 180 e conferência com o sha256sum. */

#include "tests/unit/test.h"
#include "sha256.h"
#include <stdlib.h>
#include <unistd.h>

static void hash_string(const char* text, char out[PKG_SHA256_HEX])
{
    struct pkg_sha256 ctx;
    uint8_t digest[32];
    pkg_sha256_init(&ctx);
    pkg_sha256_update(&ctx, text, strlen(text));
    pkg_sha256_final(&ctx, digest);
    pkg_sha256_hex(digest, out);
}

TEST(fips_vectors)
{
    char hex[PKG_SHA256_HEX];
    hash_string("", hex);
    CHECK_STR(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    hash_string("abc", hex);
    CHECK_STR(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    hash_string("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", hex);
    CHECK_STR(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

/* Um milhão de 'a', alimentado em pedaços de tamanhos irregulares. */
TEST(million_a_in_odd_chunks)
{
    static char block[1000];
    memset(block, 'a', sizeof(block));
    struct pkg_sha256 ctx;
    pkg_sha256_init(&ctx);
    size_t fed = 0, step = 1;
    while (fed < 1000000)
    {
        size_t n = step < 1000000 - fed ? step : 1000000 - fed;
        if (n > sizeof(block))
        {
            n = sizeof(block);
        }
        pkg_sha256_update(&ctx, block, n);
        fed += n;
        step = step * 7 % 997 + 1;
    }
    uint8_t digest[32];
    char hex[PKG_SHA256_HEX];
    pkg_sha256_final(&ctx, digest);
    pkg_sha256_hex(digest, hex);
    CHECK_STR(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

/* Tamanhos em volta das fronteiras do bloco (55, 56, 64 bytes...) contra o sha256sum. */
TEST(matches_sha256sum)
{
    char path[] = "/tmp/peachos-sha-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);

    const size_t sizes[] = { 0, 1, 55, 56, 57, 63, 64, 65, 119, 120, 128, 4097 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
    {
        FILE* f = fopen(path, "wb");
        for (size_t b = 0; b < sizes[i]; b++)
        {
            fputc((int)(b * 31 + 7) & 0xFF, f);
        }
        fclose(f);

        char ours[PKG_SHA256_HEX];
        uint32_t size = 0;
        CHECK_EQ(pkg_sha256_file(path, ours, &size), PKG_OK);
        CHECK_EQ(size, sizes[i]);

        char cmd[128], theirs[80] = "";
        snprintf(cmd, sizeof(cmd), "sha256sum %s", path);
        FILE* p = popen(cmd, "r");
        CHECK(p && fscanf(p, "%64s", theirs) == 1);
        if (p)
        {
            pclose(p);
        }
        CHECK_STR(ours, theirs);
    }
    unlink(path);
    CHECK_EQ(pkg_sha256_file("/nao/existe", (char[PKG_SHA256_HEX]){ 0 }, NULL), PKG_ENOENT);
}

int main(void)
{
    RUN(fips_vectors);
    RUN(million_a_in_odd_chunks);
    RUN(matches_sha256sum);
    return test_summary("sha256");
}
