#include "fs/file.h"
#include "config.h"
#include "kernel.h"
#include "status.h"
#include "memory/heap/kheap.h"
#include "lib/string.h"
#include "disk/disk.h"
#include "fs/fat/fat16.h"

static struct filesystem* filesystems[PEACHOS_MAX_FILESYSTEMS];
static struct file_descriptor* file_descriptors[PEACHOS_MAX_FILE_DESCRIPTORS];

void fs_insert_filesystem(struct filesystem* filesystem)
{
    for (int i = 0; i < PEACHOS_MAX_FILESYSTEMS; i++)
    {
        if (!filesystems[i])
        {
            filesystems[i] = filesystem;
            return;
        }
    }
    panic("fs_insert_filesystem: tabela de sistemas de arquivos cheia");
}

void fs_init(void)
{
    memset(file_descriptors, 0, sizeof(file_descriptors));
    memset(filesystems, 0, sizeof(filesystems));
    fs_insert_filesystem(fat16_init());
}

struct filesystem* fs_resolve(struct disk* disk)
{
    for (int i = 0; i < PEACHOS_MAX_FILESYSTEMS; i++)
    {
        if (filesystems[i] && filesystems[i]->resolve(disk) == PEACHOS_ALL_OK)
        {
            return filesystems[i];
        }
    }
    return NULL;
}

FILE_MODE file_get_mode_by_string(const char* str)
{
    if (str[0] == '\0' || str[1] != '\0')
    {
        return FILE_MODE_INVALID;
    }
    switch (str[0])
    {
    case 'r': return FILE_MODE_READ;
    case 'w': return FILE_MODE_WRITE;
    case 'a': return FILE_MODE_APPEND;
    default:  return FILE_MODE_INVALID;
    }
}

static int file_new_descriptor(struct file_descriptor** desc_out)
{
    for (int i = 0; i < PEACHOS_MAX_FILE_DESCRIPTORS; i++)
    {
        if (!file_descriptors[i])
        {
            struct file_descriptor* desc = kzalloc(sizeof(struct file_descriptor));
            if (!desc)
            {
                return -ENOMEM;
            }
            desc->index = i + 1;   /* descritores começam em 1 */
            file_descriptors[i] = desc;
            *desc_out = desc;
            return PEACHOS_ALL_OK;
        }
    }
    return -EMFILE;
}

static void file_free_descriptor(struct file_descriptor* desc)
{
    file_descriptors[desc->index - 1] = NULL;
    kfree(desc);
}

static struct file_descriptor* file_get_descriptor(int fd)
{
    if (fd <= 0 || fd > PEACHOS_MAX_FILE_DESCRIPTORS)
    {
        return NULL;
    }
    return file_descriptors[fd - 1];
}

/* Decompõe o caminho e encontra o disco + sistema de arquivos dele. */
static int vfs_resolve(const char* path, struct path_root** root_out, struct disk** disk_out)
{
    struct path_root* root = pathparser_parse(path, NULL);
    if (!root)
    {
        return -EBADPATH;
    }

    struct disk* disk = disk_get(root->drive_no);
    if (!disk || !disk->filesystem)
    {
        pathparser_free(root);
        /* disco que não existe × disco sem volume que saibamos ler */
        return disk ? -EFSNOTUS : -ENODEV;
    }

    *root_out = root;
    *disk_out = disk;
    return PEACHOS_ALL_OK;
}

int vfs_open(const char* path, const char* mode_str)
{
    FILE_MODE mode = file_get_mode_by_string(mode_str);
    if (mode == FILE_MODE_INVALID)
    {
        return -EINVARG;
    }

    struct path_root* root;
    struct disk* disk;
    int res = vfs_resolve(path, &root, &disk);
    if (res < 0)
    {
        return res;
    }

    void* private = disk->filesystem->open(disk, root->first, mode);
    /* O driver não guarda referências ao caminho: pode liberar já.
     * O original nunca liberava o caminho num fopen bem-sucedido (F03). */
    pathparser_free(root);
    if (ISERR(private))
    {
        return ERROR_I(private);
    }

    struct file_descriptor* desc = NULL;
    res = file_new_descriptor(&desc);
    if (res < 0)
    {
        disk->filesystem->close(private);
        return res;
    }

    desc->filesystem = disk->filesystem;
    desc->private = private;
    desc->disk = disk;
    return desc->index;
}

int vfs_read(int fd, void* buf, uint32_t size)
{
    struct file_descriptor* desc = file_get_descriptor(fd);
    if (!desc)
    {
        return -EBADF;
    }
    return desc->filesystem->read(desc->disk, desc->private, buf, size);
}

int vfs_write(int fd, const void* buf, uint32_t size)
{
    struct file_descriptor* desc = file_get_descriptor(fd);
    if (!desc)
    {
        return -EBADF;
    }
    if (!desc->filesystem->write)
    {
        return -ERDONLY;
    }
    return desc->filesystem->write(desc->disk, desc->private, buf, size);
}

int vfs_seek(int fd, int32_t offset, FILE_SEEK_MODE whence)
{
    struct file_descriptor* desc = file_get_descriptor(fd);
    if (!desc)
    {
        return -EBADF;
    }
    return desc->filesystem->seek(desc->private, offset, whence);
}

int vfs_stat(int fd, struct peachos_stat* stat)
{
    struct file_descriptor* desc = file_get_descriptor(fd);
    if (!desc)
    {
        return -EBADF;
    }
    return desc->filesystem->stat(desc->disk, desc->private, stat);
}

int vfs_stat_path(const char* path, struct peachos_stat* stat)
{
    int fd = vfs_open(path, "r");
    if (fd < 0)
    {
        return fd;
    }
    int res = vfs_stat(fd, stat);
    vfs_close(fd);
    return res;
}

int vfs_readdir(int fd, struct peachos_dirent* out)
{
    struct file_descriptor* desc = file_get_descriptor(fd);
    if (!desc)
    {
        return -EBADF;
    }
    if (!desc->filesystem->readdir)
    {
        return -EUNIMP;
    }
    return desc->filesystem->readdir(desc->disk, desc->private, out);
}

int vfs_close(int fd)
{
    struct file_descriptor* desc = file_get_descriptor(fd);
    if (!desc)
    {
        return -EBADF;
    }

    int res = desc->filesystem->close(desc->private);
    file_free_descriptor(desc);
    return res;
}

int vfs_mkdir(const char* path)
{
    struct path_root* root;
    struct disk* disk;
    int res = vfs_resolve(path, &root, &disk);
    if (res < 0)
    {
        return res;
    }

    res = disk->filesystem->mkdir ? disk->filesystem->mkdir(disk, root->first) : -ERDONLY;
    pathparser_free(root);
    return res;
}

int vfs_unlink(const char* path)
{
    struct path_root* root;
    struct disk* disk;
    int res = vfs_resolve(path, &root, &disk);
    if (res < 0)
    {
        return res;
    }

    res = disk->filesystem->unlink ? disk->filesystem->unlink(disk, root->first) : -ERDONLY;
    pathparser_free(root);
    return res;
}

/* `inner` é `outer` ou está dentro dele? (sem diferenciar caixa, como o FAT) */
static int path_is_inside(const char* inner, const char* outer)
{
    size_t len = strlen(outer);
    return istrncmp(inner, outer, len) == 0 && (inner[len] == '\0' || inner[len] == '/');
}

int vfs_rename(const char* from, const char* to)
{
    struct path_root* from_root;
    struct path_root* to_root;
    struct disk* from_disk;
    struct disk* to_disk;

    int res = vfs_resolve(from, &from_root, &from_disk);
    if (res < 0)
    {
        return res;
    }
    res = vfs_resolve(to, &to_root, &to_disk);
    if (res < 0)
    {
        pathparser_free(from_root);
        return res;
    }

    if (from_disk != to_disk)
    {
        res = -EXDEV;
    }
    else if (!from_root->first || !to_root->first)
    {
        res = -EPERM;   /* a raiz não se move nem é sobrescrita */
    }
    else if (path_is_inside(to, from) && istrcmp(to, from) != 0)
    {
        res = -EINVARG; /* mover "0:/A" para "0:/A/B/A" desconectaria a árvore */
    }
    else if (!from_disk->filesystem->rename)
    {
        res = -ERDONLY;
    }
    else
    {
        res = from_disk->filesystem->rename(from_disk, from_root->first, to_root->first);
    }

    pathparser_free(from_root);
    pathparser_free(to_root);
    return res;
}

int vfs_open_count(void)
{
    int count = 0;
    for (int i = 0; i < PEACHOS_MAX_FILE_DESCRIPTORS; i++)
    {
        if (file_descriptors[i])
        {
            count++;
        }
    }
    return count;
}
