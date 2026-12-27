/* Manifesto .PKGINFO (decisão D2) e caminhos seguros. */

#include "tests/unit/test.h"
#include "manifest.h"
#include <stdlib.h>

#define PARSE(text, m) pkg_manifest_parse((text), strlen(text), (m))

static const char* const minimal =
    "format = 1\n"
    "name = hello\n"
    "version = 1.2.0-1\n"
    "arch = i686\n"
    "abi = 1\n";

TEST(complete_manifest)
{
    const char* text =
        "# comentario\n"
        "\n"
        "format = 1\r\n"                       /* CRLF tolerado */
        "  name   =   hello  \n"               /* espaços em volta */
        "version = 1.2.0-1\n"
        "arch = i686\n"
        "abi = 1\n"
        "description = Mostra os argumentos = recebidos\n"   /* '=' no valor */
        "license = GPL-2.0\n"
        "depend = libfoo>=2.0\n"
        "depend = libbar\n"
        "conflict = hello-antigo\n"
        "provide = saudacao=1.0\n"
        "backup = ETC/hello.conf\n";
    struct pkg_manifest m;
    CHECK_EQ(PARSE(text, &m), PKG_OK);
    CHECK_EQ(m.format, 1);
    CHECK_STR(m.name, "hello");
    CHECK_STR(m.version, "1.2.0-1");
    CHECK_STR(m.arch, "i686");
    CHECK_EQ(m.abi, 1);
    CHECK_STR(m.description, "Mostra os argumentos = recebidos");
    CHECK_EQ(m.depends.count, 2);
    CHECK_STR(m.depends.items[0], "libfoo>=2.0");
    CHECK_STR(m.depends.items[1], "libbar");
    CHECK_EQ(m.conflicts.count, 1);
    CHECK_EQ(m.provides.count, 1);
    CHECK_STR(m.backups.items[0], "ETC/hello.conf");
    pkg_manifest_free(&m);
}

/* Evolução: chave nova é ignorada; formato novo é recusado com clareza. */
TEST(forward_compatibility)
{
    struct pkg_manifest m;
    char text[512];
    snprintf(text, sizeof(text), "%s%s", minimal, "campo_do_futuro = qualquer coisa\n");
    CHECK_EQ(PARSE(text, &m), PKG_OK);
    pkg_manifest_free(&m);

    CHECK_EQ(PARSE("format = 2\nname = x\nversion = 1-1\narch = i686\nabi = 1\n", &m), PKG_EUNSUPPORTED);
    CHECK(strstr(pkg_error_detail(), "formato 2") != NULL);
}

TEST(errors_have_line_numbers)
{
    struct pkg_manifest m;
    char text[512];

    snprintf(text, sizeof(text), "%sname = outro\n", minimal);
    CHECK_EQ(PARSE(text, &m), PKG_EFORMAT);
    CHECK(strstr(pkg_error_detail(), "linha 6") && strstr(pkg_error_detail(), "repetida"));

    snprintf(text, sizeof(text), "%sdepend = Lib>=1\n", minimal);
    CHECK_EQ(PARSE(text, &m), PKG_EFORMAT);
    CHECK(strstr(pkg_error_detail(), "linha 6") != NULL);

    CHECK_EQ(PARSE("format = 1\nisto nao tem igual\n", &m), PKG_EFORMAT);
    CHECK(strstr(pkg_error_detail(), "linha 2") != NULL);

    snprintf(text, sizeof(text), "%sbackup = ../../BIN/shell.elf\n", minimal);
    CHECK_EQ(PARSE(text, &m), PKG_EFORMAT);
}

TEST(essential_flag)
{
    struct pkg_manifest m;
    char text[512];
    CHECK_EQ(PARSE(minimal, &m), PKG_OK);
    CHECK(!m.essential);
    pkg_manifest_free(&m);
    snprintf(text, sizeof(text), "%sessential = yes\n", minimal);
    CHECK_EQ(PARSE(text, &m), PKG_OK);
    CHECK(m.essential);
    pkg_manifest_free(&m);
    snprintf(text, sizeof(text), "%sessential = talvez\n", minimal);
    CHECK_EQ(PARSE(text, &m), PKG_EFORMAT);
}

TEST(required_fields)
{
    struct pkg_manifest m;
    CHECK_EQ(PARSE("name = x\nversion = 1-1\narch = i686\nabi = 1\n", &m), PKG_EFORMAT);   /* format */
    CHECK_EQ(PARSE("format = 1\nversion = 1-1\narch = i686\nabi = 1\n", &m), PKG_EFORMAT);  /* name */
    CHECK_EQ(PARSE("format = 1\nname = x\nversion = 1.0\narch = i686\nabi = 1\n", &m), PKG_EFORMAT); /* revisão */
    CHECK_EQ(PARSE("format = 1\nname = x\nversion = 1-1\nabi = 1\n", &m), PKG_EFORMAT);    /* arch */
    CHECK_EQ(PARSE("format = 1\nname = x\nversion = 1-1\narch = i686\n", &m), PKG_EFORMAT); /* abi */
    CHECK_EQ(PARSE("format = um\nname = x\nversion = 1-1\narch = i686\nabi = 1\n", &m), PKG_EFORMAT);
}

/* Escrever e ler de volta dá o mesmo manifesto. */
TEST(roundtrip)
{
    struct pkg_manifest a, b;
    char text[512];
    snprintf(text, sizeof(text), "%sdescription = teste\ndepend = z>=1\ndepend = y\nbackup = ETC/a\n", minimal);
    CHECK_EQ(PARSE(text, &a), PKG_OK);

    char* buf = NULL;
    size_t len = 0;
    FILE* f = open_memstream(&buf, &len);
    CHECK_EQ(pkg_manifest_write(&a, f), PKG_OK);
    fclose(f);

    CHECK_EQ(pkg_manifest_parse(buf, len, &b), PKG_OK);
    CHECK_STR(b.name, a.name);
    CHECK_STR(b.version, a.version);
    CHECK_STR(b.description, "teste");
    CHECK_EQ(b.depends.count, 2);
    CHECK_STR(b.depends.items[1], "y");
    CHECK_STR(b.backups.items[0], "ETC/a");
    free(buf);
    pkg_manifest_free(&a);
    pkg_manifest_free(&b);
}

TEST(safe_paths)
{
    CHECK(pkg_path_safe("BIN/hello.elf"));
    CHECK(pkg_path_safe("SHARE/hello/Leia-me agora.txt"));
    CHECK(pkg_path_safe("SHARE/hello/"));                 /* diretório */
    CHECK(!pkg_path_safe(""));
    CHECK(!pkg_path_safe("/BIN/hello.elf"));              /* absoluto */
    CHECK(!pkg_path_safe("../BIN/shell.elf"));            /* sobe */
    CHECK(!pkg_path_safe("BIN/../../x"));
    CHECK(!pkg_path_safe("BIN/./x"));
    CHECK(!pkg_path_safe("BIN//x"));
    CHECK(!pkg_path_safe("0:/BIN/x"));                    /* drive */
    CHECK(!pkg_path_safe("BIN\\x"));
    CHECK(!pkg_path_safe("BIN/a\tb"));                    /* controle */
}

int main(void)
{
    RUN(complete_manifest);
    RUN(forward_compatibility);
    RUN(errors_have_line_numbers);
    RUN(essential_flag);
    RUN(required_fields);
    RUN(roundtrip);
    RUN(safe_paths);
    return test_summary("manifest");
}
