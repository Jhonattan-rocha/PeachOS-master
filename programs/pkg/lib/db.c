#include "db.h"
#include "fs.h"
#include "os.h"
#include "version.h"

#define NEW_PREFIX     ".novo-"
#define REMOVED_PREFIX ".removido-"

static int join(char* out, const char* base, const char* name)
{
    return pkg_path_join(out, PKG_PATH_MAX, base, name);
}

static int mkdir_if_missing(const char* path)
{
    int res = pkg_os_mkdir(path);
    return res == PKG_EEXIST ? PKG_OK : res;
}

/* Apaga os arquivos de um diretório do banco e o próprio diretório. */
static int remove_entry_dir(const char* dir)
{
    char path[PKG_PATH_MAX];
    const char* files[] = { "PKGINFO", "FILES" };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++)
    {
        if (join(path, dir, files[i]) == PKG_OK)
        {
            pkg_os_remove(path);   /* pode não existir se a adição parou no meio */
        }
    }
    int res = pkg_os_remove(dir);
    return res == PKG_ENOENT ? PKG_OK : res;
}

struct recover_ctx
{
    struct pkg_db* db;
    int result;
};

static int recover_visit(const char* name, bool is_dir, void* ctx)
{
    struct recover_ctx* r = ctx;
    bool leftover = strncmp(name, NEW_PREFIX, strlen(NEW_PREFIX)) == 0 ||
                    strncmp(name, REMOVED_PREFIX, strlen(REMOVED_PREFIX)) == 0;
    if (!leftover || !is_dir)
    {
        return 0;
    }
    char path[PKG_PATH_MAX];
    int res = join(path, r->db->local, name);
    if (res == PKG_OK)
    {
        res = remove_entry_dir(path);
    }
    if (res != PKG_OK)
    {
        r->result = res;
    }
    return 0;
}

int pkg_db_open(struct pkg_db* db, const char* root, bool create)
{
    memset(db, 0, sizeof(*db));
    snprintf(db->root, sizeof(db->root), "%s", root);

    char var[PKG_PATH_MAX], lib[PKG_PATH_MAX], pkgdir[PKG_PATH_MAX], format_path[PKG_PATH_MAX];
    int res = join(var, root, "VAR");
    if (res == PKG_OK) res = join(lib, var, "LIB");
    if (res == PKG_OK) res = join(pkgdir, lib, "PKG");
    if (res == PKG_OK) res = join(db->local, pkgdir, "LOCAL");
    if (res == PKG_OK) res = join(format_path, pkgdir, "FORMAT");
    if (res != PKG_OK)
    {
        return res;
    }

    struct pkg_os_stat st;
    if (pkg_os_stat(format_path, &st) != PKG_OK)
    {
        if (!create)
        {
            return pkg_fail(PKG_ENOENT, "banco de pacotes nao encontrado em %s", pkgdir);
        }
        const char* dirs[] = { var, lib, pkgdir, db->local };
        for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
        {
            res = mkdir_if_missing(dirs[i]);
            if (res != PKG_OK)
            {
                return pkg_fail(res, "nao foi possivel criar %s", dirs[i]);
            }
        }
        char text[16];
        int n = snprintf(text, sizeof(text), "%d\n", PKG_DB_FORMAT_VERSION);
        res = pkg_fs_write_all(format_path, text, (size_t)n);
        if (res != PKG_OK)
        {
            return res;
        }
    }

    FILE* f = fopen(format_path, "rb");
    char text[16] = "";
    if (!f || !fgets(text, sizeof(text), f))
    {
        if (f)
        {
            fclose(f);
        }
        return pkg_fail(PKG_EIO, "nao foi possivel ler %s", format_path);
    }
    fclose(f);
    db->format = (int)strtol(text, NULL, 10);
    if (db->format <= 0)
    {
        return pkg_fail(PKG_EFORMAT, "%s invalido", format_path);
    }
    if (db->format > PKG_DB_FORMAT_VERSION)
    {
        return pkg_fail(PKG_EUNSUPPORTED, "banco no formato %d; este pkg entende ate o %d",
                        db->format, PKG_DB_FORMAT_VERSION);
    }
    /* Migrações de formatos antigos entram aqui quando existir o formato 2. */

    struct recover_ctx r = { .db = db, .result = PKG_OK };
    pkg_os_listdir(db->local, recover_visit, &r);
    return r.result;
}

struct list_ctx
{
    int (*fn)(const char* name, void* ctx);
    void* ctx;
};

static int list_visit(const char* name, bool is_dir, void* ctx)
{
    struct list_ctx* l = ctx;
    if (!is_dir || name[0] == '.')
    {
        return 0;
    }
    return l->fn(name, l->ctx);
}

int pkg_db_list(struct pkg_db* db, int (*fn)(const char* name, void* ctx), void* ctx)
{
    struct list_ctx l = { .fn = fn, .ctx = ctx };
    return pkg_os_listdir(db->local, list_visit, &l);
}

static int entry_file(struct pkg_db* db, const char* name, const char* file, char* out)
{
    if (!pkg_name_valid(name))
    {
        return pkg_fail(PKG_EINVAL, "nome de pacote invalido: '%s'", name);
    }
    char dir[PKG_PATH_MAX];
    int res = join(dir, db->local, name);
    return res == PKG_OK ? join(out, dir, file) : res;
}

int pkg_db_get(struct pkg_db* db, const char* name, struct pkg_manifest* out)
{
    char path[PKG_PATH_MAX];
    int res = entry_file(db, name, "PKGINFO", path);
    if (res != PKG_OK)
    {
        return res;
    }
    struct pkg_os_stat st;
    if (pkg_os_stat(path, &st) != PKG_OK)
    {
        return pkg_fail(PKG_ENOENT, "pacote '%s' nao esta instalado", name);
    }
    return pkg_manifest_load(path, out);
}

int pkg_db_files(struct pkg_db* db, const char* name, struct pkg_filelist* out)
{
    char path[PKG_PATH_MAX];
    int res = entry_file(db, name, "FILES", path);
    return res == PKG_OK ? pkg_filelist_load(path, out) : res;
}

struct owner_ctx
{
    struct pkg_db* db;
    const char* path;
    char* owner;
    int result;
};

static int owner_visit(const char* name, void* ctx)
{
    struct owner_ctx* o = ctx;
    struct pkg_filelist files;
    int res = pkg_db_files(o->db, name, &files);
    if (res != PKG_OK)
    {
        o->result = res;
        return 1;
    }
    int index = pkg_filelist_find(&files, o->path);
    bool found = index >= 0 && !files.items[index].is_dir;
    pkg_filelist_free(&files);
    if (found)
    {
        snprintf(o->owner, PKG_NAME_MAX + 1, "%s", name);
        o->result = PKG_OK;
        return 1;
    }
    return 0;
}

int pkg_db_owner(struct pkg_db* db, const char* path, char owner[PKG_NAME_MAX + 1])
{
    struct owner_ctx o = { .db = db, .path = path, .owner = owner, .result = PKG_ENOENT };
    pkg_db_list(db, owner_visit, &o);
    return o.result;
}

int pkg_db_add(struct pkg_db* db, const char* manifest_text, size_t manifest_len,
               const struct pkg_filelist* files)
{
    struct pkg_manifest m;
    int res = pkg_manifest_parse(manifest_text, manifest_len, &m);
    if (res != PKG_OK)
    {
        return res;
    }
    char name[PKG_NAME_MAX + 1];
    snprintf(name, sizeof(name), "%s", m.name);
    pkg_manifest_free(&m);

    char final_dir[PKG_PATH_MAX], tmp_name[PKG_NAME_MAX + 16], tmp_dir[PKG_PATH_MAX], path[PKG_PATH_MAX];
    snprintf(tmp_name, sizeof(tmp_name), NEW_PREFIX "%s", name);
    res = join(final_dir, db->local, name);
    if (res == PKG_OK) res = join(tmp_dir, db->local, tmp_name);
    if (res != PKG_OK)
    {
        return res;
    }

    struct pkg_os_stat st;
    if (pkg_os_stat(final_dir, &st) == PKG_OK)
    {
        return pkg_fail(PKG_EEXIST, "pacote '%s' ja esta no banco", name);
    }

    remove_entry_dir(tmp_dir);   /* sobra de uma tentativa interrompida */
    res = pkg_os_mkdir(tmp_dir);
    if (res == PKG_OK) res = join(path, tmp_dir, "PKGINFO");
    if (res == PKG_OK) res = pkg_fs_write_all(path, manifest_text, manifest_len);
    if (res == PKG_OK) res = join(path, tmp_dir, "FILES");
    if (res == PKG_OK)
    {
        FILE* f = fopen(path, "wb");
        res = f ? pkg_filelist_write(files, f) : pkg_fail(PKG_EIO, "nao foi possivel criar %s", path);
        if (f && fclose(f) != 0 && res == PKG_OK)
        {
            res = pkg_fail(PKG_EIO, "erro gravando %s", path);
        }
    }
    if (res == PKG_OK)
    {
        res = pkg_os_rename(tmp_dir, final_dir);   /* ← ponto de confirmação */
    }
    if (res != PKG_OK)
    {
        remove_entry_dir(tmp_dir);
    }
    return res;
}

int pkg_db_detach(struct pkg_db* db, const char* name, const char* dest)
{
    if (!pkg_name_valid(name))
    {
        return pkg_fail(PKG_EINVAL, "nome de pacote invalido: '%s'", name);
    }
    char dir[PKG_PATH_MAX];
    int res = join(dir, db->local, name);
    if (res == PKG_OK)
    {
        res = pkg_os_rename(dir, dest);   /* ← ponto de confirmação */
    }
    if (res == PKG_ENOENT)
    {
        return pkg_fail(PKG_ENOENT, "pacote '%s' nao esta instalado", name);
    }
    return res == PKG_OK ? PKG_OK : pkg_fail(res, "nao foi possivel tirar '%s' do banco", name);
}

int pkg_db_remove(struct pkg_db* db, const char* name)
{
    if (!pkg_name_valid(name))
    {
        return pkg_fail(PKG_EINVAL, "nome de pacote invalido: '%s'", name);
    }
    char final_dir[PKG_PATH_MAX], tmp_name[PKG_NAME_MAX + 16], tmp_dir[PKG_PATH_MAX];
    snprintf(tmp_name, sizeof(tmp_name), REMOVED_PREFIX "%s", name);
    int res = join(final_dir, db->local, name);
    if (res == PKG_OK) res = join(tmp_dir, db->local, tmp_name);
    if (res != PKG_OK)
    {
        return res;
    }

    res = pkg_os_rename(final_dir, tmp_dir);       /* ← ponto de confirmação */
    if (res == PKG_ENOENT)
    {
        return pkg_fail(PKG_ENOENT, "pacote '%s' nao esta instalado", name);
    }
    if (res != PKG_OK)
    {
        return pkg_fail(res, "nao foi possivel remover '%s' do banco", name);
    }
    return remove_entry_dir(tmp_dir);
}
