/* Testes do path parser (src/fs/pparser.c) — bugs F02/F03. */

#include "tests/unit/test.h"
#include "tests/unit/stubs.h"
#include "fs/pparser.h"
#include "peachos/types.h"
#include "status.h"

static char out[PEACHOS_MAX_PATH];

#define NORM(cwd, path, expected)                                           \
    do                                                                      \
    {                                                                       \
        CHECK_EQ(path_normalize(cwd, path, out, sizeof(out)), 0);           \
        CHECK_STR(out, expected);                                           \
    } while (0)

TEST(absolute_paths)
{
    NORM(NULL, "0:/", "0:/");
    NORM(NULL, "0:/BIN", "0:/BIN");
    NORM(NULL, "0:/BIN/", "0:/BIN");
    NORM(NULL, "0://BIN//x.elf", "0:/BIN/x.elf");
    NORM(NULL, "1:/a/./b", "1:/a/b");
}

TEST(dot_dot)
{
    NORM(NULL, "0:/a/b/../c", "0:/a/c");
    NORM(NULL, "0:/a/..", "0:/");
    NORM(NULL, "0:/../../x", "0:/x");         /* nunca sobe além da raiz */
    NORM(NULL, "0:/a/b/../../..", "0:/");
}

TEST(relative_paths)
{
    NORM("0:/", "BIN", "0:/BIN");
    NORM("0:/DOCS", "hello.txt", "0:/DOCS/hello.txt");
    NORM("0:/DOCS", "../BIN/./x.elf", "0:/BIN/x.elf");
    NORM("0:/DOCS", "..", "0:/");
    NORM("0:/DOCS", ".", "0:/DOCS");
    NORM("0:/DOCS", "", "0:/DOCS");
    NORM("0:/DOCS", "/BIN", "0:/BIN");        /* "/" = raiz do drive atual */
    NORM("0:/A/B", "0:/C", "0:/C");
}

TEST(errors)
{
    CHECK_EQ(path_normalize(NULL, "BIN", out, sizeof(out)), -EBADPATH);   /* relativo sem cwd */
    CHECK_EQ(path_normalize("lixo", "BIN", out, sizeof(out)), -EBADPATH);
    char tiny[8];
    CHECK_EQ(path_normalize(NULL, "0:/muito/longo", tiny, sizeof(tiny)), -ENAMETOOLONG);
}

TEST(parse_parts)
{
    struct path_root* root = pathparser_parse("../BIN/shell.elf", "0:/DOCS");
    CHECK(root != NULL);
    if (root)
    {
        CHECK_EQ(root->drive_no, 0);
        CHECK(root->first != NULL);
        CHECK_STR(root->first->part, "BIN");
        CHECK_STR(root->first->next->part, "shell.elf");
        CHECK(root->first->next->next == NULL);
        pathparser_free(root);
    }

    /* A raiz é first == NULL; o original escrevia um nó no endereço 0. */
    root = pathparser_parse("0:/", NULL);
    CHECK(root != NULL && root->first == NULL);
    pathparser_free(root);

    CHECK(pathparser_parse("sem-drive", NULL) == NULL);
}

/* F03: cada parse alocava 2 blocos por componente e nada era liberado. */
TEST(parse_uses_one_allocation)
{
    test_heap_reset();
    struct path_root* root = pathparser_parse("0:/a/b/c/d/e/f.txt", NULL);
    CHECK_EQ(test_heap_used_blocks(), 1);
    pathparser_free(root);
    CHECK_EQ(test_heap_used_blocks(), 0);
}

TEST(basename_of_path)
{
    CHECK_STR(path_basename("0:/BIN/shell.elf"), "shell.elf");
    CHECK_STR(path_basename("0:/"), "");
}

int main(void)
{
    RUN(absolute_paths);
    RUN(dot_dot);
    RUN(relative_paths);
    RUN(errors);
    RUN(parse_parts);
    RUN(parse_uses_one_allocation);
    RUN(basename_of_path);
    return test_summary("pparser");
}
