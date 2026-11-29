/* Banco de pacotes instalados (decisão D6), num diretório temporário. */

#include "tests/unit/test.h"
#include "db.h"
#include "os.h"
#include <stdlib.h>

static char root[] = "/tmp/peachos-db-XXXXXX";

static void manifest_for(const char* name, char* out, size_t size)
{
    snprintf(out, size, "format = 1\nname = %s\nversion = 1.0-1\narch = i686\nabi = 1\n", name);
}

static void add_file(struct pkg_filelist* list, const char* path, bool dir)
{
    struct pkg_file_entry e;
    memset(&e, 0, sizeof(e));
    snprintf(e.path, sizeof(e.path), "%s", path);
    e.is_dir = dir;
    if (!dir)
    {
        memset(e.sha256, 'a', 64);
        e.size = 42;
    }
    pkg_filelist_add(list, &e);
}

static int add_package(struct pkg_db* db, const char* name, const char* file)
{
    char text[256];
    manifest_for(name, text, sizeof(text));
    struct pkg_filelist files = { 0 };
    add_file(&files, "BIN", true);
    add_file(&files, file, false);
    int res = pkg_db_add(db, text, strlen(text), &files);
    pkg_filelist_free(&files);
    return res;
}

static int count_visit(const char* name, void* ctx)
{
    (*(int*)ctx)++;
    return 0;
}

static int count_installed(struct pkg_db* db)
{
    int n = 0;
    pkg_db_list(db, count_visit, &n);
    return n;
}

TEST(create_and_reopen)
{
    struct pkg_db db;
    CHECK_EQ(pkg_db_open(&db, root, false), PKG_ENOENT);
    CHECK_EQ(pkg_db_open(&db, root, true), PKG_OK);
    CHECK_EQ(db.format, 1);
    CHECK_EQ(pkg_db_open(&db, root, false), PKG_OK);   /* agora existe */
    CHECK_EQ(count_installed(&db), 0);
}

TEST(add_get_list_owner)
{
    struct pkg_db db;
    CHECK_EQ(pkg_db_open(&db, root, false), PKG_OK);
    CHECK_EQ(add_package(&db, "hello", "BIN/hello.elf"), PKG_OK);
    CHECK_EQ(add_package(&db, "jogo-da-velha", "BIN/velha.elf"), PKG_OK);
    CHECK_EQ(add_package(&db, "hello", "BIN/outro.elf"), PKG_EEXIST);
    CHECK_EQ(count_installed(&db), 2);

    struct pkg_manifest m;
    CHECK_EQ(pkg_db_get(&db, "jogo-da-velha", &m), PKG_OK);
    CHECK_STR(m.version, "1.0-1");
    pkg_manifest_free(&m);
    CHECK_EQ(pkg_db_get(&db, "nao-instalado", &m), PKG_ENOENT);
    CHECK_EQ(pkg_db_get(&db, "../fuga", &m), PKG_EINVAL);

    struct pkg_filelist files;
    CHECK_EQ(pkg_db_files(&db, "hello", &files), PKG_OK);
    CHECK_EQ(files.count, 2);
    CHECK(files.items[0].is_dir);
    CHECK_STR(files.items[1].path, "BIN/hello.elf");
    CHECK_EQ(files.items[1].size, 42);
    pkg_filelist_free(&files);

    char owner[PKG_NAME_MAX + 1];
    CHECK_EQ(pkg_db_owner(&db, "BIN/velha.elf", owner), PKG_OK);
    CHECK_STR(owner, "jogo-da-velha");
    CHECK_EQ(pkg_db_owner(&db, "bin/HELLO.ELF", owner), PKG_OK);   /* FAT: sem caixa */
    CHECK_STR(owner, "hello");
    CHECK_EQ(pkg_db_owner(&db, "BIN/ninguem.elf", owner), PKG_ENOENT);
    CHECK_EQ(pkg_db_owner(&db, "BIN", owner), PKG_ENOENT);         /* diretório é de todos */
}

TEST(remove_package)
{
    struct pkg_db db;
    CHECK_EQ(pkg_db_open(&db, root, false), PKG_OK);
    CHECK_EQ(pkg_db_remove(&db, "hello"), PKG_OK);
    CHECK_EQ(pkg_db_remove(&db, "hello"), PKG_ENOENT);
    CHECK_EQ(count_installed(&db), 1);
    struct pkg_manifest m;
    CHECK_EQ(pkg_db_get(&db, "hello", &m), PKG_ENOENT);
    char owner[PKG_NAME_MAX + 1];
    CHECK_EQ(pkg_db_owner(&db, "BIN/hello.elf", owner), PKG_ENOENT);
}

/* Simula quedas de energia no meio de uma adição e de uma remoção. */
TEST(recovers_interrupted_operations)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/VAR/LIB/PKG/LOCAL/.novo-pela-metade", root);
    CHECK_EQ(pkg_os_mkdir(path), PKG_OK);
    snprintf(path, sizeof(path), "%s/VAR/LIB/PKG/LOCAL/.novo-pela-metade/PKGINFO", root);
    FILE* f = fopen(path, "w");
    fputs("lixo", f);
    fclose(f);

    snprintf(path, sizeof(path), "%s/VAR/LIB/PKG/LOCAL/.removido-antigo", root);
    CHECK_EQ(pkg_os_mkdir(path), PKG_OK);
    snprintf(path, sizeof(path), "%s/VAR/LIB/PKG/LOCAL/.removido-antigo/FILES", root);
    f = fopen(path, "w");
    fclose(f);

    struct pkg_db db;
    CHECK_EQ(pkg_db_open(&db, root, false), PKG_OK);
    struct pkg_os_stat st;
    snprintf(path, sizeof(path), "%s/VAR/LIB/PKG/LOCAL/.novo-pela-metade", root);
    CHECK_EQ(pkg_os_stat(path, &st), PKG_ENOENT);
    snprintf(path, sizeof(path), "%s/VAR/LIB/PKG/LOCAL/.removido-antigo", root);
    CHECK_EQ(pkg_os_stat(path, &st), PKG_ENOENT);
    CHECK_EQ(count_installed(&db), 1);   /* jogo-da-velha intacto */
}

TEST(refuses_future_format)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/VAR/LIB/PKG/FORMAT", root);
    FILE* f = fopen(path, "w");
    fputs("2\n", f);
    fclose(f);
    struct pkg_db db;
    CHECK_EQ(pkg_db_open(&db, root, false), PKG_EUNSUPPORTED);
    CHECK(strstr(pkg_error_detail(), "formato 2") != NULL);
}

int main(void)
{
    if (!mkdtemp(root))
    {
        perror("mkdtemp");
        return 1;
    }
    RUN(create_and_reopen);
    RUN(add_get_list_owner);
    RUN(remove_package);
    RUN(recovers_interrupted_operations);
    RUN(refuses_future_format);

    char cmd[600];
    snprintf(cmd, sizeof(cmd), "find %s -type f -delete && find %s -depth -type d -empty -delete", root, root);
    if (system(cmd) != 0)
    {
        fprintf(stderr, "aviso: nao consegui limpar %s\n", root);
    }
    return test_summary("db");
}
