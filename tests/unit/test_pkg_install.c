/*
 * Instalação, remoção, conferência e recuperação depois de queda de energia
 * (decisão D8), numa raiz temporária, com pacotes gerados pelo mkpkg.py
 * (tests/unit/pkg_install_fixtures.py diz para que serve cada um).
 */

#include "tests/unit/test.h"
#include "fs.h"
#include "os.h"
#include "transaction.h"
#include <stdlib.h>

static char dir[] = "/tmp/peachos-install-XXXXXX";
static char root[128];
static struct pkg_db db;

static const struct pkg_options system_opts = { .arch = "i686", .abi = 1 };

static char notice_text[1024];
static int notices;

static void on_notice(const char* message, void* ctx)
{
    snprintf(notice_text, sizeof(notice_text), "%s", message);
    notices++;
}

static const struct pkg_options notice_opts = { .arch = "i686", .abi = 1, .notice = on_notice };

static const char* package(const char* name)
{
    static char path[256];
    snprintf(path, sizeof(path), "%s/%s.pkg", dir, name);
    return path;
}

static const char* at(const char* relative)
{
    static char path[2][512];
    static int which;
    which ^= 1;
    snprintf(path[which], sizeof(path[which]), "%s/%s", root, relative);
    return path[which];
}

static int install(const char* name)
{
    return pkg_install(&db, package(name), &system_opts);
}

static int install_with(const char* name, const struct pkg_options* opts)
{
    return pkg_install(&db, package(name), opts);
}

static int remove_pkg(const char* name)
{
    return pkg_remove(&db, name, &system_opts);
}

static bool exists(const char* relative)
{
    struct pkg_os_stat st;
    return pkg_os_stat(at(relative), &st) == PKG_OK;
}

static bool installed(const char* name)
{
    struct pkg_manifest m;
    if (pkg_db_get(&db, name, &m) != PKG_OK)
    {
        return false;
    }
    pkg_manifest_free(&m);
    return true;
}

static void write_text(const char* relative, const char* text)
{
    CHECK_EQ(pkg_fs_write_all(at(relative), text, strlen(text)), PKG_OK);
}

/* Compara o conteúdo de um arquivo da raiz com @p expected. */
static bool has_text(const char* relative, const char* expected)
{
    char* text;
    size_t len;
    if (pkg_fs_read_all(at(relative), 1 << 20, &text, &len) != PKG_OK)
    {
        return false;
    }
    bool same = strcmp(text, expected) == 0;
    free(text);
    return same;
}

static bool detail_has(const char* piece)
{
    if (strstr(pkg_error_detail(), piece))
    {
        return true;
    }
    fprintf(stderr, "    detalhe: '%s' (esperava '%s')\n", pkg_error_detail(), piece);
    return false;
}

static int count_visit(const char* name, bool is_dir, void* ctx)
{
    (*(int*)ctx)++;
    return 0;
}

/* Entradas no diário. Depois de qualquer operação ou recuperação: zero. */
static int journal_entries(void)
{
    int n = 0;
    pkg_os_listdir(at("VAR/LIB/PKG/STAGE"), count_visit, &n);
    return n;
}

static void fresh_root(void)
{
    CHECK_EQ(pkg_fs_remove_tree(root), PKG_OK);
    CHECK_EQ(pkg_os_mkdir(root), PKG_OK);
    CHECK_EQ(pkg_db_open(&db, root, true), PKG_OK);
}

struct problems
{
    int missing, type, modified, config;
};

static void on_problem(const char* pkg, const char* path, enum pkg_check_problem problem, void* ctx)
{
    struct problems* p = ctx;
    switch (problem)
    {
    case PKG_CHECK_MISSING:  p->missing++; break;
    case PKG_CHECK_TYPE:     p->type++; break;
    case PKG_CHECK_MODIFIED: p->modified++; break;
    case PKG_CHECK_CONFIG:   p->config++; break;
    }
}

/* ---- Instalação ---------------------------------------------------------- */

TEST(installs_with_dependencies)
{
    fresh_root();
    CHECK_EQ(install("hello"), PKG_EDEPEND);
    CHECK(detail_has("precisa de: base"));
    CHECK(!exists("BIN/hello.elf"));

    CHECK_EQ(install("base"), PKG_OK);
    CHECK_EQ(install("hello"), PKG_OK);
    CHECK(installed("base") && installed("hello"));
    CHECK(exists("BIN/hello.elf"));
    CHECK(has_text("SHARE/hello/Leia me.txt", "Leia-me do hello\n"));
    CHECK_EQ(pkg_check(&db, "hello", NULL, NULL), 0);
    CHECK_EQ(pkg_check(&db, "base", NULL, NULL), 0);
    CHECK_EQ(journal_entries(), 0);

    char owner[PKG_NAME_MAX + 1];
    CHECK_EQ(pkg_db_owner(&db, "BIN/hello.elf", owner), PKG_OK);
    CHECK_STR(owner, "hello");

    CHECK_EQ(install("hello"), PKG_EEXIST);
    CHECK(detail_has("ja esta instalado (versao 1.0-1)"));
}

TEST(refuses_incompatible)
{
    CHECK_EQ(install("futuro"), PKG_EINCOMPATIBLE);
    CHECK(detail_has("precisa da ABI 99"));
    CHECK_EQ(install("x64"), PKG_EINCOMPATIBLE);
    CHECK(detail_has("x86_64"));
    CHECK(!exists("BIN/futuro.elf") && !exists("BIN/x64.elf"));

    /* Sem arch/abi nas opções, nada é conferido (útil em testes). */
    struct pkg_options anything = { 0 };
    CHECK_EQ(pkg_install(&db, package("futuro"), &anything), PKG_OK);
    CHECK_EQ(pkg_remove(&db, "futuro", &anything), PKG_OK);
}

TEST(provides_satisfy_dependencies)
{
    CHECK_EQ(install("app"), PKG_EDEPEND);
    CHECK(detail_has("foo>=2.0"));
    CHECK_EQ(install("libfoo"), PKG_OK);
    CHECK_EQ(install("app"), PKG_OK);

    CHECK_EQ(remove_pkg("libfoo"), PKG_EDEPEND);
    CHECK(detail_has("necessario para: app"));
    CHECK(installed("libfoo") && exists("LIB/libfoo.txt"));

    CHECK_EQ(remove_pkg("app"), PKG_OK);
    CHECK_EQ(remove_pkg("libfoo"), PKG_OK);
    CHECK(!exists("LIB"));    /* só libfoo listava LIB/, e ficou vazio */
    CHECK(exists("BIN"));     /* base e hello listam BIN/ */
}

TEST(declared_conflicts_both_ways)
{
    CHECK_EQ(install("conflito"), PKG_ECONFLICT);
    CHECK(detail_has("'conflito' conflita com 'hello'"));

    CHECK_EQ(remove_pkg("hello"), PKG_OK);
    CHECK_EQ(install("conflito"), PKG_OK);
    CHECK_EQ(install("hello"), PKG_ECONFLICT);
    CHECK(detail_has("'conflito', que esta instalado, conflita com 'hello'"));
    CHECK_EQ(remove_pkg("conflito"), PKG_OK);
    CHECK_EQ(install("hello"), PKG_OK);
}

TEST(file_conflicts)
{
    CHECK_EQ(install("intruso"), PKG_ECONFLICT);
    CHECK(detail_has("'BIN/hello.elf' ja pertence ao pacote 'hello'"));
    CHECK_EQ(pkg_check(&db, "hello", NULL, NULL), 0);   /* intacto */

    /* Arquivo sem dono: recusado, a não ser com --force. */
    write_text("BIN/solto.elf", "do usuario");
    CHECK_EQ(install("solto"), PKG_ECONFLICT);
    CHECK(detail_has("--force"));
    CHECK(has_text("BIN/solto.elf", "do usuario"));
    struct pkg_options force = notice_opts;
    force.force = true;
    notices = 0;
    CHECK_EQ(install_with("solto", &force), PKG_OK);
    CHECK(has_text("BIN/solto.elf", "do pacote"));
    CHECK_EQ(notices, 1);
    CHECK_EQ(remove_pkg("solto"), PKG_OK);

    /* --force é para arquivo sem dono; o de outro pacote, nunca. */
    CHECK_EQ(install_with("intruso", &force), PKG_ECONFLICT);
    CHECK(detail_has("ja pertence ao pacote 'hello'"));
    CHECK_EQ(pkg_check(&db, "hello", NULL, NULL), 0);

    /* Um arquivo onde o pacote precisa de um diretório. */
    write_text("LIB", "sou um arquivo");
    CHECK_EQ(install("libfoo"), PKG_ECONFLICT);
    CHECK(detail_has("'LIB'"));
    CHECK_EQ(pkg_os_remove(at("LIB")), PKG_OK);
}

TEST(corrupted_package_leaves_nothing)
{
    CHECK_EQ(install("corrompido"), PKG_ECHECKSUM);
    CHECK(!installed("corrompido"));
    CHECK(!exists("BIN/corrompido.elf"));
    CHECK_EQ(journal_entries(), 0);
    CHECK_EQ(install("nao-existe"), PKG_ENOENT);
}

/* ---- Conferência e remoção ----------------------------------------------- */

TEST(check_finds_changes)
{
    struct problems p = { 0 };
    write_text("BIN/hello.elf", "trocado");
    CHECK_EQ(pkg_check(&db, "hello", on_problem, &p), 1);
    CHECK_EQ(p.modified, 1);

    CHECK_EQ(pkg_os_remove(at("BIN/hello.elf")), PKG_OK);
    memset(&p, 0, sizeof(p));
    CHECK_EQ(pkg_check(&db, "hello", on_problem, &p), 1);
    CHECK_EQ(p.missing, 1);

    /* Configuração (`backup`) modificada é aviso, não problema. */
    write_text("ETC/base.conf", "cor = verde\n");
    memset(&p, 0, sizeof(p));
    CHECK_EQ(pkg_check(&db, "base", on_problem, &p), 0);
    CHECK_EQ(p.config, 1);

    /* Remover com arquivo faltando funciona; reinstalar conserta. */
    CHECK_EQ(remove_pkg("hello"), PKG_OK);
    CHECK_EQ(install("hello"), PKG_OK);
    CHECK_EQ(pkg_check(&db, "hello", NULL, NULL), 0);
    CHECK_EQ(pkg_check(&db, "nao-instalado", NULL, NULL), PKG_ENOENT);
}

TEST(essential_and_modified_config)
{
    CHECK_EQ(remove_pkg("base"), PKG_EPERM);
    CHECK(detail_has("essencial"));
    CHECK(installed("base"));

    struct pkg_options force = notice_opts;
    force.force = true;
    notices = 0;
    CHECK_EQ(pkg_remove(&db, "base", &force), PKG_OK);
    CHECK_EQ(notices, 3);   /* essencial, necessário para hello, .pkgsave */
    CHECK(strstr(notice_text, "ETC/base.conf.pkgsave") != NULL);
    CHECK(!exists("ETC/base.conf"));
    CHECK(has_text("ETC/base.conf.pkgsave", "cor = verde\n"));
    CHECK(exists("ETC"));             /* não ficou vazio: tem o .pkgsave */
    CHECK(!exists("SHARE/base"));
    CHECK(exists("SHARE/hello"));     /* de hello */

    /* Reinstalar e remover sem mexer: a configuração original sai sem .pkgsave novo. */
    CHECK_EQ(install("base"), PKG_OK);
    notices = 0;
    CHECK_EQ(pkg_remove(&db, "base", &force), PKG_OK);
    CHECK_EQ(notices, 2);
    CHECK(!exists("ETC/base.conf"));
    CHECK(has_text("ETC/base.conf.pkgsave", "cor = verde\n"));
}

/* ---- Quedas de energia --------------------------------------------------- */

/* "Reinicia": abre o banco de novo e deixa o pkg terminar o que ficou. */
static void reboot_and_recover(void)
{
    CHECK_EQ(pkg_db_open(&db, root, false), PKG_OK);
    notices = 0;
    CHECK_EQ(pkg_recover(&db, &notice_opts), 1);
    CHECK(notices >= 1);   /* "concluindo..." (e o .pkgsave, se for o caso) */
    CHECK_EQ(journal_entries(), 0);
}

/*
 * A energia cai depois do passo 1, 2, 3... de instalar hello (2 arquivos e
 * 3 diretórios). Passos: preparar os 2 arquivos (1-2), confirmar (3), cada
 * item do .FILES (4-8), registrar no banco (9). Antes da confirmação a
 * recuperação desfaz; depois, termina. Nunca sobra um meio-termo.
 */
TEST(interrupted_install_at_every_step)
{
    int n;
    for (n = 1; n < 50; n++)
    {
        fresh_root();
        CHECK_EQ(install("base"), PKG_OK);
        struct pkg_options crash = system_opts;
        crash.interrupt_after = n;
        int res = install_with("hello", &crash);
        if (res == PKG_OK)
        {
            break;
        }
        CHECK_EQ(res, PKG_EIO);
        reboot_and_recover();

        bool committed = n >= 3;
        CHECK_EQ(installed("hello"), committed);
        if (committed)
        {
            CHECK_EQ(pkg_check(&db, "hello", NULL, NULL), 0);
            CHECK(strstr(notice_text, "concluindo a instalacao") != NULL);
        }
        else
        {
            CHECK(!exists("BIN/hello.elf") && !exists("SHARE/hello"));
            CHECK(strstr(notice_text, "descartando") != NULL);
        }
    }
    CHECK_EQ(n, 10);   /* 9 passos; com 10, nada interrompe */
}

/* Remover hello: confirmar (1), 2 arquivos (2-3), SHARE/hello (4).
 * BIN/ e SHARE/ ficam: base também os lista. */
TEST(interrupted_remove_at_every_step)
{
    int n;
    for (n = 1; n < 50; n++)
    {
        fresh_root();
        CHECK_EQ(install("base"), PKG_OK);
        CHECK_EQ(install("hello"), PKG_OK);
        struct pkg_options crash = system_opts;
        crash.interrupt_after = n;
        int res = pkg_remove(&db, "hello", &crash);
        if (res == PKG_OK)
        {
            break;
        }
        CHECK_EQ(res, PKG_EIO);
        reboot_and_recover();
        CHECK(!installed("hello"));
        CHECK(!exists("BIN/hello.elf") && !exists("SHARE/hello"));
        CHECK(exists("BIN") && exists("SHARE"));
        CHECK_EQ(pkg_check(&db, "base", NULL, NULL), 0);
    }
    CHECK_EQ(n, 5);
}

/* A configuração modificada sobrevive a uma queda em qualquer ponto.
 * Confirmar (1), ETC/base.conf (2), SHARE/base/docs.txt (3), SHARE/base
 * (4), BIN, ETC e SHARE (5-7). ETC não sai: tem o .pkgsave. */
TEST(interrupted_remove_keeps_config)
{
    int n;
    for (n = 1; n < 50; n++)
    {
        fresh_root();
        CHECK_EQ(install("base"), PKG_OK);
        write_text("ETC/base.conf", "cor = roxo\n");
        struct pkg_options crash = system_opts;
        crash.force = true;
        crash.interrupt_after = n;
        int res = pkg_remove(&db, "base", &crash);
        if (res == PKG_OK)
        {
            break;
        }
        CHECK_EQ(res, PKG_EIO);
        reboot_and_recover();
        CHECK(!installed("base") && !exists("ETC/base.conf"));
        CHECK(has_text("ETC/base.conf.pkgsave", "cor = roxo\n"));
    }
    CHECK_EQ(n, 8);
}

/* Qualquer operação termina a pendente antes de começar a sua. */
TEST(next_operation_recovers_first)
{
    fresh_root();
    CHECK_EQ(install("base"), PKG_OK);
    struct pkg_options crash = system_opts;
    crash.interrupt_after = 5;
    CHECK_EQ(install_with("hello", &crash), PKG_EIO);
    CHECK(!installed("hello"));
    CHECK_EQ(install("libfoo"), PKG_OK);
    CHECK(installed("hello") && installed("libfoo"));
    CHECK_EQ(pkg_check(&db, "hello", NULL, NULL), 0);
    CHECK_EQ(journal_entries(), 0);
}

int main(void)
{
    if (!mkdtemp(dir))
    {
        perror("mkdtemp");
        return 1;
    }
    snprintf(root, sizeof(root), "%s/raiz", dir);
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "python3 pkg_install_fixtures.py %s", dir);
    if (system(cmd) != 0)
    {
        fprintf(stderr, "pkg_install_fixtures.py falhou\n");
        return 1;
    }

    RUN(installs_with_dependencies);
    RUN(refuses_incompatible);
    RUN(provides_satisfy_dependencies);
    RUN(declared_conflicts_both_ways);
    RUN(file_conflicts);
    RUN(corrupted_package_leaves_nothing);
    RUN(check_finds_changes);
    RUN(essential_and_modified_config);
    RUN(interrupted_install_at_every_step);
    RUN(interrupted_remove_at_every_step);
    RUN(interrupted_remove_keeps_config);
    RUN(next_operation_recovers_first);

    if (pkg_fs_remove_tree(dir) != PKG_OK)
    {
        fprintf(stderr, "aviso: nao consegui limpar %s: %s\n", dir, pkg_error_detail());
    }
    return test_summary("install");
}
