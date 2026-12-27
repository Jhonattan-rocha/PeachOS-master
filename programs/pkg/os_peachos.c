/* Operações de diretório da libpkg sobre as syscalls do PeachOS. */

#include "lib/os.h"
#include "lib/pkg.h"
#include "peachos.h"

static int map_error(int res)
{
    switch (-res)
    {
    case 0:      return PKG_OK;
    case ENOENT: return PKG_ENOENT;
    case EEXIST:
    case ENOTEMPTY: return PKG_EEXIST;   /* como no Linux (os_posix.c) */
    case ENOMEM: return PKG_ENOMEM;
    case EBADPATH:
    case ENAMETOOLONG: return PKG_EINVAL;
    default:     return PKG_EIO;
    }
}

int pkg_os_mkdir(const char* path)
{
    return map_error(mkdir(path));
}

int pkg_os_remove(const char* path)
{
    return map_error(unlink(path));
}

int pkg_os_rename(const char* from, const char* to)
{
    return map_error(rename(from, to));
}

int pkg_os_stat(const char* path, struct pkg_os_stat* out)
{
    struct peachos_stat st;
    int res = stat(path, &st);
    if (res < 0)
    {
        return map_error(res);
    }
    out->is_dir = (st.flags & PEACHOS_STAT_DIRECTORY) != 0;
    out->size = st.size;
    return PKG_OK;
}

int pkg_os_listdir(const char* path, pkg_os_dir_fn fn, void* ctx)
{
    int fd = open(path, "r");
    if (fd < 0)
    {
        return map_error(fd);
    }
    struct peachos_dirent e;
    int res, stop = 0;
    while (!stop && (res = readdir(fd, &e)) > 0)
    {
        if (strcmp(e.name, ".") == 0 || strcmp(e.name, "..") == 0)
        {
            continue;
        }
        stop = fn(e.name, (e.flags & PEACHOS_STAT_DIRECTORY) != 0, ctx);
    }
    close(fd);
    return stop ? stop : (res < 0 ? map_error(res) : PKG_OK);
}
