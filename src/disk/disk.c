#include "disk/disk.h"
#include "disk/ata.h"
#include "config.h"
#include "status.h"
#include "lib/string.h"
#include <stdbool.h>

#define ATA_MAX_SECTORS_PER_COMMAND 255

static struct ata_device devices[ATA_POSITIONS];
static struct disk disks[PEACHOS_MAX_DISKS];
static int disks_found;

/* ---------------------------------------------------------------------------
 * Cache de setores (LRU, write-through)
 *
 * O FAT16 relê os mesmos setores o tempo todo (a FAT, o diretório atual).
 * Guardar os últimos 128 setores (64 KiB) evita a maior parte dos acessos
 * ao disco. Write-through: toda escrita vai direto ao disco, então o cache
 * nunca tem dados "sujos" para perder.
 * ------------------------------------------------------------------------- */

struct cache_entry
{
    int disk;       /* com dois discos, o setor 100 de um não é o do outro */
    uint32_t lba;
    uint32_t last_use;
    uint8_t valid;
    uint8_t data[PEACHOS_SECTOR_SIZE];
};

static struct cache_entry cache[PEACHOS_DISK_CACHE_SECTORS];
static uint32_t cache_clock = 0;
static struct disk_cache_stats cache_stats;

static struct cache_entry* cache_lookup(int disk, uint32_t lba)
{
    for (int i = 0; i < PEACHOS_DISK_CACHE_SECTORS; i++)
    {
        if (cache[i].valid && cache[i].disk == disk && cache[i].lba == lba)
        {
            cache[i].last_use = ++cache_clock;
            return &cache[i];
        }
    }
    return NULL;
}

static struct cache_entry* cache_victim(void)
{
    struct cache_entry* victim = &cache[0];
    for (int i = 0; i < PEACHOS_DISK_CACHE_SECTORS; i++)
    {
        if (!cache[i].valid)
        {
            return &cache[i];
        }
        if (cache[i].last_use < victim->last_use)
        {
            victim = &cache[i];
        }
    }
    return victim;
}

static void cache_store(int disk, uint32_t lba, const void* data)
{
    struct cache_entry* entry = cache_lookup(disk, lba);
    if (!entry)
    {
        entry = cache_victim();
        entry->disk = disk;
        entry->lba = lba;
        entry->valid = 1;
        entry->last_use = ++cache_clock;
    }
    memcpy(entry->data, data, PEACHOS_SECTOR_SIZE);
}

void disk_cache_get_stats(struct disk_cache_stats* out)
{
    *out = cache_stats;
}

/* ---------------------------------------------------------------------------
 * Interface pública
 * ------------------------------------------------------------------------- */

void disk_search_and_init(void)
{
    memset(cache, 0, sizeof(cache));
    memset(disks, 0, sizeof(disks));
    disks_found = 0;

    int found = ata_detect(devices);
    for (int i = 0; i < found && i < PEACHOS_MAX_DISKS; i++)
    {
        struct disk* disk = &disks[i];
        disk->type = PEACHOS_DISK_TYPE_REAL;
        disk->sector_size = PEACHOS_SECTOR_SIZE;
        disk->id = i;
        disk->sectors = devices[i].sectors;
        disk->ata = &devices[i];
        disks_found = i + 1;   /* antes do fs_resolve: ele já lê o disco */
        disk->filesystem = fs_resolve(disk);
    }
}

int disk_count(void)
{
    return disks_found;
}

struct disk* disk_get(int index)
{
    return index >= 0 && index < disks_found ? &disks[index] : NULL;
}

/* O disco é da tabela e [lba, lba + total) cabe nele? */
static bool disk_range_ok(const struct disk* disk, uint32_t lba, uint32_t total)
{
    return disk >= disks && disk < disks + disks_found && lba < disk->sectors &&
           total <= disk->sectors - lba;
}

int disk_read_block(struct disk* idisk, uint32_t lba, uint32_t total, void* buf)
{
    if (!disk_range_ok(idisk, lba, total))
    {
        return -EIO;
    }

    uint8_t* out = buf;
    for (uint32_t i = 0; i < total; i++)
    {
        struct cache_entry* entry = cache_lookup(idisk->id, lba + i);
        if (entry)
        {
            cache_stats.hits++;
            memcpy(out + i * PEACHOS_SECTOR_SIZE, entry->data, PEACHOS_SECTOR_SIZE);
            continue;
        }

        cache_stats.misses++;
        int res = ata_read(idisk->ata, lba + i, 1, out + i * PEACHOS_SECTOR_SIZE);
        if (res < 0)
        {
            return res;
        }
        cache_store(idisk->id, lba + i, out + i * PEACHOS_SECTOR_SIZE);
    }
    return PEACHOS_ALL_OK;
}

int disk_write_block(struct disk* idisk, uint32_t lba, uint32_t total, const void* buf)
{
    if (!disk_range_ok(idisk, lba, total))
    {
        return -EIO;
    }

    const uint8_t* in = buf;
    while (total > 0)
    {
        uint8_t count = (uint8_t)(total > ATA_MAX_SECTORS_PER_COMMAND ? ATA_MAX_SECTORS_PER_COMMAND : total);
        int res = ata_write(idisk->ata, lba, count, in);
        if (res < 0)
        {
            return res;
        }
        for (uint8_t i = 0; i < count; i++)
        {
            cache_store(idisk->id, lba + i, in + i * PEACHOS_SECTOR_SIZE);
        }
        lba += count;
        in += count * PEACHOS_SECTOR_SIZE;
        total -= count;
    }
    return PEACHOS_ALL_OK;
}
