#ifndef PEACHOS_DISK_H
#define PEACHOS_DISK_H

/**
 * @file disk.h
 * @brief Disco ATA (barramento primário, mestre) em modo PIO + cache.
 *
 * PIO = "programmed I/O": a CPU copia cada palavra de 16 bits pela porta
 * 0x1F0. É o modo mais simples (sem DMA nem interrupções).
 */

#include <stdint.h>
#include "fs/file.h"

typedef unsigned int PEACHOS_DISK_TYPE;

/** Disco físico real. */
#define PEACHOS_DISK_TYPE_REAL 0

struct disk
{
    PEACHOS_DISK_TYPE type;
    int sector_size;
    int id;

    /** Sistema de arquivos que reconheceu este disco. */
    struct filesystem* filesystem;

    /** Dados privados do sistema de arquivos (ex.: struct fat_private). */
    void* fs_private;
};

/** Detecta o disco 0 e procura um sistema de arquivos nele. */
void disk_search_and_init(void);

/** Devolve o disco de índice @p index (só existe o 0), ou NULL. */
struct disk* disk_get(int index);

/** Lê @p total setores a partir do setor @p lba. 0 ou erro negativo. */
int disk_read_block(struct disk* idisk, uint32_t lba, uint32_t total, void* buf);

/** Escreve @p total setores (write-through: cache e disco). */
int disk_write_block(struct disk* idisk, uint32_t lba, uint32_t total, const void* buf);

struct disk_cache_stats
{
    uint32_t hits;
    uint32_t misses;
};

void disk_cache_get_stats(struct disk_cache_stats* out);

#endif
