/*
 * Leitor de tar e de pacotes da libpkg, contra o que o mkpkg.py (Python)
 * gera e contra pacotes maliciosos/quebrados (tests/unit/pkg_fixtures.py).
 */

#include "tests/unit/test.h"
#include "package.h"
#include <stdlib.h>

static char dir[] = "/tmp/peachos-pkg-XXXXXX";

static const char* fixture(const char* name)
{
    static char path[256];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    return path;
}

TEST(reads_what_mkpkg_writes)
{
    struct pkg_package pkg;
    CHECK_EQ(pkg_package_open(fixture("good.pkg"), &pkg), PKG_OK);
    CHECK_STR(pkg.manifest.name, "hello");
    CHECK_STR(pkg.manifest.version, "1.0.0-1");
    CHECK_STR(pkg.manifest.description, "teste");
    CHECK_EQ(pkg.manifest.depends.count, 1);
    CHECK_EQ(pkg.files.count, 7);   /* BIN, ETC, SHARE, SHARE/hello + 3 arquivos */
    CHECK(pkg_filelist_find(&pkg.files, "share/hello/leia me.txt") >= 0);   /* sem caixa */

    struct pkg_tar_entry e;
    int listed, res, files = 0, dirs = 0;
    unsigned char buf[8192];
    while ((res = pkg_package_next(&pkg, &e, &listed)) > 0)
    {
        if (e.is_dir)
        {
            dirs++;
            continue;
        }
        files++;
        int n = 0, total = 0;
        while ((n = pkg_package_read(&pkg, buf + total, sizeof(buf) - (size_t)total)) > 0)
        {
            total += n;
        }
        CHECK_EQ(n, 0);
        if (strcmp(e.path, "BIN/hello.elf") == 0)
        {
            CHECK_EQ(total, 5120);
            CHECK(buf[0] == 0 && buf[255] == 255 && buf[5119] == 255);
        }
        if (strcmp(e.path, "SHARE/hello/Leia me.txt") == 0)
        {
            CHECK_EQ(total, 28);
            CHECK(memcmp(buf, "Leia-me: instalado pelo pkg\n", 28) == 0);
        }
    }
    CHECK_EQ(res, 0);
    CHECK_EQ(files, 3);
    CHECK_EQ(dirs, 4);
    pkg_package_close(&pkg);
}

TEST(verify_without_reading_data)
{
    CHECK_EQ(pkg_package_verify(fixture("good.pkg")), PKG_OK);
    CHECK_EQ(pkg_package_verify(fixture("gnu.pkg")), PKG_OK);       /* magic GNU "ustar  " */
}

TEST(rejects_bad_packages)
{
    static const struct { const char* file; int error; const char* hint; } cases[] = {
        { "bad_traversal.pkg", PKG_EPATH, "perigoso" },
        { "bad_absolute.pkg", PKG_EPATH, "perigoso" },
        { "bad_symlink.pkg", PKG_EFORMAT, "nao suportado" },
        { "bad_files_path.pkg", PKG_EPATH, "perigoso" },
        { "bad_pax.pkg", PKG_EFORMAT, "PAX" },
        { "bad_order.pkg", PKG_EFORMAT, "primeiro" },
        { "bad_nofiles.pkg", PKG_EFORMAT, ".FILES" },
        { "bad_unlisted.pkg", PKG_EFORMAT, "nao no .FILES" },
        { "bad_missing.pkg", PKG_EFORMAT, "falta no pacote" },
        { "bad_checksum.pkg", PKG_ECHECKSUM, "sha256" },
        { "bad_future.pkg", PKG_EUNSUPPORTED, "formato 2" },
        { "bad_manifest.pkg", PKG_EFORMAT, "nome" },
        { "bad_header.pkg", PKG_EFORMAT, "checksum do cabecalho" },
        { "bad_truncated.pkg", PKG_EFORMAT, "truncado" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        int res = pkg_package_verify(fixture(cases[i].file));
        if (res != cases[i].error || !strstr(pkg_error_detail(), cases[i].hint))
        {
            FAIL_AT("%s: %d (%s), esperado %d com '%s'", cases[i].file, res,
                    pkg_error_detail(), cases[i].error, cases[i].hint);
        }
        test_checks++;
    }
    CHECK_EQ(pkg_package_verify(fixture("nao-existe.pkg")), PKG_ENOENT);
}

int main(void)
{
    if (!mkdtemp(dir))
    {
        perror("mkdtemp");
        return 1;
    }
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "python3 pkg_fixtures.py %s", dir);
    if (system(cmd) != 0)
    {
        fprintf(stderr, "pkg_fixtures.py falhou\n");
        return 1;
    }

    RUN(reads_what_mkpkg_writes);
    RUN(verify_without_reading_data);
    RUN(rejects_bad_packages);

    snprintf(cmd, sizeof(cmd), "find %s -type f -delete && find %s -depth -type d -empty -delete", dir, dir);
    if (system(cmd) != 0)
    {
        fprintf(stderr, "aviso: nao consegui limpar %s\n", dir);
    }
    return test_summary("archive");
}
