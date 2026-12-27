#ifndef PKG_MANIFEST_H
#define PKG_MANIFEST_H

/**
 * @file manifest.h
 * @brief O manifesto .PKGINFO (decisão D2).
 *
 *   format = 1
 *   name = hello
 *   version = 1.2.0-1
 *   arch = i686
 *   abi = 1
 *   description = Mostra os argumentos recebidos
 *   depend = libexemplo>=2.0
 *
 * Regras de evolução:
 *   - `format` maior que PKG_FORMAT_VERSION → PKG_EUNSUPPORTED;
 *   - chave desconhecida → ignorada (campos novos não quebram versões antigas);
 *   - chave de valor único repetida → erro;
 *   - `depend`, `conflict`, `provide` e `backup` podem repetir (listas).
 *
 * `essential = yes` (acrescentado depois do formato 1 sem mudar o format,
 * exatamente por causa da regra acima): o pkg recusa remover sem --force.
 */

#include "pkg.h"

struct pkg_list
{
    char** items;
    int count;
    int capacity;
};

int pkg_list_add(struct pkg_list* list, const char* item);
void pkg_list_free(struct pkg_list* list);

struct pkg_manifest
{
    int format;
    char name[PKG_NAME_MAX + 1];
    char version[PKG_VERSION_MAX + 1];
    char arch[16];
    int abi;
    char description[256];
    char license[64];
    char url[128];
    bool essential;          /* `essential = yes`: o sistema não funciona sem ele */
    struct pkg_list depends;
    struct pkg_list conflicts;
    struct pkg_list provides;
    struct pkg_list backups;
};

/** Lê e valida um manifesto. Em erro, pkg_error_detail() diz a linha. */
int pkg_manifest_parse(const char* text, size_t len, struct pkg_manifest* out);

/** Lê o manifesto de um arquivo. */
int pkg_manifest_load(const char* path, struct pkg_manifest* out);

/** Escreve no formato canônico (ordem fixa de chaves). */
int pkg_manifest_write(const struct pkg_manifest* m, FILE* out);

void pkg_manifest_free(struct pkg_manifest* m);

#endif
