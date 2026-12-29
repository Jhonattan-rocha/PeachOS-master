/*
 * Repositórios (decisão D11): o REPOS, o formato do INDEX, `pkg update`, o
 * resolvedor e `pkg install NOME`, contra repositórios gerados pelo
 * mkrepo.py (tests/unit/pkg_repo_fixtures.py).
 */

#include "tests/unit/test.h"
#include "fs.h"
#include "installed.h"
#include "os.h"
#include "repo.h"
#include "resolve.h"
#include "sync.h"
#include <stdlib.h>

static char dir[] = "/tmp/peachos-repo-XXXXXX";
static char root[128];
static struct pkg_db db;

static char notices_text[4096];
static void on_notice(const char* message, void* ctx)
{
    size_t len = strlen(notices_text);
    snprintf(notices_text + len, sizeof(notices_text) - len, "%s\n", message);
}
static const struct pkg_options opts = { .arch = "i686", .abi = 1, .notice = on_notice };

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

static bool detail_has(const char* piece)
{
    if (strstr(pkg_error_detail(), piece))
    {
        return true;
    }
    fprintf(stderr, "    detalhe: '%s' (esperava '%s')\n", pkg_error_detail(), piece);
    return false;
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

/* REPOS com as origens dos fixtures: "repo" vira <dir>/repo. */
static void write_repos(const char* first, const char* second)
{
    char text[1024];
    int n = snprintf(text, sizeof(text), "# teste\n[base]\norigin = %s/%s\n", dir, first);
    if (second)
    {
        snprintf(text + n, sizeof(text) - (size_t)n, "\n[extra]\norigin = %s/%s\n", dir, second);
    }
    CHECK_EQ(pkg_fs_mkdirs(root, "ETC/PKG"), PKG_OK);
    CHECK_EQ(pkg_fs_write_all(at(PKG_REPOS_FILE), text, strlen(text)), PKG_OK);
}

/* REPOS com nomes à escolha: repos_named("novo", "novo", "base", "repo"). */
static void repos_named(const char* name1, const char* dir1, const char* name2, const char* dir2)
{
    char text[1024];
    int n = snprintf(text, sizeof(text), "[%s]\norigin = %s/%s\n", name1, dir, dir1);
    if (name2)
    {
        snprintf(text + n, sizeof(text) - (size_t)n, "[%s]\norigin = %s/%s\n", name2, dir, dir2);
    }
    CHECK_EQ(pkg_fs_mkdirs(root, "ETC/PKG"), PKG_OK);
    CHECK_EQ(pkg_fs_write_all(at(PKG_REPOS_FILE), text, strlen(text)), PKG_OK);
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

static void fresh_root(void)
{
    CHECK_EQ(pkg_fs_remove_tree(root), PKG_OK);
    CHECK_EQ(pkg_os_mkdir(root), PKG_OK);
    CHECK_EQ(pkg_db_open(&db, root, true), PKG_OK);
    write_repos("repo", "extra");
}

/* ---- REPOS ------------------------------------------------------------- */

static int parse_repos(const char* text, struct pkg_repos* out)
{
    return pkg_repos_parse(text, strlen(text), out);
}

TEST(repos_config)
{
    struct pkg_repos r;
    CHECK_EQ(parse_repos("# comentario\n[base]\norigin = 1:/REPO\nnovidade = x\n\n[extra]\n"
                         "  origin = 0:/OUTRO  \n", &r), PKG_OK);
    CHECK_EQ(r.count, 2);
    CHECK_STR(r.items[0].name, "base");
    CHECK_STR(r.items[0].origin, "1:/REPO");
    CHECK_STR(r.items[1].origin, "0:/OUTRO");

    CHECK_EQ(parse_repos("[base]\n", &r), PKG_EFORMAT);
    CHECK(detail_has("nao tem 'origin'"));
    CHECK_EQ(parse_repos("origin = 1:/REPO\n", &r), PKG_EFORMAT);
    CHECK(detail_has("linha 1"));
    CHECK_EQ(parse_repos("[base]\norigin = a\n[base]\norigin = b\n", &r), PKG_EFORMAT);
    CHECK(detail_has("repetido"));
    CHECK_EQ(parse_repos("[Base]\norigin = a\n", &r), PKG_EFORMAT);
    CHECK_EQ(parse_repos("[base\norigin = a\n", &r), PKG_EFORMAT);
    CHECK_EQ(parse_repos("[base]\norigin = a\norigin = b\n", &r), PKG_EFORMAT);
    CHECK_EQ(parse_repos("", &r), PKG_OK);
    CHECK_EQ(r.count, 0);
}

/* ---- INDEX ------------------------------------------------------------- */

static int count_entries;
static struct pkg_sync_entry last_entry;

static int keep_last(struct pkg_sync_entry* e, void* ctx)
{
    pkg_manifest_free(&last_entry.m);
    last_entry = *e;
    count_entries++;
    return PKG_OK;
}

static int read_index_text(const char* text, const char* expect)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/index-teste", dir);
    pkg_fs_write_all(path, text, strlen(text));
    count_entries = 0;
    int count = -1;
    int res = pkg_index_read(path, expect, 0, keep_last, NULL, &count);
    if (res == PKG_OK && count != count_entries)
    {
        return -100;
    }
    return res;
}

#define SUM "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define HEADER "index = 1\nrepo = base\n"
#define PKG_A "format = 1\nname = a\nversion = 1.0-1\narch = i686\nabi = 1\n"

TEST(index_format)
{
    CHECK_EQ(read_index_text("# cabecalho\n" HEADER "novidade = sim\n\n\n" PKG_A
                             "chave_nova = ignorada\nrepo_file = a-1.0-1.pkg\nrepo_size = 42\n"
                             "repo_checksum = " SUM "\n", "base"), PKG_OK);
    CHECK_EQ(count_entries, 1);
    CHECK_STR(last_entry.m.name, "a");
    CHECK_STR(last_entry.file, "a-1.0-1.pkg");
    CHECK_EQ(last_entry.size, 42);
    CHECK_STR(last_entry.sha256, SUM + 7);

    /* sem final de linha no fim do arquivo */
    CHECK_EQ(read_index_text(HEADER "\n" PKG_A "repo_file = a.pkg\nrepo_size = 1\nrepo_checksum = " SUM,
                             NULL), PKG_OK);

    CHECK_EQ(read_index_text("index = 2\nrepo = base\n", NULL), PKG_EUNSUPPORTED);
    CHECK_EQ(read_index_text(PKG_A, NULL), PKG_EFORMAT);              /* sem cabeçalho */
    CHECK_EQ(read_index_text(HEADER, "extra"), PKG_EFORMAT);          /* outro repositório */
    CHECK(detail_has("nao de 'extra'"));
    CHECK_EQ(read_index_text("", NULL), PKG_EFORMAT);

    const char* bad_blocks[] = {
        PKG_A "repo_file = a.pkg\nrepo_size = 1\n",                             /* sem checksum */
        PKG_A "repo_file = a.pkg\nrepo_size = 1\nrepo_checksum = md5:abc\n",    /* outro algoritmo */
        PKG_A "repo_file = d/a.pkg\nrepo_size = 1\nrepo_checksum = " SUM "\n",  /* diretório */
        PKG_A "repo_file = .novo-a\nrepo_size = 1\nrepo_checksum = " SUM "\n",  /* nome reservado */
        PKG_A "repo_file = a.pkg\nrepo_size = -1\nrepo_checksum = " SUM "\n",
        "format = 1\nversion = 1.0-1\narch = i686\nabi = 1\nrepo_file = a.pkg\nrepo_size = 1\n"
        "repo_checksum = " SUM "\n",                                            /* sem name */
    };
    for (size_t i = 0; i < sizeof(bad_blocks) / sizeof(bad_blocks[0]); i++)
    {
        char text[1024];
        snprintf(text, sizeof(text), HEADER "\n%s", bad_blocks[i]);
        int res = read_index_text(text, NULL);
        CHECK_EQ(res, PKG_EFORMAT);
        if (res != PKG_EFORMAT)
        {
            fprintf(stderr, "    bloco %zu aceito\n", i);
        }
    }
    CHECK(detail_has("pacote na linha 4"));   /* cabeçalho nas linhas 1-2, branco na 3 */

    char twice[1024];
    snprintf(twice, sizeof(twice), HEADER "\n%s\n\n%s", PKG_A "repo_file = a.pkg\nrepo_size = 1\nrepo_checksum = " SUM,
             PKG_A "repo_file = b.pkg\nrepo_size = 1\nrepo_checksum = " SUM);
    CHECK_EQ(read_index_text(twice, NULL), PKG_EFORMAT);
    CHECK(detail_has("duas vezes"));
    pkg_manifest_free(&last_entry.m);
}

/* ---- update ------------------------------------------------------------- */

TEST(update_and_load)
{
    fresh_root();
    struct pkg_sync sync;
    CHECK_EQ(pkg_sync_load(&db, &sync), PKG_ENOENT);
    CHECK(detail_has("pkg update"));

    notices_text[0] = '\0';
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    CHECK(strstr(notices_text, "base: 13 pacote(s)") != NULL);
    CHECK(strstr(notices_text, "extra: 1 pacote(s)") != NULL);
    CHECK(exists("VAR/LIB/PKG/SYNC/base") && exists("VAR/LIB/PKG/SYNC/extra"));

    CHECK_EQ(pkg_sync_load(&db, &sync), PKG_OK);
    CHECK_EQ(sync.count, 14);
    const struct pkg_sync_entry* libfoo = pkg_sync_find(&sync, "libfoo");
    CHECK(libfoo && libfoo->repo == 0 && strcmp(libfoo->m.version, "2.0-1") == 0);   /* o 1º repo */
    struct pkg_dep dep;
    CHECK_EQ(pkg_dep_parse("libfoo>=3.0", &dep), PKG_OK);
    const struct pkg_sync_entry* newer = pkg_sync_provider(&sync, &dep);
    CHECK(newer && newer->repo == 1);                                                  /* só o extra serve */
    CHECK_EQ(pkg_dep_parse("foo", &dep), PKG_OK);
    const struct pkg_sync_entry* provider = pkg_sync_provider(&sync, &dep);
    CHECK(provider && strcmp(provider->m.name, "libfoo") == 0);
    pkg_sync_free(&sync);

    /* Um índice quebrado na origem não substitui o bom que já está no SYNC. */
    write_repos("quebrado", NULL);
    CHECK_EQ(pkg_update(&db, &opts), PKG_EFORMAT);
    CHECK(detail_has("base:"));
    CHECK(!exists("VAR/LIB/PKG/SYNC/.novo-base"));
    CHECK_EQ(pkg_sync_load(&db, &sync), PKG_OK);
    CHECK_EQ(sync.count, 13);
    pkg_sync_free(&sync);

    /* Uma origem fora do ar não impede as outras. */
    write_repos("nao-existe", "extra");
    notices_text[0] = '\0';
    CHECK_EQ(pkg_update(&db, &opts), PKG_ENOENT);
    CHECK(strstr(notices_text, "extra: 1 pacote(s)") != NULL);

    /* A rede ainda não existe: a origem é recusada com uma explicação. */
    char text[] = "[base]\norigin = tftp://10.0.2.2/REPO\n";
    CHECK_EQ(pkg_fs_write_all(at(PKG_REPOS_FILE), text, strlen(text)), PKG_OK);
    CHECK_EQ(pkg_update(&db, &opts), PKG_EUNSUPPORTED);
    CHECK(detail_has("com a rede"));
}

/* ---- resolvedor ----------------------------------------------------------- */

static int plan_for(const char* name, char* out, size_t size)
{
    struct pkg_sync sync;
    struct pkg_installed set;
    struct pkg_plan plan = { 0 };
    int res = pkg_sync_load(&db, &sync);
    if (res != PKG_OK)
    {
        return res;
    }
    pkg_installed_load(&db, &set);
    res = pkg_plan_add(&plan, &sync, &set, name);
    if (res == PKG_OK) res = pkg_plan_check(&plan, &set, &opts);
    out[0] = '\0';
    for (int i = 0; i < plan.count; i++)
    {
        size_t len = strlen(out);
        snprintf(out + len, size - len, "%s%s%s=%s", i ? " " : "", plan.items[i].upgrade ? "^" : "",
                 plan.items[i].e->m.name, plan.items[i].e->m.version);
    }
    pkg_plan_free(&plan);
    pkg_installed_free(&set);
    pkg_sync_free(&sync);
    return res;
}

TEST(resolver)
{
    fresh_root();
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    char plan[256];

    CHECK_EQ(plan_for("app", plan, sizeof(plan)), PKG_OK);   /* base ainda não instalado */
    CHECK_STR(plan, "libfoo=2.0-1 base=1.0-1 app=1.0-1");
    CHECK_EQ(plan_for("frase", plan, sizeof(plan)), PKG_OK);
    CHECK_STR(plan, "frase-dados=1.0-1 frase=1.0-1");
    CHECK_EQ(plan_for("precisa-novo", plan, sizeof(plan)), PKG_OK);
    CHECK_STR(plan, "libfoo=3.0-1 precisa-novo=1.0-1");       /* a 2.0 do base não serve */
    CHECK_EQ(plan_for("foo", plan, sizeof(plan)), PKG_OK);    /* pelo provide */
    CHECK_STR(plan, "libfoo=2.0-1");

    CHECK_EQ(plan_for("orfao", plan, sizeof(plan)), PKG_EDEPEND);
    CHECK(detail_has("'orfao' precisa de 'nao-existe>=1.0', que nenhum repositorio tem"));
    CHECK_EQ(plan_for("ciclo-a", plan, sizeof(plan)), PKG_EDEPEND);
    CHECK(detail_has("ciclo-a -> ciclo-b -> ciclo-a"));
    CHECK_EQ(plan_for("nao-existe", plan, sizeof(plan)), PKG_ENOENT);
    CHECK_EQ(plan_for("futuro", plan, sizeof(plan)), PKG_EINCOMPATIBLE);
    CHECK_EQ(plan_for("briga", plan, sizeof(plan)), PKG_ECONFLICT);
    CHECK(detail_has("'briga' e 'libfoo' estao no plano e conflitam"));

    /* O que já está instalado sai do plano. */
    CHECK_EQ(pkg_sync_install(&db, "base", &opts), PKG_OK);
    CHECK_EQ(plan_for("app", plan, sizeof(plan)), PKG_OK);
    CHECK_STR(plan, "libfoo=2.0-1 app=1.0-1");
    CHECK_EQ(plan_for("base", plan, sizeof(plan)), PKG_EEXIST);
}

/* ---- install NOME ---------------------------------------------------------- */

TEST(install_by_name)
{
    fresh_root();
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_install(&db, "app", &opts), PKG_OK);
    CHECK(strstr(notices_text, "plano: libfoo 2.0-1, base 1.0-1, app 1.0-1") != NULL);
    CHECK(strstr(notices_text, "baixando app-1.0-1.pkg") != NULL);
    CHECK(installed("libfoo") && installed("base") && installed("app"));
    CHECK(exists("VAR/CACHE/PKG/app-1.0-1.pkg") && exists("BIN/app.elf"));
    CHECK_EQ(pkg_check(&db, "app", NULL, NULL), 0);

    /* Com o pacote no cache e conferido, não baixa de novo... */
    CHECK_EQ(pkg_remove(&db, "app", &opts), PKG_OK);
    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_install(&db, "app", &opts), PKG_OK);
    CHECK(strstr(notices_text, "baixando") == NULL);

    /* ...mas um do cache que não confere é baixado outra vez. */
    CHECK_EQ(pkg_remove(&db, "app", &opts), PKG_OK);
    CHECK_EQ(pkg_fs_write_all(at("VAR/CACHE/PKG/app-1.0-1.pkg"), "lixo", 4), PKG_OK);
    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_install(&db, "app", &opts), PKG_OK);
    CHECK(strstr(notices_text, "baixando app-1.0-1.pkg") != NULL);
    CHECK_EQ(pkg_check(&db, "app", NULL, NULL), 0);

    /* Conflito declarado: recusado antes de baixar qualquer coisa. */
    CHECK_EQ(pkg_sync_install(&db, "conflita", &opts), PKG_ECONFLICT);
    CHECK(detail_has("'conflita' conflita com 'app', que esta instalado"));
    CHECK(!exists("VAR/CACHE/PKG/conflita-1.0-1.pkg"));
    CHECK_EQ(pkg_sync_install(&db, "app", &opts), PKG_EEXIST);
}

/* O plano inteiro é conferido antes de baixar o primeiro pacote: um
 * conflito no último não deixa as dependências dele instaladas à toa. */
TEST(conflicts_refused_before_anything)
{
    fresh_root();
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    CHECK_EQ(pkg_sync_install(&db, "conflita", &opts), PKG_OK);
    CHECK_EQ(pkg_sync_install(&db, "app", &opts), PKG_ECONFLICT);   /* plano: libfoo, base, app */
    CHECK(detail_has("'conflita', que esta instalado, conflita com 'app'"));
    CHECK(!installed("libfoo") && !installed("base"));
    CHECK(!exists("VAR/CACHE/PKG/libfoo-2.0-1.pkg"));
}

/* Um pacote do repositório que não bate com o índice não é instalado. */
TEST(corrupted_repository)
{
    fresh_root();
    write_repos("corrompido", NULL);
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);   /* o índice em si está certo */
    CHECK_EQ(pkg_sync_install(&db, "frase", &opts), PKG_ECHECKSUM);
    CHECK(detail_has("frase-dados-1.0-1.pkg em 'base' nao confere com o indice"));
    CHECK(!installed("frase-dados") && !installed("frase"));
    CHECK(!exists("VAR/CACHE/PKG/frase-dados-1.0-1.pkg"));
    CHECK(!exists("VAR/CACHE/PKG/.novo-frase-dados-1.0-1.pkg"));
}

/* Cada pacote é uma transação: o que já entrou fica, e a mensagem diz. */
TEST(stops_midway_and_says_so)
{
    fresh_root();
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    CHECK_EQ(pkg_fs_mkdirs(root, "BIN"), PKG_OK);
    CHECK_EQ(pkg_fs_write_all(at("BIN/frase.elf"), "meu", 3), PKG_OK);   /* sem dono */
    CHECK_EQ(pkg_sync_install(&db, "frase", &opts), PKG_ECONFLICT);
    CHECK(detail_has("ja feitos neste comando: frase-dados; parou em 'frase'"));
    CHECK(installed("frase-dados") && !installed("frase"));
}

/* ---- upgrade ------------------------------------------------------------- */

TEST(upgrade_from_repositories)
{
    fresh_root();
    repos_named("base", "repo", NULL, NULL);
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    CHECK_EQ(pkg_sync_install(&db, "app", &opts), PKG_OK);     /* libfoo 2.0, base, app 1.0 */
    CHECK_EQ(pkg_sync_install(&db, "frase", &opts), PKG_OK);   /* frase-dados 1.0, frase */

    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_upgrade(&db, NULL, 0, &opts), PKG_OK);
    CHECK(strstr(notices_text, "tudo atualizado") != NULL);

    /* O "novo" vem primeiro: as versões dele valem. */
    repos_named("novo", "novo", "base", "repo");
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_upgrade(&db, NULL, 0, &opts), PKG_OK);
    /* em ordem alfabética, com a dependência nova antes do app */
    CHECK(strstr(notices_text, "plano: novidade 1.0-1, app 1.0-1 -> 1.1-1, frase-dados 1.0-1 -> 1.1-1, "
                               "libfoo 2.0-1 -> 2.1-1") != NULL);
    CHECK(strstr(notices_text, "app 1.1-1 atualizado") != NULL);
    CHECK(version_is("app", "1.1-1") && version_is("libfoo", "2.1-1") && version_is("frase-dados", "1.1-1"));
    CHECK(version_is("novidade", "1.0-1") && version_is("frase", "1.0-1"));
    const char* names[] = { "app", "libfoo", "frase-dados", "novidade" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        CHECK_EQ(pkg_check(&db, names[i], NULL, NULL), 0);
    }

    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_upgrade(&db, NULL, 0, &opts), PKG_OK);
    CHECK(strstr(notices_text, "tudo atualizado") != NULL);
    char* frase[] = { "frase" };
    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_upgrade(&db, frase, 1, &opts), PKG_OK);   /* já na mais nova: aviso */
    CHECK(strstr(notices_text, "'frase' ja esta na versao mais nova (1.0-1)") != NULL);
    char* missing[] = { "orfao" };
    CHECK_EQ(pkg_sync_upgrade(&db, missing, 1, &opts), PKG_ENOENT);
    CHECK(detail_has("'orfao' nao esta instalado"));

    /* preso quer libfoo<2.1: só voltando de versão. Nunca é automático. */
    char plan[256];
    CHECK_EQ(plan_for("preso", plan, sizeof(plan)), PKG_EDEPEND);
    CHECK(detail_has("'preso' precisa de 'libfoo<2.1'; o instalado e libfoo 2.1-1"));
}

/* Instalar um pacote que só a versão nova de um instalado satisfaz. */
TEST(install_that_upgrades_a_dependency)
{
    fresh_root();
    repos_named("base", "repo", NULL, NULL);
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    CHECK_EQ(pkg_sync_install(&db, "libfoo", &opts), PKG_OK);   /* 2.0 */
    repos_named("novo", "novo", "base", "repo");
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);

    char plan[256];
    CHECK_EQ(plan_for("pede-novo", plan, sizeof(plan)), PKG_OK);
    CHECK_STR(plan, "^libfoo=2.1-1 pede-novo=1.0-1");
    notices_text[0] = '\0';
    CHECK_EQ(pkg_sync_install(&db, "pede-novo", &opts), PKG_OK);
    CHECK(strstr(notices_text, "plano: libfoo 2.0-1 -> 2.1-1, pede-novo 1.0-1") != NULL);
    CHECK(version_is("libfoo", "2.1-1") && version_is("pede-novo", "1.0-1"));
}

/* Uma atualização que deixaria um instalado sem o que ele precisa é
 * recusada inteira, antes de baixar qualquer coisa. */
TEST(upgrade_refused_when_it_breaks)
{
    fresh_root();
    repos_named("base", "repo", NULL, NULL);
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);
    CHECK_EQ(pkg_sync_install(&db, "preso", &opts), PKG_OK);   /* libfoo 2.0, preso */
    CHECK_EQ(pkg_sync_install(&db, "frase", &opts), PKG_OK);
    repos_named("novo", "novo", "base", "repo");
    CHECK_EQ(pkg_update(&db, &opts), PKG_OK);

    CHECK_EQ(pkg_sync_upgrade(&db, NULL, 0, &opts), PKG_EDEPEND);
    CHECK(detail_has("o plano quebraria 'preso', que precisa de 'libfoo<2.1'"));
    CHECK(version_is("libfoo", "2.0-1") && version_is("frase-dados", "1.0-1"));   /* nada mudou */
    CHECK(!exists("VAR/CACHE/PKG/libfoo-2.1-1.pkg"));
    CHECK_EQ(plan_for("pede-novo", (char[256]){ 0 }, 256), PKG_EDEPEND);       /* idem ao instalar */

    char* only[] = { "frase-dados" };   /* o que não quebra ninguém passa */
    CHECK_EQ(pkg_sync_upgrade(&db, only, 1, &opts), PKG_OK);
    CHECK(version_is("frase-dados", "1.1-1") && version_is("libfoo", "2.0-1"));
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
    snprintf(cmd, sizeof(cmd), "python3 pkg_repo_fixtures.py %s", dir);
    if (system(cmd) != 0)
    {
        fprintf(stderr, "pkg_repo_fixtures.py falhou\n");
        return 1;
    }

    RUN(repos_config);
    RUN(index_format);
    RUN(update_and_load);
    RUN(resolver);
    RUN(install_by_name);
    RUN(conflicts_refused_before_anything);
    RUN(corrupted_repository);
    RUN(stops_midway_and_says_so);
    RUN(upgrade_from_repositories);
    RUN(install_that_upgrades_a_dependency);
    RUN(upgrade_refused_when_it_breaks);

    if (pkg_fs_remove_tree(dir) != PKG_OK)
    {
        fprintf(stderr, "aviso: nao consegui limpar %s: %s\n", dir, pkg_error_detail());
    }
    return test_summary("repo");
}
