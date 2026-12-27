#include "sync.h"
#include "fs.h"
#include "installed.h"
#include "os.h"
#include "resolve.h"
#include "source.h"
#include <stdarg.h>

static void notice(const struct pkg_options* opts, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void notice(const struct pkg_options* opts, const char* fmt, ...)
{
    if (!opts || !opts->notice)
    {
        return;
    }
    char message[2 * PKG_PATH_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(message, sizeof(message), fmt, ap);
    va_end(ap);
    opts->notice(message, opts->ctx);
}

/* Apaga se existir (ENOENT não é erro). */
static int remove_if_exists(const char* path)
{
    int res = pkg_os_remove(path);
    return res == PKG_ENOENT ? PKG_OK : res;
}

/* ---- update --------------------------------------------------------------- */

static int update_one(const struct pkg_repo* repo, const char* sync_dir,
                      const struct pkg_options* opts)
{
    char tmp_name[PKG_NAME_MAX + 16], tmp[PKG_PATH_MAX], final[PKG_PATH_MAX];
    snprintf(tmp_name, sizeof(tmp_name), ".novo-%s", repo->name);
    int res = pkg_path_join(tmp, sizeof(tmp), sync_dir, tmp_name);
    if (res == PKG_OK) res = pkg_path_join(final, sizeof(final), sync_dir, repo->name);
    if (res == PKG_OK) res = remove_if_exists(tmp);
    if (res != PKG_OK)
    {
        return res;
    }

    int count = 0;
    res = pkg_source_fetch(repo->origin, "INDEX", tmp, NULL, NULL);
    if (res == PKG_OK)
    {
        /* Lê o arquivo inteiro antes de aceitá-lo. */
        res = pkg_index_read(tmp, repo->name, 0, NULL, NULL, &count);
    }
    if (res == PKG_OK) res = remove_if_exists(final);
    if (res == PKG_OK) res = pkg_os_rename(tmp, final);
    if (res != PKG_OK)
    {
        char detail[512];
        snprintf(detail, sizeof(detail), "%s", pkg_error_detail());
        pkg_os_remove(tmp);
        return pkg_fail(res, "%s: %s", repo->name, detail);
    }
    notice(opts, "%s: %d pacote(s) em %s", repo->name, count, repo->origin);
    return PKG_OK;
}

int pkg_update(struct pkg_db* db, const struct pkg_options* opts)
{
    struct pkg_repos repos;
    char sync_dir[PKG_PATH_MAX];
    int res = pkg_repos_load(db, &repos);
    if (res == PKG_OK) res = pkg_path_join(sync_dir, sizeof(sync_dir), db->root, PKG_SYNC_DIR);
    if (res == PKG_OK) res = pkg_fs_mkdirs(db->root, PKG_SYNC_DIR);
    if (res != PKG_OK)
    {
        return res;
    }

    /* Um repositório fora do ar não impede os outros de atualizarem. */
    int first_error = PKG_OK;
    char first_detail[512] = "";
    for (int i = 0; i < repos.count; i++)
    {
        res = update_one(&repos.items[i], sync_dir, opts);
        if (res != PKG_OK && first_error == PKG_OK)
        {
            first_error = res;
            snprintf(first_detail, sizeof(first_detail), "%s", pkg_error_detail());
        }
        else if (res != PKG_OK)
        {
            notice(opts, "%s", pkg_error_detail());
        }
    }
    return first_error == PKG_OK ? PKG_OK : pkg_fail(first_error, "%s", first_detail);
}

/* ---- install NOME ------------------------------------------------------------ */

/*
 * Garante <raiz>/VAR/CACHE/PKG/<repo_file> com o conteúdo que o índice
 * descreve. Um arquivo do cache que não confere (corrompido, ou de outra
 * versão do repositório) é baixado de novo.
 */
static int fetch_to_cache(struct pkg_db* db, const struct pkg_sync* sync, const struct pkg_sync_entry* e,
                          char* cached, const struct pkg_options* opts)
{
    char cache_dir[PKG_PATH_MAX], tmp_name[sizeof(e->file) + 8], tmp[PKG_PATH_MAX];
    int res = pkg_fs_mkdirs(db->root, PKG_CACHE_DIR);
    if (res == PKG_OK) res = pkg_path_join(cache_dir, sizeof(cache_dir), db->root, PKG_CACHE_DIR);
    if (res == PKG_OK) res = pkg_path_join(cached, PKG_PATH_MAX, cache_dir, e->file);
    if (res != PKG_OK)
    {
        return res;
    }

    char sha[PKG_SHA256_HEX];
    uint32_t size;
    struct pkg_os_stat st;
    if (pkg_os_stat(cached, &st) == PKG_OK && pkg_sha256_file(cached, sha, &size) == PKG_OK &&
        size == e->size && strcmp(sha, e->sha256) == 0)
    {
        return PKG_OK;   /* já no cache, e é o mesmo */
    }

    snprintf(tmp_name, sizeof(tmp_name), ".novo-%s", e->file);
    res = pkg_path_join(tmp, sizeof(tmp), cache_dir, tmp_name);
    if (res == PKG_OK) res = remove_if_exists(tmp);
    if (res != PKG_OK)
    {
        return res;
    }
    const struct pkg_repo* repo = &sync->repos.items[e->repo];
    notice(opts, "baixando %s de %s", e->file, repo->origin);
    res = pkg_source_fetch(repo->origin, e->file, tmp, sha, &size);
    if (res == PKG_OK && (size != e->size || strcmp(sha, e->sha256) != 0))
    {
        res = pkg_fail(PKG_ECHECKSUM, "%s em '%s' nao confere com o indice (o repositorio mudou? "
                       "rode 'pkg update')", e->file, repo->name);
    }
    if (res == PKG_OK) res = remove_if_exists(cached);
    if (res == PKG_OK) res = pkg_os_rename(tmp, cached);
    if (res != PKG_OK)
    {
        char detail[512];
        snprintf(detail, sizeof(detail), "%s", pkg_error_detail());
        pkg_os_remove(tmp);
        return pkg_fail(res, "%s", detail);
    }
    return PKG_OK;
}

int pkg_sync_install(struct pkg_db* db, const char* name, const struct pkg_options* opts)
{
    int res = pkg_recover(db, opts);
    if (res < 0)
    {
        return res;
    }

    struct pkg_sync sync;
    struct pkg_installed installed;
    struct pkg_plan plan = { 0 };
    res = pkg_sync_load(db, &sync);
    if (res != PKG_OK)
    {
        return res;
    }
    res = pkg_installed_load(db, &installed);
    if (res != PKG_OK)
    {
        pkg_sync_free(&sync);
        return res;
    }

    res = pkg_plan_add(&plan, &sync, &installed, name);
    if (res == PKG_OK) res = pkg_plan_check(&plan, &installed, opts);
    pkg_installed_free(&installed);   /* cada pkg_install recarrega o seu */

    if (res == PKG_OK && plan.count > 1)
    {
        char list[256] = "";
        for (int i = 0; i < plan.count; i++)
        {
            size_t len = strlen(list);
            snprintf(list + len, sizeof(list) - len, "%s%s %s", i ? ", " : "", plan.items[i]->m.name,
                     plan.items[i]->m.version);
        }
        notice(opts, "plano: %s", list);
    }

    char done[256] = "";
    for (int i = 0; res == PKG_OK && i < plan.count; i++)
    {
        const struct pkg_sync_entry* e = plan.items[i];
        char cached[PKG_PATH_MAX];
        res = fetch_to_cache(db, &sync, e, cached, opts);
        if (res == PKG_OK)
        {
            res = pkg_install(db, cached, opts);
        }
        if (res == PKG_OK)
        {
            notice(opts, "%s %s instalado", e->m.name, e->m.version);
            size_t len = strlen(done);
            snprintf(done + len, sizeof(done) - len, "%s%s", done[0] ? ", " : "", e->m.name);
        }
        else if (done[0])
        {
            res = pkg_fail_wrap(res, "ja instalados neste comando: %s; parou em '%s'", done, e->m.name);
        }
    }
    pkg_plan_free(&plan);
    pkg_sync_free(&sync);
    return res;
}
