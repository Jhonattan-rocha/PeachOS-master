#ifndef PKG_OS_H
#define PKG_OS_H

/**
 * @file os.h
 * @brief Operações de diretório que a libpkg precisa e o C padrão não tem.
 *
 * Duas implementações com o MESMO comportamento:
 *   programs/pkg/os_peachos.c   (syscalls do PeachOS)
 *   programs/pkg/host/os_posix.c (Linux, para testes e para montar a imagem)
 * Arquivos em si são lidos e escritos com FILE* (C padrão nos dois lados).
 */

#include "platform.h"

struct pkg_os_stat
{
    bool is_dir;
    uint32_t size;
};

/** Cria um diretório. PKG_EEXIST se já existe. */
int pkg_os_mkdir(const char* path);

/** Apaga um arquivo ou um diretório VAZIO. */
int pkg_os_remove(const char* path);

/** Renomeia/move. O destino NÃO pode existir (PKG_EEXIST), nos dois lados. */
int pkg_os_rename(const char* from, const char* to);

/** PKG_OK e preenche @p out, ou PKG_ENOENT. */
int pkg_os_stat(const char* path, struct pkg_os_stat* out);

typedef int (*pkg_os_dir_fn)(const char* name, bool is_dir, void* ctx);

/** Chama @p fn para cada entrada (sem "." e ".."). Para se fn devolver != 0. */
int pkg_os_listdir(const char* path, pkg_os_dir_fn fn, void* ctx);

#endif
