#include "fs.h"
#include "manifest.h"   /* pkg_list */
#include "os.h"

int pkg_fs_read_all(const char* path, size_t limit, char** text, size_t* len)
{
    *text = NULL;
    *len = 0;
    FILE* f = fopen(path, "rb");
    if (!f)
    {
        return pkg_fail(PKG_ENOENT, "nao foi possivel abrir %s", path);
    }

    size_t cap = 1024, used = 0;
    char* buf = malloc(cap + 1);
    int res = buf ? PKG_OK : pkg_fail(PKG_ENOMEM, "sem memoria lendo %s", path);
    while (res == PKG_OK)
    {
        if (used == cap)
        {
            if (cap >= limit)
            {
                res = pkg_fail(PKG_EFORMAT, "%s tem %u bytes ou mais", path, (unsigned)limit);
                break;
            }
            size_t bigger = cap * 2 < limit ? cap * 2 : limit;
            char* grown = realloc(buf, bigger + 1);
            if (!grown)
            {
                res = pkg_fail(PKG_ENOMEM, "sem memoria lendo %s", path);
                break;
            }
            buf = grown;
            cap = bigger;
        }
        size_t n = fread(buf + used, 1, cap - used, f);
        if (n == 0)
        {
            if (ferror(f))
            {
                res = pkg_fail(PKG_EIO, "erro lendo %s", path);
            }
            break;
        }
        used += n;
    }
    fclose(f);

    if (res != PKG_OK)
    {
        free(buf);
        return res;
    }
    buf[used] = '\0';
    *text = buf;
    *len = used;
    return PKG_OK;
}

int pkg_fs_write_all(const char* path, const char* data, size_t len)
{
    FILE* f = fopen(path, "wb");
    if (!f)
    {
        return pkg_fail(PKG_EIO, "nao foi possivel criar %s", path);
    }
    bool ok = fwrite(data, 1, len, f) == len;
    ok = (fclose(f) == 0) && ok;
    return ok ? PKG_OK : pkg_fail(PKG_EIO, "erro gravando %s", path);
}

/* Cria cada diretório dos primeiros @p n bytes de @p relative. */
static int mkdirs_prefix(const char* root, const char* relative, size_t n)
{
    char rel[PKG_PATH_MAX], path[PKG_PATH_MAX];
    if (n >= sizeof(rel))
    {
        return pkg_fail(PKG_EINVAL, "caminho longo demais: %s", relative);
    }
    memcpy(rel, relative, n);
    rel[n] = '\0';
    while (n > 0 && rel[n - 1] == '/')
    {
        rel[--n] = '\0';
    }

    for (size_t i = 1; i <= n; i++)
    {
        if (rel[i] != '/' && rel[i] != '\0')
        {
            continue;
        }
        char saved = rel[i];
        rel[i] = '\0';
        int res = pkg_path_join(path, sizeof(path), root, rel);
        if (res == PKG_OK)
        {
            res = pkg_os_mkdir(path);
            if (res == PKG_EEXIST)
            {
                struct pkg_os_stat st;
                res = (pkg_os_stat(path, &st) == PKG_OK && st.is_dir)
                          ? PKG_OK
                          : pkg_fail(PKG_ECONFLICT, "'%s' existe e nao e um diretorio", rel);
            }
            else if (res != PKG_OK)
            {
                res = pkg_fail(res, "nao foi possivel criar %s", path);
            }
        }
        rel[i] = saved;
        if (res != PKG_OK)
        {
            return res;
        }
    }
    return PKG_OK;
}

int pkg_fs_mkdirs(const char* root, const char* relative)
{
    return mkdirs_prefix(root, relative, strlen(relative));
}

int pkg_fs_mkparents(const char* root, const char* relative)
{
    const char* slash = strrchr(relative, '/');
    return slash ? mkdirs_prefix(root, relative, (size_t)(slash - relative)) : PKG_OK;
}

/* Diretórios guardam "nome/" para lembrar o tipo sem outro stat. */
static int collect_visit(const char* name, bool is_dir, void* ctx)
{
    char entry[PKG_PATH_MAX];
    snprintf(entry, sizeof(entry), "%s%s", name, is_dir ? "/" : "");
    return pkg_list_add(ctx, entry) == PKG_OK ? 0 : 1;
}

int pkg_fs_remove_tree(const char* path)
{
    struct pkg_os_stat st;
    if (pkg_os_stat(path, &st) != PKG_OK)
    {
        return PKG_OK;
    }
    if (!st.is_dir)
    {
        return pkg_os_remove(path);
    }

    /* Primeiro a lista inteira, depois as remoções: apagar entradas de um
     * diretório enquanto ele é percorrido não é seguro em nenhum dos lados. */
    struct pkg_list names = { 0 };
    int res = pkg_os_listdir(path, collect_visit, &names);
    if (res > 0)
    {
        res = pkg_fail(PKG_ENOMEM, "sem memoria listando %s", path);
    }
    for (int i = 0; res == PKG_OK && i < names.count; i++)
    {
        char* name = names.items[i];
        size_t len = strlen(name);
        bool is_dir = len > 0 && name[len - 1] == '/';
        if (is_dir)
        {
            name[len - 1] = '\0';
        }
        char child[PKG_PATH_MAX];
        res = pkg_path_join(child, sizeof(child), path, name);
        if (res == PKG_OK)
        {
            res = is_dir ? pkg_fs_remove_tree(child) : pkg_os_remove(child);
        }
    }
    pkg_list_free(&names);
    if (res == PKG_OK)
    {
        res = pkg_os_remove(path);
    }
    return res == PKG_OK ? PKG_OK : pkg_fail(res, "nao foi possivel apagar %s", path);
}
