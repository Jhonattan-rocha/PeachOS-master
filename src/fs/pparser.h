#ifndef PEACHOS_PATHPARSER_H
#define PEACHOS_PATHPARSER_H

/**
 * @file pparser.h
 * @brief Normalização e decomposição de caminhos.
 *
 * Formato absoluto do PeachOS: "<drive>:/a/b/c", ex.: "0:/DOCS/hello.txt".
 *
 *   path_normalize("0:/DOCS", "../BIN/./x.elf") → "0:/BIN/x.elf"
 *   path_normalize("0:/DOCS", "/BIN")           → "0:/BIN"
 *   pathparser_parse("0:/BIN/x.elf")            → drive 0, partes "BIN" → "x.elf"
 *
 * A raiz é representada por `first == NULL`.
 */

#include <stddef.h>

struct path_part
{
    const char* part;
    struct path_part* next;
};

struct path_root
{
    int drive_no;
    struct path_part* first;   /**< NULL = diretório raiz */
};

/**
 * Transforma @p path em caminho absoluto canônico, relativo a @p cwd quando
 * não for absoluto. Remove "." e barras repetidas e resolve ".." (que
 * nunca sobe além da raiz).
 *
 * @param cwd   diretório atual absoluto, ou NULL (então @p path deve ser absoluto)
 * @return 0, -EBADPATH ou -ENAMETOOLONG
 */
int path_normalize(const char* cwd, const char* path, char* out, size_t out_size);

/**
 * Normaliza e decompõe @p path. Tudo (raiz, partes e textos) fica numa
 * única alocação, liberada por pathparser_free.
 * @return a estrutura, ou NULL se o caminho for inválido
 */
struct path_root* pathparser_parse(const char* path, const char* current_directory_path);

void pathparser_free(struct path_root* root);

/** Último componente de um caminho absoluto normalizado ("" para a raiz). */
const char* path_basename(const char* normalized_path);

#endif
