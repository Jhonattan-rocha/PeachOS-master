#ifndef PKG_FS_H
#define PKG_FS_H

/**
 * @file fs.h
 * @brief Operações compostas sobre arquivos, montadas em cima de os.h.
 *
 * os.h tem só o mínimo que cada sistema precisa implementar (mkdir, remove,
 * rename, stat, listdir). O que dá para escrever com isso, como "mkdir -p" e
 * "rm -r", mora aqui e é igual nos dois lados.
 */

#include "pkg.h"

/**
 * Lê um arquivo inteiro para a memória, com um '\0' no fim. Arquivos com
 * @p limit bytes ou mais são recusados (PKG_EFORMAT). O chamador libera.
 */
int pkg_fs_read_all(const char* path, size_t limit, char** text, size_t* len);

/** Cria (ou trunca) @p path com exatamente @p len bytes de @p data. */
int pkg_fs_write_all(const char* path, const char* data, size_t len);

/**
 * Cria @p relative e os diretórios acima dele dentro de @p root (mkdir -p).
 * Um componente que existe mas é arquivo → PKG_ECONFLICT.
 */
int pkg_fs_mkdirs(const char* root, const char* relative);

/** Cria só os diretórios ACIMA de @p relative ("BIN/x/y.elf" → BIN, BIN/x). */
int pkg_fs_mkparents(const char* root, const char* relative);

/** Apaga @p path e tudo dentro dele (rm -r). Não existir não é erro. */
int pkg_fs_remove_tree(const char* path);

#endif
