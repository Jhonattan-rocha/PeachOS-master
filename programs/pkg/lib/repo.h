#ifndef PKG_REPO_H
#define PKG_REPO_H

/**
 * @file repo.h
 * @brief Repositórios: a configuração (REPOS) e o índice (INDEX) (decisão D11).
 *
 * <raiz>/ETC/PKG/REPOS — de onde vêm os pacotes, em ordem de preferência:
 *
 *   [base]
 *   origin = 1:/REPO
 *
 * <origem>/INDEX — o que um repositório tem. Blocos separados por linha em
 * branco; o primeiro é o cabeçalho, cada um dos outros é o .PKGINFO de um
 * pacote, exatamente como está dentro dele, mais três chaves:
 *
 *   index = 1                       ← cabeçalho
 *   repo = base
 *
 *   format = 1                      ← o .PKGINFO de frase-1.0.0-1.pkg
 *   name = frase
 *   version = 1.0.0-1
 *   ...
 *   depend = frase-dados
 *   repo_file = frase-1.0.0-1.pkg   ← onde está, relativo à origem
 *   repo_size = 20480
 *   repo_checksum = sha256:9f2c...  ← o algoritmo vai no valor
 *
 * Regras de evolução: `index` maior que o conhecido é recusado; chaves
 * desconhecidas são ignoradas (no cabeçalho e nos blocos); chaves
 * `repo_*` são do índice e nenhum .PKGINFO pode usá-las.
 *
 * `pkg update` guarda uma cópia validada de cada INDEX em
 * <raiz>/VAR/LIB/PKG/SYNC/<repo>; o resto do pkg lê só essas cópias.
 */

#include "db.h"
#include "sha256.h"
#include "version.h"

#define PKG_INDEX_FORMAT_VERSION 1
#define PKG_REPOS_MAX            8

#define PKG_REPOS_FILE "ETC/PKG/REPOS"      /* relativo à raiz */
#define PKG_SYNC_DIR   "VAR/LIB/PKG/SYNC"
#define PKG_CACHE_DIR  "VAR/CACHE/PKG"

struct pkg_repo
{
    char name[PKG_NAME_MAX + 1];
    char origin[PKG_PATH_MAX];   /* "1:/REPO"; no futuro, tftp:// e http:// */
};

struct pkg_repos
{
    struct pkg_repo items[PKG_REPOS_MAX];
    int count;
};

/** Lê o texto de um REPOS. */
int pkg_repos_parse(const char* text, size_t len, struct pkg_repos* out);

/** Lê <raiz>/ETC/PKG/REPOS. PKG_ENOENT se não existe. */
int pkg_repos_load(const struct pkg_db* db, struct pkg_repos* out);

/** Um pacote que um repositório oferece. */
struct pkg_sync_entry
{
    struct pkg_manifest m;
    char file[PKG_NAME_MAX + PKG_VERSION_MAX + 8];   /* repo_file: o arquivo na origem */
    uint32_t size;                    /* repo_size                            */
    char sha256[PKG_SHA256_HEX];      /* de repo_checksum                     */
    int repo;                         /* índice em pkg_repos                  */
};

typedef int (*pkg_index_fn)(struct pkg_sync_entry* entry, void* ctx);

/**
 * Lê um INDEX inteiro, bloco a bloco (a memória usada é a de um bloco).
 * Chama @p fn para cada pacote; @p fn fica dona de entry->m (precisa
 * liberá-lo ou guardá-lo). Com @p expect_repo, o cabeçalho precisa dizer
 * esse nome. Em @p count, quantos pacotes havia.
 */
int pkg_index_read(const char* path, const char* expect_repo, int repo,
                   pkg_index_fn fn, void* ctx, int* count);

/** Tudo o que os repositórios configurados oferecem (as cópias do SYNC). */
struct pkg_sync
{
    struct pkg_repos repos;
    bool synced[PKG_REPOS_MAX];       /* tem cópia do índice? */
    struct pkg_sync_entry* items;
    int count;
    int capacity;
};

/** Carrega os índices de SYNC. PKG_ENOENT se nenhum repositório tem um. */
int pkg_sync_load(struct pkg_db* db, struct pkg_sync* out);
void pkg_sync_free(struct pkg_sync* sync);

/** O pacote @p name do primeiro repositório que o tiver, ou NULL. */
const struct pkg_sync_entry* pkg_sync_find(const struct pkg_sync* sync, const char* name);

/**
 * Quem satisfaz @p dep: um pacote com esse nome e versão compatível (na
 * ordem dos repositórios); se não houver, um que o forneça (`provide`).
 */
const struct pkg_sync_entry* pkg_sync_provider(const struct pkg_sync* sync, const struct pkg_dep* dep);

#endif
