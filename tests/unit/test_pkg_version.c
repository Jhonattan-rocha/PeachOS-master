/*
 * Especificação da comparação de versões da libpkg (decisão D4).
 *
 * A ordem é a do `vercmp` do pacman. Depois de publicada uma versão, mudar
 * esta tabela quebra atualizações: ela é escrita ANTES do código e só cresce.
 */

#include "tests/unit/test.h"
#include "version.h"

/* Cada linha está em ordem estritamente crescente. */
static const char* const chains[][8] = {
    /* as duas linhas da documentação do vercmp(8) */
    { "1.0a", "1.0b", "1.0beta", "1.0p", "1.0pre", "1.0rc", "1.0", "1.0.a" },
    { "1.0.a", "1.0.1", NULL },
    { "1", "1.0", "1.1", "1.1.1", "1.2", "2.0", "3.0.0", NULL },
    /* números comparam como números, não como texto */
    { "1.9", "1.10", "1.100", NULL },
    { "2.0-1", "2.0-2", "2.0-10", NULL },              /* revisão */
    { "2.0-9", "2.1-1", NULL },                         /* versão pesa mais que revisão */
    { "9.9-9", "1:0.1-1", "2:0.0-1", NULL },            /* época vence tudo */
    { "1.0rc1", "1.0rc2", "1.0", NULL },
};

/* Pares iguais apesar de escritos diferente. */
static const char* const equal_pairs[][2] = {
    { "1.0", "1.0" },
    { "1.01", "1.1" },          /* zeros à esquerda */
    { "0:1.0-1", "1.0-1" },     /* época ausente = 0 */
    { "1.0-1", "1.0" },         /* revisão só conta se as duas têm */
    { "1_0", "1.0" },           /* separadores de mesmo tamanho são iguais */
};

TEST(chains_are_ordered)
{
    for (size_t c = 0; c < sizeof(chains) / sizeof(chains[0]); c++)
    {
        for (int i = 0; i < 8 && chains[c][i]; i++)
        {
            for (int j = 0; j < 8 && chains[c][j]; j++)
            {
                int expected = i < j ? -1 : (i > j ? 1 : 0);
                int got = pkg_vercmp(chains[c][i], chains[c][j]);
                if (got != expected)
                {
                    FAIL_AT("vercmp(%s, %s) = %d, esperado %d", chains[c][i], chains[c][j], got, expected);
                }
                test_checks++;
            }
        }
    }
}

TEST(equal_versions)
{
    for (size_t i = 0; i < sizeof(equal_pairs) / sizeof(equal_pairs[0]); i++)
    {
        CHECK_EQ(pkg_vercmp(equal_pairs[i][0], equal_pairs[i][1]), 0);
        CHECK_EQ(pkg_vercmp(equal_pairs[i][1], equal_pairs[i][0]), 0);
    }
}

TEST(validation)
{
    CHECK(pkg_version_valid("1.2.0-1"));
    CHECK(pkg_version_valid("2:1.0rc1-3"));
    CHECK(pkg_version_valid("2024.11.28-1.1"));
    CHECK(!pkg_version_valid("1.2.0"));         /* falta a revisão */
    CHECK(!pkg_version_valid("-1"));            /* falta a versão  */
    CHECK(!pkg_version_valid("1.0-a"));         /* revisão é numérica */
    CHECK(!pkg_version_valid("1.0-1-2"));       /* um único '-' */
    CHECK(!pkg_version_valid("1 0-1"));         /* espaço */
    CHECK(!pkg_version_valid("x:1.0-1"));       /* época numérica */
    CHECK(!pkg_version_valid(""));
}

TEST(dependency_constraints)
{
    struct pkg_dep d;
    CHECK_EQ(pkg_dep_parse("libfoo>=2.0", &d), 0);
    CHECK_STR(d.name, "libfoo");
    CHECK_EQ(d.op, PKG_DEP_GE);
    CHECK_STR(d.version, "2.0");
    CHECK(pkg_dep_satisfied(&d, "2.0-1"));
    CHECK(pkg_dep_satisfied(&d, "10.0-1"));
    CHECK(!pkg_dep_satisfied(&d, "1.9-5"));

    CHECK_EQ(pkg_dep_parse("editor", &d), 0);
    CHECK_EQ(d.op, PKG_DEP_ANY);
    CHECK(pkg_dep_satisfied(&d, "0.1-1"));

    CHECK_EQ(pkg_dep_parse("x<1.0", &d), 0);
    CHECK_EQ(d.op, PKG_DEP_LT);
    CHECK_EQ(pkg_dep_parse("x=1.0-2", &d), 0);
    CHECK(pkg_dep_satisfied(&d, "1.0-2") && !pkg_dep_satisfied(&d, "1.0-3"));

    CHECK(pkg_dep_parse(">=1.0", &d) < 0);            /* sem nome  */
    CHECK(pkg_dep_parse("Lib>=1.0", &d) < 0);         /* maiúscula */
    CHECK(pkg_dep_parse("lib>=", &d) < 0);            /* sem versão */
}

TEST(names)
{
    CHECK(pkg_name_valid("hello"));
    CHECK(pkg_name_valid("jogo-da-velha"));
    CHECK(pkg_name_valid("lib+extra_2.0"));
    CHECK(!pkg_name_valid(""));
    CHECK(!pkg_name_valid("Hello"));
    CHECK(!pkg_name_valid("-comeca-com-hifen"));
    CHECK(!pkg_name_valid("com espaco"));
    CHECK(!pkg_name_valid("../fuga"));
    char long_name[80];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[79] = '\0';
    CHECK(!pkg_name_valid(long_name));                /* mais de 64 */
}

int main(void)
{
    RUN(chains_are_ordered);
    RUN(equal_versions);
    RUN(validation);
    RUN(dependency_constraints);
    RUN(names);
    return test_summary("version");
}
