#ifndef PKG_VERSION_H
#define PKG_VERSION_H

/**
 * @file version.h
 * @brief Nomes, versões e dependências de pacotes (decisões D3 e D4).
 *
 * Versão: [época:]versão-revisão, ex.: "1.2.0-1", "2:0.9-3".
 * Comparação: algoritmo vercmp do pacman. A especificação executável é a
 * tabela de tests/unit/test_pkg_version.c.
 */

#include "pkg.h"

enum pkg_dep_op
{
    PKG_DEP_ANY,   /* "nome"          */
    PKG_DEP_EQ,    /* "nome=1.0"      */
    PKG_DEP_LT,    /* "nome<1.0"      */
    PKG_DEP_LE,    /* "nome<=1.0"     */
    PKG_DEP_GT,    /* "nome>1.0"      */
    PKG_DEP_GE,    /* "nome>=1.0"     */
};

struct pkg_dep
{
    char name[PKG_NAME_MAX + 1];
    enum pkg_dep_op op;
    char version[PKG_VERSION_MAX + 1];
};

/** <0 se a < b, 0 se iguais, >0 se a > b (devolve -1, 0 ou 1). */
int pkg_vercmp(const char* a, const char* b);

/** [a-z0-9][a-z0-9+._-]*, até 64 caracteres. */
bool pkg_name_valid(const char* name);

/** Versão completa de pacote: [época:]versão-revisão. */
bool pkg_version_valid(const char* version);

/** Lê "nome", "nome>=1.0", "nome=1.0-2"... A versão pode omitir a revisão. */
int pkg_dep_parse(const char* text, struct pkg_dep* out);

/** A versão instalada @p version satisfaz a dependência? */
bool pkg_dep_satisfied(const struct pkg_dep* dep, const char* version);

#endif
