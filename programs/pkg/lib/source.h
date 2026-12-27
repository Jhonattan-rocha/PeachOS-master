#ifndef PKG_SOURCE_H
#define PKG_SOURCE_H

/**
 * @file source.h
 * @brief De onde vêm os arquivos de um repositório (a "origem").
 *
 * O resto do pkg não sabe se o arquivo veio de outro disco ou da rede: pede
 * "o arquivo NOME da origem X" e recebe uma cópia local. É o equivalente da
 * VFS do kernel para o pkg (seção 5 do desenho).
 *
 *   "1:/REPO", "/tmp/repo"   diretório local (outro disco, ou o Linux nos testes)
 *   "tftp://...", "http://"  reservados: chegam com a rede (etapa 4)
 */

#include "sha256.h"

/**
 * Copia @p name da origem @p origin para @p dest (que não pode existir).
 * Calcula o SHA-256 e o tamanho enquanto copia (podem ser NULL). Se falhar,
 * não deixa @p dest para trás.
 */
int pkg_source_fetch(const char* origin, const char* name, const char* dest,
                     char sha256[PKG_SHA256_HEX], uint32_t* size);

#endif
