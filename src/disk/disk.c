#include "disk/disk.h"
#include "io/io.h"
#include "config.h"
#include "status.h"
#include "lib/string.h"

/* Registradores do barramento ATA primário */
#define ATA_DATA         0x1F0
#define ATA_ERROR        0x1F1
#define ATA_SECTOR_COUNT 0x1F2
#define ATA_LBA_LOW      0x1F3
#define ATA_LBA_MID      0x1F4
#define ATA_LBA_HIGH     0x1F5
#define ATA_DRIVE_HEAD   0x1F6
#define ATA_STATUS       0x1F7
#define ATA_COMMAND      0x1F7
#define ATA_CONTROL      0x3F6

#define ATA_CMD_READ_SECTORS  0x20
#define ATA_CMD_WRITE_SECTORS 0x30
#define ATA_CMD_CACHE_FLUSH   0xE7

#define ATA_SR_BSY  0x80   /* ocupado: os outros bits não valem nada   */
#define ATA_SR_DRDY 0x40   /* pronto para receber comandos             */
#define ATA_SR_DF   0x20   /* falha do dispositivo                     */
#define ATA_SR_DRQ  0x08   /* o disco quer transferir dados agora      */
#define ATA_SR_ERR  0x01   /* erro: detalhes em ATA_ERROR              */

#define ATA_TIMEOUT 10000000
#define ATA_MAX_SECTORS_PER_COMMAND 255

static struct disk disk;

/* ---------------------------------------------------------------------------
 * Driver ATA PIO
 * ------------------------------------------------------------------------- */

/* Ler o status 4 vezes dá ~400 ns, o tempo que o disco precisa depois de
 * trocar de drive ou receber um comando para o status ficar válido. */
static void ata_delay_400ns(void)
{
    for (int i = 0; i < 4; i++)
    {
        insb(ATA_STATUS);
    }
}

static int ata_wait_not_busy(void)
{
    for (int i = 0; i < ATA_TIMEOUT; i++)
    {
        uint8_t status = insb(ATA_STATUS);
        if (!(status & ATA_SR_BSY))
        {
            return (status & (ATA_SR_ERR | ATA_SR_DF)) ? -EIO : PEACHOS_ALL_OK;
        }
    }
    return -EIO;
}

/* Espera o disco pedir/entregar dados (DRQ) — ou acusar erro. */
static int ata_wait_drq(void)
{
    for (int i = 0; i < ATA_TIMEOUT; i++)
    {
        uint8_t status = insb(ATA_STATUS);
        if (status & ATA_SR_BSY)
        {
            continue;
        }
        if (status & (ATA_SR_ERR | ATA_SR_DF))
        {
            return -EIO;
        }
        if (status & ATA_SR_DRQ)
        {
            return PEACHOS_ALL_OK;
        }
    }
    return -EIO;
}

static int ata_issue(uint32_t lba, uint8_t count, uint8_t command)
{
    int res = ata_wait_not_busy();
    if (res < 0)
    {
        return res;
    }

    outb(ATA_DRIVE_HEAD, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));  /* LBA, mestre */
    ata_delay_400ns();
    outb(ATA_SECTOR_COUNT, count);
    outb(ATA_LBA_LOW, (uint8_t)lba);
    outb(ATA_LBA_MID, (uint8_t)(lba >> 8));
    outb(ATA_LBA_HIGH, (uint8_t)(lba >> 16));
    outb(ATA_COMMAND, command);
    ata_delay_400ns();
    return PEACHOS_ALL_OK;
}

static int ata_read(uint32_t lba, uint8_t count, void* buf)
{
    int res = ata_issue(lba, count, ATA_CMD_READ_SECTORS);
    for (uint8_t s = 0; res == PEACHOS_ALL_OK && s < count; s++)
    {
        res = ata_wait_drq();
        if (res == PEACHOS_ALL_OK)
        {
            insw_rep(ATA_DATA, (uint8_t*)buf + s * PEACHOS_SECTOR_SIZE, PEACHOS_SECTOR_SIZE / 2);
        }
    }
    return res;
}

/*
 * Escrita: para CADA setor, espere DRQ (o disco pedindo dados) e envie 256
 * words. Depois do ÚLTIMO setor o disco não pede mais nada — DRQ nunca mais
 * acende —, então o certo é esperar BSY apagar. O código original esperava
 * DRQ depois de cada setor e caía no timeout no último (bug F12; veja
 * docs/bugs/saga-do-mkdir.md).
 */
static int ata_write(uint32_t lba, uint8_t count, const void* buf)
{
    int res = ata_issue(lba, count, ATA_CMD_WRITE_SECTORS);
    for (uint8_t s = 0; res == PEACHOS_ALL_OK && s < count; s++)
    {
        res = ata_wait_drq();
        if (res == PEACHOS_ALL_OK)
        {
            outsw_rep(ATA_DATA, (const uint8_t*)buf + s * PEACHOS_SECTOR_SIZE, PEACHOS_SECTOR_SIZE / 2);
        }
    }
    if (res < 0)
    {
        return res;
    }

    res = ata_wait_not_busy();
    if (res < 0)
    {
        return res;
    }

    /* Garante que os dados saíram do cache interno do disco. */
    outb(ATA_COMMAND, ATA_CMD_CACHE_FLUSH);
    ata_delay_400ns();
    return ata_wait_not_busy();
}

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
    uint32_t lba;
    uint32_t last_use;
    uint8_t valid;
    uint8_t data[PEACHOS_SECTOR_SIZE];
};

static struct cache_entry cache[PEACHOS_DISK_CACHE_SECTORS];
static uint32_t cache_clock = 0;
static struct disk_cache_stats cache_stats;

static struct cache_entry* cache_lookup(uint32_t lba)
{
    for (int i = 0; i < PEACHOS_DISK_CACHE_SECTORS; i++)
    {
        if (cache[i].valid && cache[i].lba == lba)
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

static void cache_store(uint32_t lba, const void* data)
{
    struct cache_entry* entry = cache_lookup(lba);
    if (!entry)
    {
        entry = cache_victim();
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
    /* nIEN = 1: o disco não gera IRQ 14; usamos espera ativa (polling). */
    outb(ATA_CONTROL, 0x02);

    memset(cache, 0, sizeof(cache));
    memset(&disk, 0, sizeof(disk));
    disk.type = PEACHOS_DISK_TYPE_REAL;
    disk.sector_size = PEACHOS_SECTOR_SIZE;
    disk.id = 0;
    disk.filesystem = fs_resolve(&disk);
}

struct disk* disk_get(int index)
{
    return index == 0 ? &disk : NULL;
}

int disk_read_block(struct disk* idisk, uint32_t lba, uint32_t total, void* buf)
{
    if (idisk != &disk)
    {
        return -EIO;
    }

    uint8_t* out = buf;
    for (uint32_t i = 0; i < total; i++)
    {
        struct cache_entry* entry = cache_lookup(lba + i);
        if (entry)
        {
            cache_stats.hits++;
            memcpy(out + i * PEACHOS_SECTOR_SIZE, entry->data, PEACHOS_SECTOR_SIZE);
            continue;
        }

        cache_stats.misses++;
        int res = ata_read(lba + i, 1, out + i * PEACHOS_SECTOR_SIZE);
        if (res < 0)
        {
            return res;
        }
        cache_store(lba + i, out + i * PEACHOS_SECTOR_SIZE);
    }
    return PEACHOS_ALL_OK;
}

int disk_write_block(struct disk* idisk, uint32_t lba, uint32_t total, const void* buf)
{
    if (idisk != &disk)
    {
        return -EIO;
    }

    const uint8_t* in = buf;
    while (total > 0)
    {
        uint8_t count = (uint8_t)(total > ATA_MAX_SECTORS_PER_COMMAND ? ATA_MAX_SECTORS_PER_COMMAND : total);
        int res = ata_write(lba, count, in);
        if (res < 0)
        {
            return res;
        }
        for (uint8_t i = 0; i < count; i++)
        {
            cache_store(lba + i, in + i * PEACHOS_SECTOR_SIZE);
        }
        lba += count;
        in += count * PEACHOS_SECTOR_SIZE;
        total -= count;
    }
    return PEACHOS_ALL_OK;
}
