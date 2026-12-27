#ifndef PKG_INSTALLED_H
#define PKG_INSTALLED_H

/**
 * @file installed.h
 * @brief Os pacotes instalados (manifesto + lista de arquivos de cada um),
 *        carregados do banco uma vez por operação.
 *
 * Usado pela transação (conflitos de arquivo, dependentes) e pelo
 * resolvedor (o que já está satisfeito).
 */

#include "db.h"
#include "version.h"

struct pkg_installed_pkg
{
    struct pkg_manifest m;
    struct pkg_filelist files;
};

struct pkg_installed
{
    struct pkg_db* db;
    struct pkg_installed_pkg* items;
    int count;
    int capacity;
    int result;
};

int pkg_installed_load(struct pkg_db* db, struct pkg_installed* set);
void pkg_installed_free(struct pkg_installed* set);

/** Índice do instalado chamado @p name, ou -1. */
int pkg_installed_find(const struct pkg_installed* set, const char* name);

/**
 * @p m satisfaz @p dep pelo nome e versão, ou por um `provide`?
 * "provide = sh" satisfaz só "depend = sh"; com versão ("provide = sh=1.0")
 * satisfaz também "depend = sh>=1.0". É a regra do pacman.
 */
bool pkg_satisfies(const struct pkg_manifest* m, const struct pkg_dep* dep);

/** Índice de um instalado (que não seja @p skip) que satisfaz @p dep, ou -1. */
int pkg_installed_provider(const struct pkg_installed* set, const struct pkg_dep* dep, int skip);

/** Algum instalado lista @p path (como arquivo ou diretório)? */
bool pkg_installed_lists(const struct pkg_installed* set, const char* path);

#endif
