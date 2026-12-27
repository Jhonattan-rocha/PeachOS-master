#ifndef PEACHOS_DISK_H
#define PEACHOS_DISK_H

/**
 * @file disk.h
 * @brief Os discos do sistema (0:/, 1:/...) e o cache de setores.
 *
 * No boot, ata_detect procura discos nas 4 posições IDE; eles são numerados
 * na ordem em que aparecem (primário mestre primeiro), e cada um é oferecido
 * aos sistemas de arquivos (fs_resolve). O disco 0 é o do boot.
 */

#include <stdint.h>
#include "fs/file.h"

struct ata_device;

typedef unsigned int PEACHOS_DISK_TYPE;

/** Disco físico real. */
#define PEACHOS_DISK_TYPE_REAL 0

struct disk
{
    PEACHOS_DISK_TYPE type;
    int sector_size;
    int id;                         /* o N de "N:/" */
    uint32_t sectors;               /* capacidade; leituras além dela dão -EIO */
    const struct ata_device* ata;   /* posição, modelo (NULL nos testes de host) */

    /** Sistema de arquivos que reconheceu este disco, ou NULL. */
    struct filesystem* filesystem;

    /** Dados privados do sistema de arquivos (ex.: struct fat_private). */
    void* fs_private;

    /** Rótulo do volume, preenchido pelo sistema de arquivos ("" se não houver). */
    char label[12];
};

/** Detecta os discos e procura um sistema de arquivos em cada um. */
void disk_search_and_init(void);

/** Quantos discos foram encontrados. */
int disk_count(void);

/** O disco de número @p index, ou NULL. */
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
