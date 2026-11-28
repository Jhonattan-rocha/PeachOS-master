#ifndef PEACHOS_TEST_H
#define PEACHOS_TEST_H

/*
 * Mini framework de testes (host).
 *
 *   TEST(nome) { CHECK(cond); CHECK_EQ(a, b); CHECK_STR(a, b); }
 *   int main(void) { RUN(nome); return test_summary("modulo"); }
 */

#include <stdio.h>
#include <string.h>

static int test_failures = 0;
static int test_checks = 0;
static const char* test_current = "";

#define TEST(name) static void name(void)

#define RUN(name)                \
    do                           \
    {                            \
        test_current = #name;    \
        name();                  \
    } while (0)

#define FAIL_AT(fmt, ...)                                                            \
    do                                                                               \
    {                                                                                \
        test_failures++;                                                             \
        fprintf(stderr, "  FALHOU %s (%s:%d): " fmt "\n", test_current, __FILE__,    \
                __LINE__, __VA_ARGS__);                                              \
    } while (0)

#define CHECK(cond)                              \
    do                                           \
    {                                            \
        test_checks++;                           \
        if (!(cond))                             \
        {                                        \
            FAIL_AT("%s", #cond);                \
        }                                        \
    } while (0)

#define CHECK_EQ(actual, expected)                                                  \
    do                                                                              \
    {                                                                               \
        test_checks++;                                                              \
        long long _a = (long long)(actual), _e = (long long)(expected);             \
        if (_a != _e)                                                               \
        {                                                                           \
            FAIL_AT("%s == %lld, esperado %lld", #actual, _a, _e);                  \
        }                                                                           \
    } while (0)

#define CHECK_STR(actual, expected)                                                 \
    do                                                                              \
    {                                                                               \
        test_checks++;                                                              \
        const char* _a = (actual);                                                  \
        const char* _e = (expected);                                                \
        if (!_a || strcmp(_a, _e) != 0)                                             \
        {                                                                           \
            FAIL_AT("%s == \"%s\", esperado \"%s\"", #actual, _a ? _a : "(null)", _e); \
        }                                                                           \
    } while (0)

static inline int test_summary(const char* module)
{
    if (test_failures)
    {
        printf("  %-10s %d de %d verificações FALHARAM\n", module, test_failures, test_checks);
        return 1;
    }
    printf("  %-10s ok (%d verificações)\n", module, test_checks);
    return 0;
}

#endif
