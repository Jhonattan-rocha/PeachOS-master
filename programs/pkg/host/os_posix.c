/*
 * Operações de diretório da libpkg sobre POSIX (Linux). Usado pelos testes
 * de host e pelo `pkg --root` que monta a imagem. Reproduz a semântica do
 * PeachOS onde ela difere: rename NÃO sobrescreve o destino.
 */

#include "../lib/os.h"
#include "../lib/pkg.h"
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

static int map_errno(void)
{
    switch (errno)
    {
    case ENOENT:
    case ENOTDIR: return PKG_ENOENT;
    case EEXIST:
    case ENOTEMPTY: return PKG_EEXIST;
    case ENOMEM:  return PKG_ENOMEM;
    case ENAMETOOLONG: return PKG_EINVAL;
    default:      return PKG_EIO;
    }
}

int pkg_os_mkdir(const char* path)
{
    return mkdir(path, 0755) == 0 ? PKG_OK : map_errno();
}

int pkg_os_remove(const char* path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
    {
        return map_errno();
    }
    int res = S_ISDIR(st.st_mode) ? rmdir(path) : unlink(path);
    return res == 0 ? PKG_OK : map_errno();
}

int pkg_os_rename(const char* from, const char* to)
{
    struct stat st;
    if (lstat(to, &st) == 0)
    {
        return PKG_EEXIST;   /* como no PeachOS: nunca sobrescreve */
    }
    return rename(from, to) == 0 ? PKG_OK : map_errno();
}

int pkg_os_stat(const char* path, struct pkg_os_stat* out)
{
    struct stat st;
    if (stat(path, &st) != 0)
    {
        return map_errno();
    }
    out->is_dir = S_ISDIR(st.st_mode);
    out->size = (uint32_t)st.st_size;
    return PKG_OK;
}

int pkg_os_listdir(const char* path, pkg_os_dir_fn fn, void* ctx)
{
    DIR* dir = opendir(path);
    if (!dir)
    {
        return map_errno();
    }
    struct dirent* e;
    int stop = 0;
    while (!stop && (e = readdir(dir)) != NULL)
    {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
        {
            continue;
        }
        char full[4096];   /* PATH_MAX do Linux */
        int n = snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
        if (n < 0 || (size_t)n >= sizeof(full))
        {
            continue;   /* caminho maior que o Linux aceita: não há como existir */
        }
        struct stat st;
        bool is_dir = stat(full, &st) == 0 && S_ISDIR(st.st_mode);
        stop = fn(e->d_name, is_dir, ctx);
    }
    closedir(dir);
    return stop;
}
