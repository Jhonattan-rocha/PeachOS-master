#ifndef PEACHOS_FILE_H
#define PEACHOS_FILE_H

/**
 * @file file.h
 * @brief VFS — camada virtual de sistema de arquivos.
 *
 * A VFS não sabe nada de FAT16: ela recebe caminhos absolutos, descobre o
 * disco pelo número do drive ("0:/...") e repassa a operação para o driver
 * de sistema de arquivos registrado nesse disco, por meio de uma tabela de
 * ponteiros de função (struct filesystem) — o mesmo padrão do Linux.
 *
 * Os descritores devolvidos aqui são internos do kernel. Cada processo tem
 * a sua própria tabela que mapeia fds do usuário (0, 1, 2, 3...) para eles.
 */

#include <stdint.h>
#include "fs/pparser.h"
#include "peachos/types.h"

typedef unsigned int FILE_SEEK_MODE;
#ifndef SEEK_SET   /* nos testes de host, o <stdio.h> já define (mesmos valores) */
#define SEEK_SET PEACHOS_SEEK_SET
#define SEEK_CUR PEACHOS_SEEK_CUR
#define SEEK_END PEACHOS_SEEK_END
#endif

typedef unsigned int FILE_MODE;
enum
{
    FILE_MODE_READ,     /**< "r": leitura; precisa existir                 */
    FILE_MODE_WRITE,    /**< "w": escrita; cria ou trunca                  */
    FILE_MODE_APPEND,   /**< "a": escrita no fim; cria se não existir      */
    FILE_MODE_INVALID
};

struct disk;

typedef int   (*FS_RESOLVE_FUNCTION)(struct disk* disk);
typedef void* (*FS_OPEN_FUNCTION)(struct disk* disk, struct path_part* path, FILE_MODE mode);
typedef int   (*FS_READ_FUNCTION)(struct disk* disk, void* private, void* out, uint32_t size);
typedef int   (*FS_WRITE_FUNCTION)(struct disk* disk, void* private, const void* in, uint32_t size);
typedef int   (*FS_SEEK_FUNCTION)(void* private, int32_t offset, FILE_SEEK_MODE seek_mode);
typedef int   (*FS_STAT_FUNCTION)(struct disk* disk, void* private, struct peachos_stat* stat);
typedef int   (*FS_READDIR_FUNCTION)(struct disk* disk, void* private, struct peachos_dirent* out);
typedef int   (*FS_CLOSE_FUNCTION)(void* private);
typedef int   (*FS_MKDIR_FUNCTION)(struct disk* disk, struct path_part* path);
typedef int   (*FS_UNLINK_FUNCTION)(struct disk* disk, struct path_part* path);
typedef int   (*FS_RENAME_FUNCTION)(struct disk* disk, struct path_part* from, struct path_part* to);

/** Operações que um driver de sistema de arquivos implementa. */
struct filesystem
{
    /** Devolve 0 se reconhece o disco (e prepara disk->fs_private). */
    FS_RESOLVE_FUNCTION resolve;
    FS_OPEN_FUNCTION open;       /**< devolve dado privado ou ERROR(-código) */
    FS_READ_FUNCTION read;       /**< bytes lidos (0 = fim) ou erro          */
    FS_WRITE_FUNCTION write;     /**< bytes escritos ou erro                 */
    FS_SEEK_FUNCTION seek;       /**< nova posição ou erro                   */
    FS_STAT_FUNCTION stat;
    FS_READDIR_FUNCTION readdir; /**< 1 = entrada, 0 = fim, ou erro          */
    FS_CLOSE_FUNCTION close;
    FS_MKDIR_FUNCTION mkdir;
    FS_UNLINK_FUNCTION unlink;
    FS_RENAME_FUNCTION rename;   /**< renomeia ou move (mesmo disco)      */
    char name[20];
};

struct file_descriptor
{
    int index;                 /**< descritor (começa em 1) */
    struct filesystem* filesystem;
    void* private;             /**< dado privado do driver */
    struct disk* disk;
};

void fs_init(void);
void fs_insert_filesystem(struct filesystem* filesystem);
struct filesystem* fs_resolve(struct disk* disk);

/** "r", "w" ou "a" → FILE_MODE. */
FILE_MODE file_get_mode_by_string(const char* str);

/* Todas recebem caminhos ABSOLUTOS ("0:/..."). Erros são negativos. */
int vfs_open(const char* path, const char* mode);
int vfs_read(int fd, void* buf, uint32_t size);
int vfs_write(int fd, const void* buf, uint32_t size);
int vfs_seek(int fd, int32_t offset, FILE_SEEK_MODE whence);
int vfs_stat(int fd, struct peachos_stat* stat);
int vfs_stat_path(const char* path, struct peachos_stat* stat);
int vfs_readdir(int fd, struct peachos_dirent* out);
int vfs_close(int fd);
int vfs_mkdir(const char* path);
int vfs_unlink(const char* path);

/**
 * Renomeia ou move @p from para @p to (que não pode existir). Os dois no
 * mesmo disco (-EXDEV) e um diretório não pode ir para dentro de si mesmo.
 */
int vfs_rename(const char* from, const char* to);

/** Quantidade de descritores abertos no kernel (para detectar vazamentos). */
int vfs_open_count(void);

#endif
