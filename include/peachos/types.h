#ifndef PEACHOS_ABI_TYPES_H
#define PEACHOS_ABI_TYPES_H

/**
 * @file types.h
 * @brief Estruturas trocadas entre kernel e userland pelas syscalls.
 *
 * Todas têm layout fixo (só tipos de tamanho definido) porque o kernel e os
 * programas são compilados separadamente.
 *
 * ABI v1 (PEACHOS_ABI_VERSION em syscall.h) — CONGELADA: estas structs e
 * constantes não mudam mais. Precisa de algo diferente? Crie uma struct
 * nova e uma syscall nova. Veja docs/design/gerenciador-de-pacotes.md (P2).
 *
 * Nomes de arquivo são texto UTF-8.
 */

#include <stdint.h>

#define PEACHOS_MAX_PATH        256   /**< caminho completo, com o '\0'        */
#define PEACHOS_MAX_NAME        256   /**< um nome (UTF-8), com o '\0'         */
#define PEACHOS_MAX_ARGUMENTS   16
#define PEACHOS_MAX_ARGUMENT    256   /**< cada argumento, com o '\0'          */

/* Descritores padrão de todo processo */
#define PEACHOS_STDIN   0
#define PEACHOS_STDOUT  1
#define PEACHOS_STDERR  2

/* whence de SYS_SEEK */
#define PEACHOS_SEEK_SET 0
#define PEACHOS_SEEK_CUR 1
#define PEACHOS_SEEK_END 2

/* peachos_stat.flags / peachos_dirent.flags */
#define PEACHOS_STAT_READ_ONLY  0x01
#define PEACHOS_STAT_DIRECTORY  0x02

struct peachos_stat
{
    uint32_t size;      /**< tamanho em bytes (0 para diretórios)  */
    uint32_t flags;     /**< PEACHOS_STAT_*                         */
    uint16_t mdate;     /**< data de modificação no formato FAT     */
    uint16_t mtime;     /**< hora de modificação no formato FAT     */
};

struct peachos_dirent
{
    char name[PEACHOS_MAX_NAME];
    uint8_t flags;      /**< PEACHOS_STAT_*                         */
    uint32_t size;
    uint16_t mdate;
    uint16_t mtime;
};

struct peachos_meminfo
{
    uint32_t heap_total;      /**< bytes no heap do kernel           */
    uint32_t heap_used;       /**< bytes em uso                      */
    uint32_t block_size;      /**< granularidade do heap             */
    uint32_t process_count;
};

#define PEACHOS_PROC_READY     0
#define PEACHOS_PROC_BLOCKED   1

struct peachos_procinfo
{
    int32_t pid;
    int32_t parent;           /**< pid do pai, ou -1                 */
    uint32_t state;           /**< PEACHOS_PROC_*                    */
    uint32_t memory;          /**< bytes alocados para o processo    */
    char name[PEACHOS_MAX_PATH];
};

/* Onde está o disco (struct peachos_diskinfo.location) */
#define PEACHOS_DISK_PRIMARY_MASTER    0
#define PEACHOS_DISK_PRIMARY_SLAVE     1
#define PEACHOS_DISK_SECONDARY_MASTER  2
#define PEACHOS_DISK_SECONDARY_SLAVE   3

/** Preenchida por SYS_DISKINFO (acrescentada à ABI v1). */
struct peachos_diskinfo
{
    uint32_t sectors;        /**< capacidade, em setores                    */
    uint32_t sector_size;    /**< bytes por setor (512)                     */
    uint32_t location;       /**< PEACHOS_DISK_*                            */
    char model[44];          /**< o que o disco diz ser ("QEMU HARDDISK")   */
    char filesystem[16];     /**< "FAT16", ou "" se nenhum o reconheceu     */
    char label[16];          /**< rótulo do volume, ou ""                   */
};

/** Preenchida por SYS_UNAME. */
struct peachos_uname
{
    char sysname[16];        /**< "PeachOS"                                  */
    char release[16];        /**< versão do kernel, ex.: "2.0.0"            */
    char machine[16];        /**< arquitetura: "i686"                        */
    uint32_t abi_version;    /**< PEACHOS_ABI_VERSION do kernel              */
    uint32_t syscall_count;  /**< quantas syscalls o kernel conhece; um
                                  programa pode testar se uma existe          */
};

/**
 * Lista encadeada de argumentos usada por SYS_SYSTEM (formato do curso).
 * O primeiro argumento é o nome do programa.
 */
struct command_argument
{
    char argument[PEACHOS_MAX_ARGUMENT];
    struct command_argument* next;
};

/** Preenchida por SYS_GET_ARGS: argv aponta para memória do processo. */
struct process_arguments
{
    int argc;
    char** argv;
};

#endif
