#ifndef PKG_PACKAGE_H
#define PKG_PACKAGE_H

/**
 * @file package.h
 * @brief Um arquivo de pacote (.pkg) e a lista de arquivos (.FILES).
 *
 * Estrutura (decisão D1):
 *   .PKGINFO   manifesto (sempre o 1º membro)
 *   .FILES     lista "tipo sha256 tamanho caminho" (sempre o 2º)
 *   ...        conteúdo, com caminhos relativos à raiz
 *
 * Todo arquivo do conteúdo passa pelo SHA-256 enquanto é lido e precisa
 * bater com o .FILES; cada item listado precisa aparecer exatamente uma vez.
 */

#include "archive.h"
#include "manifest.h"
#include "sha256.h"

struct pkg_file_entry
{
    char path[PKG_PATH_MAX];       /* sem a barra final, mesmo para diretórios */
    bool is_dir;
    uint32_t size;
    char sha256[PKG_SHA256_HEX];   /* "" para diretórios */
};

struct pkg_filelist
{
    struct pkg_file_entry* items;
    int count;
    int capacity;
};

int pkg_filelist_add(struct pkg_filelist* list, const struct pkg_file_entry* entry);
int pkg_filelist_parse(const char* text, size_t len, struct pkg_filelist* out);
int pkg_filelist_load(const char* path, struct pkg_filelist* out);
int pkg_filelist_write(const struct pkg_filelist* list, FILE* out);
/** Procura sem diferenciar maiúsculas (o FAT16 não diferencia). */
int pkg_filelist_find(const struct pkg_filelist* list, const char* path);
void pkg_filelist_free(struct pkg_filelist* list);

struct pkg_package
{
    FILE* f;
    struct pkg_tar tar;
    struct pkg_manifest manifest;
    struct pkg_filelist files;
    char* manifest_text;           /* .PKGINFO como veio, para o banco */
    size_t manifest_len;
    char* files_text;              /* .FILES como veio, para o banco   */
    size_t files_len;

    /* membro atual do conteúdo */
    struct pkg_sha256 hash;
    int current;                   /* índice em files, ou -1 */
    bool* seen;
};

/** Abre, lê e valida .PKGINFO e .FILES. */
int pkg_package_open(const char* path, struct pkg_package* pkg);

/**
 * Próximo membro do conteúdo: 1 (em @p entry, com o índice dele no .FILES em
 * @p listed), 0 no fim (já conferido que nada listado faltou) ou erro.
 * Se os dados do anterior não foram lidos, são lidos e conferidos aqui.
 */
int pkg_package_next(struct pkg_package* pkg, struct pkg_tar_entry* entry, int* listed);

/** Lê dados do membro atual; ao chegar no fim dele, confere o SHA-256. */
int pkg_package_read(struct pkg_package* pkg, void* buf, size_t size);

/** Confere o pacote inteiro sem instalar nada. */
int pkg_package_verify(const char* path);

void pkg_package_close(struct pkg_package* pkg);

#endif
