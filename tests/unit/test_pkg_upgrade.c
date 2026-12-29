/*
 * pkg_upgrade: trocar a versão instalada numa transação só, com as regras
 * de configuração, dependências e queda de energia em qualquer passo.
 * Pacotes: tests/unit/pkg_upgrade_fixtures.py.
 */

#include "tests/unit/test.h"
#include "fs.h"
#include "os.h"
#include "transaction.h"
#include <stdlib.h>

static char dir[] = "/tmp/peachos-upgrade-XXXXXX";
static char root[128];
static struct pkg_db db;

static char notices_text[2048];
static void on_notice(const char* message, void* ctx)
{
    size_t len = strlen(notices_text);
    snprintf(notices_text + len, sizeof(notices_text) - len, "%s\n", message);
}
static const struct pkg_options opts = { .arch = "i686", .abi = 1, .notice = on_notice };

static const char* package(const char* name)
{
    static char path[2][256];
    static int which;
    which ^= 1;
    snprintf(path[which], sizeof(path[which]), "%s/%s.pkg", dir, name);
    return path[which];
}

static const char* at(const char* relative)
{
    static char path[2][512];
    static int which;
    which ^= 1;
    snprintf(path[which], sizeof(path[which]), "%s/%s", root, relative);
    return path[which];
}

static bool exists(const char* relative)
{
    struct pkg_os_stat st;
    return pkg_os_stat(at(relative), &st) == PKG_OK;
}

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

static void write_text(const char* relative, const char* text)
{
    CHECK_EQ(pkg_fs_write_all(at(relative), text, strlen(text)), PKG_OK);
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

static bool version_is(const char* name, const char* version)
{
    struct pkg_manifest m;
    if (pkg_db_get(&db, name, &m) != PKG_OK)
    {
        return false;
    }
    bool same = strcmp(m.version, version) == 0;
    pkg_manifest_free(&m);
    return same;
}

static int install(const char* name)
{
    return pkg_install(&db, package(name), &opts);
}

static int upgrade(const char* name)
{
    notices_text[0] = '\0';
    return pkg_upgrade(&db, package(name), &opts);
}

static int count_visit(const char* name, bool is_dir, void* ctx)
{
    (*(int*)ctx)++;
    return 0;
}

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

TEST(replaces_the_version)
{
    fresh_root();
    CHECK_EQ(install("cfg-1"), PKG_OK);
    CHECK_EQ(upgrade("cfg-2"), PKG_OK);
    CHECK(version_is("cfg", "2.0-1"));
    CHECK(has_text("BIN/cfg.elf", "v2"));
    CHECK(has_text("SHARE/cfg2/novo.txt", "novo\n"));
    CHECK(!exists("SHARE/cfg/velho.txt"));   /* a versão nova não tem */
    CHECK(!exists("SHARE/cfg"));             /* e o diretório ficou sem dono */
    CHECK(!exists("ETC/outro.conf"));        /* configuração intocada: sai */
    CHECK(!exists("ETC/outro.conf.pkgsave"));
    CHECK(has_text("ETC/cfg.conf", "cor = azul\n"));
    CHECK_EQ(pkg_check(&db, "cfg", NULL, NULL), 0);
    CHECK_EQ(journal_entries(), 0);
    CHECK(notices_text[0] == '\0');          /* nada a avisar */
}

TEST(refuses_same_older_or_missing)
{
    CHECK_EQ(upgrade("cfg-2"), PKG_EEXIST);
    CHECK(detail_has("ja esta na versao 2.0-1"));
    CHECK_EQ(upgrade("cfg-1"), PKG_EINVAL);
    CHECK(detail_has("mais antigo que o instalado (2.0-1); use --force"));
    CHECK(version_is("cfg", "2.0-1"));
    CHECK_EQ(upgrade("outro"), PKG_ENOENT);
    CHECK(detail_has("nao esta instalado"));
    CHECK_EQ(install("cfg-3"), PKG_EEXIST);
    CHECK(detail_has("pkg upgrade"));

    /* Voltar de versão: só com --force, e com aviso. */
    struct pkg_options force = opts;
    force.force = true;
    notices_text[0] = '\0';
    CHECK_EQ(pkg_upgrade(&db, package("cfg-1"), &force), PKG_OK);
    CHECK(strstr(notices_text, "voltando 'cfg' de 2.0-1 para 1.0-1") != NULL);
    CHECK(version_is("cfg", "1.0-1") && exists("SHARE/cfg/velho.txt"));
    CHECK_EQ(pkg_check(&db, "cfg", NULL, NULL), 0);
}

/* As três regras de configuração (e a quarta: a que some na versão nova). */
TEST(configuration_rules)
{
    fresh_root();
    CHECK_EQ(install("cfg-1"), PKG_OK);
    CHECK_EQ(upgrade("cfg-3"), PKG_OK);   /* intocada pelo usuário: troca em silêncio */
    CHECK(has_text("ETC/cfg.conf", "cor = verde\n"));
    CHECK(!exists("ETC/cfg.conf.pkgnew"));

    fresh_root();
    CHECK_EQ(install("cfg-1"), PKG_OK);
    write_text("ETC/cfg.conf", "cor = roxo\n");
    write_text("ETC/outro.conf", "x = 2\n");
    CHECK_EQ(upgrade("cfg-2"), PKG_OK);   /* mudada pelo usuário, igual no pacote: fica */
    CHECK(has_text("ETC/cfg.conf", "cor = roxo\n"));
    CHECK(!exists("ETC/cfg.conf.pkgnew"));
    CHECK(has_text("ETC/outro.conf.pkgsave", "x = 2\n"));   /* sumiu da versão nova */
    CHECK(strstr(notices_text, "ETC/outro.conf foi modificado: guardado como") != NULL);

    CHECK_EQ(upgrade("cfg-3"), PKG_OK);   /* mudada pelos dois: a nova vai para .pkgnew */
    CHECK(has_text("ETC/cfg.conf", "cor = roxo\n"));
    CHECK(has_text("ETC/cfg.conf.pkgnew", "cor = verde\n"));
    CHECK(strstr(notices_text, "ETC/cfg.conf foi modificado: a versao nova ficou em ETC/cfg.conf.pkgnew") != NULL);
    CHECK_EQ(pkg_check(&db, "cfg", NULL, NULL), 0);   /* configuração mudada não é problema */
}

TEST(dependencies)
{
    fresh_root();
    CHECK_EQ(install("cfg-1"), PKG_OK);
    CHECK_EQ(upgrade("cfg-4"), PKG_EDEPEND);
    CHECK(detail_has("precisa de: nada>=1"));
    CHECK(version_is("cfg", "1.0-1"));

    /* Quem dependia da versão que sai não pode quebrar. */
    CHECK_EQ(install("libfoo-2"), PKG_OK);
    CHECK_EQ(install("app"), PKG_OK);
    CHECK_EQ(upgrade("libfoo-3"), PKG_EDEPEND);
    CHECK(detail_has("'libfoo' 3.0-1 quebraria: app (precisa de libfoo<3.0)"));
    CHECK(has_text("LIB/libfoo.txt", "foo 2"));

    struct pkg_options force = opts;
    force.force = true;
    notices_text[0] = '\0';
    CHECK_EQ(pkg_upgrade(&db, package("libfoo-3"), &force), PKG_OK);
    CHECK(strstr(notices_text, "quebra: app") != NULL);
    CHECK(has_text("LIB/libfoo.txt", "foo 3"));
}

TEST(file_conflicts)
{
    fresh_root();
    CHECK_EQ(install("cfg-2"), PKG_OK);
    CHECK_EQ(install("outro"), PKG_OK);
    CHECK_EQ(upgrade("cfg-5"), PKG_ECONFLICT);
    CHECK(detail_has("'BIN/outro.elf' ja pertence ao pacote 'outro'"));
    CHECK_EQ(upgrade("cfg-6"), PKG_ECONFLICT);
    CHECK(detail_has("muda entre arquivo e diretorio"));
    CHECK(version_is("cfg", "2.0-1"));
    CHECK_EQ(pkg_check(&db, "cfg", NULL, NULL), 0);
    CHECK_EQ(journal_entries(), 0);
}

/*
 * Queda de energia em cada passo de cfg 1 → 3, com as duas configurações
 * mudadas pelo usuário (uma vira .pkgnew, a outra .pkgsave). Passos:
 * preparar 3 arquivos (1-3), confirmar (4), 7 itens da versão nova (5-11),
 * 2 arquivos que saem (12-13), SHARE/cfg (14), o banco (15).
 */
TEST(interrupted_upgrade_at_every_step)
{
    int n;
    for (n = 1; n < 60; n++)
    {
        fresh_root();
        CHECK_EQ(install("cfg-1"), PKG_OK);
        write_text("ETC/cfg.conf", "cor = roxo\n");
        write_text("ETC/outro.conf", "x = 2\n");
        struct pkg_options crash = opts;
        crash.interrupt_after = n;
        int res = pkg_upgrade(&db, package("cfg-3"), &crash);
        if (res == PKG_OK)
        {
            break;
        }
        CHECK_EQ(res, PKG_EIO);

        CHECK_EQ(pkg_db_open(&db, root, false), PKG_OK);   /* "reinicia" */
        CHECK_EQ(pkg_recover(&db, &opts), 1);
        CHECK_EQ(journal_entries(), 0);
        CHECK_EQ(pkg_check(&db, "cfg", NULL, NULL), 0);
        CHECK(has_text("ETC/cfg.conf", "cor = roxo\n"));   /* a do usuário, sempre */
        if (n >= 4)
        {
            CHECK(version_is("cfg", "3.0-1"));
            CHECK(has_text("BIN/cfg.elf", "v3"));
            CHECK(has_text("ETC/cfg.conf.pkgnew", "cor = verde\n"));
            CHECK(has_text("ETC/outro.conf.pkgsave", "x = 2\n"));
            CHECK(!exists("SHARE/cfg") && exists("SHARE/cfg2/novo.txt"));
        }
        else
        {
            CHECK(version_is("cfg", "1.0-1"));
            CHECK(has_text("BIN/cfg.elf", "v1"));
            CHECK(exists("SHARE/cfg/velho.txt") && !exists("SHARE/cfg2"));
            CHECK(has_text("ETC/outro.conf", "x = 2\n"));
        }
    }
    CHECK_EQ(n, 16);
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
    snprintf(cmd, sizeof(cmd), "python3 pkg_upgrade_fixtures.py %s", dir);
    if (system(cmd) != 0)
    {
        fprintf(stderr, "pkg_upgrade_fixtures.py falhou\n");
        return 1;
    }

    RUN(replaces_the_version);
    RUN(refuses_same_older_or_missing);
    RUN(configuration_rules);
    RUN(dependencies);
    RUN(file_conflicts);
    RUN(interrupted_upgrade_at_every_step);

    if (pkg_fs_remove_tree(dir) != PKG_OK)
    {
        fprintf(stderr, "aviso: nao consegui limpar %s: %s\n", dir, pkg_error_detail());
    }
    return test_summary("upgrade");
}
