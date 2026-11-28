/*
 * selftest — testes que rodam DENTRO do PeachOS.
 *
 * Os testes unitários (tests/unit) rodam no Linux; estes exercitam o caminho
 * real: syscalls, páginas do kernel, sistema de arquivos no disco ATA.
 * Os testes de integração chamam `selftest <grupo>` e conferem o resumo.
 *
 *   selftest            todos os grupos
 *   selftest malloc     só um grupo
 */

#include "peachos.h"
#include "stdio/stdio.h"
#include "stdlib/stdlib.h"
#include "string/string.h"

static int checks = 0;
static int failures = 0;

#define CHECK(cond)                                                    \
    do                                                                 \
    {                                                                  \
        checks++;                                                      \
        if (!(cond))                                                   \
        {                                                              \
            failures++;                                                \
            printf("  FALHOU (linha %d): %s\n", __LINE__, #cond);     \
        }                                                              \
    } while (0)

/* ------------------------------------------------------------------------ */

static void test_malloc(void)
{
    /* Muitas alocações pequenas: o malloc antigo parava em 256. */
    enum { COUNT = 3000 };
    static unsigned char* ptrs[COUNT];
    int ok = 1;
    for (int i = 0; i < COUNT; i++)
    {
        size_t n = 1 + (size_t)(i * 37) % 300;
        ptrs[i] = malloc(n);
        if (!ptrs[i])
        {
            ok = 0;
            break;
        }
        memset(ptrs[i], i & 0xFF, n);
    }
    CHECK(ok);
    CHECK(malloc_check() == 0);

    int intact = 1;
    for (int i = 0; i < COUNT && ptrs[i]; i++)
    {
        size_t n = 1 + (size_t)(i * 37) % 300;
        for (size_t k = 0; k < n; k++)
        {
            intact &= ptrs[i][k] == (unsigned char)(i & 0xFF);
        }
    }
    CHECK(intact);

    for (int i = 0; i < COUNT; i += 2)
    {
        free(ptrs[i]);
    }
    for (int i = 1; i < COUNT; i += 2)
    {
        ptrs[i] = realloc(ptrs[i], 700);
        CHECK(ptrs[i] != NULL);
    }
    for (int i = 1; i < COUNT; i += 2)
    {
        free(ptrs[i]);
    }
    CHECK(malloc_check() == 0);

    /* Um bloco grande, escrito nas pontas (páginas reais do kernel). */
    size_t big = 4 * 1024 * 1024;
    unsigned char* p = malloc(big);
    CHECK(p != NULL);
    if (p)
    {
        p[0] = 0x11;
        p[big - 1] = 0x22;
        CHECK(p[0] == 0x11 && p[big - 1] == 0x22);
        free(p);
    }

    /* Esgotar o heap (32 MiB) devolve NULL em vez de travar. */
    void* chunks[64];
    int got = 0;
    while (got < 64 && (chunks[got] = malloc(1024 * 1024)) != NULL)
    {
        got++;
    }
    CHECK(got >= 20 && got < 64);
    for (int i = 0; i < got; i++)
    {
        free(chunks[i]);
    }
    CHECK(malloc_check() == 0);

    struct malloc_stats st;
    malloc_get_stats(&st);
    CHECK(st.free_blocks == 1);   /* tudo livre se juntou num bloco só */
}

/* ------------------------------------------------------------------------ */

struct group
{
    const char* name;
    void (*run)(void);
};

static const struct group groups[] = {
    { "malloc", test_malloc },
};

int main(int argc, char** argv)
{
    const char* only = argc > 1 ? argv[1] : NULL;
    int ran = 0;

    for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); i++)
    {
        if (only && strcmp(only, groups[i].name) != 0)
        {
            continue;
        }
        int before = failures;
        groups[i].run();
        printf("  %-8s %s\n", groups[i].name, failures == before ? "ok" : "FALHOU");
        ran++;
    }

    if (!ran)
    {
        printf("selftest: grupo desconhecido '%s'\n", only);
        return 2;
    }
    printf("selftest: %d verificacoes, %d falhas\n", checks, failures);
    return failures ? 1 : 0;
}
