/*
 * disk.c sobre discos ATA de mentira (este arquivo implementa ata.h):
 * numeração, limites de cada disco e o cache de setores.
 */

#include "tests/unit/test.h"
#include "disk/ata.h"
#include "disk/disk.h"
#include "status.h"
#include "config.h"
#include <string.h>

/* Dois discos: primário mestre com 100 setores e secundário escravo com 50
 * (as posições do meio vazias, como num PC com um CD-ROM). */
static uint8_t data[2][100][PEACHOS_SECTOR_SIZE];
static int ata_reads, ata_writes;

int ata_detect(struct ata_device out[ATA_POSITIONS])
{
    memset(out, 0, sizeof(struct ata_device) * ATA_POSITIONS);
    out[0] = (struct ata_device){ .io = 0x1F0, .position = 0, .sectors = 100, .model = "FALSO A" };
    out[1] = (struct ata_device){ .io = 0x170, .slave = 1, .position = 3, .sectors = 50, .model = "FALSO B" };
    return 2;
}

static uint8_t* sector_at(const struct ata_device* dev, uint32_t lba)
{
    return data[dev->position == 0 ? 0 : 1][lba];
}

int ata_read(const struct ata_device* dev, uint32_t lba, uint8_t count, void* buf)
{
    ata_reads++;
    memcpy(buf, sector_at(dev, lba), (size_t)count * PEACHOS_SECTOR_SIZE);
    return 0;
}

int ata_write(const struct ata_device* dev, uint32_t lba, uint8_t count, const void* buf)
{
    ata_writes++;
    memcpy(sector_at(dev, lba), buf, (size_t)count * PEACHOS_SECTOR_SIZE);
    return 0;
}

const char* ata_position_name(uint8_t position)
{
    return "?";
}

/* Nenhum sistema de arquivos: só a camada de disco está em teste. */
struct filesystem* fs_resolve(struct disk* disk)
{
    return NULL;
}

TEST(numbered_in_detection_order)
{
    disk_search_and_init();
    CHECK_EQ(disk_count(), 2);
    CHECK_EQ(disk_get(0)->id, 0);
    CHECK_EQ(disk_get(0)->sectors, 100);
    CHECK_EQ(disk_get(1)->id, 1);
    CHECK_EQ(disk_get(1)->ata->position, 3);   /* o 1:/ é o secundário escravo */
    CHECK_STR(disk_get(1)->ata->model, "FALSO B");
    CHECK(disk_get(2) == NULL);
    CHECK(disk_get(-1) == NULL);
}

/* O setor 7 de um disco não é o setor 7 do outro. */
TEST(cache_keeps_disks_apart)
{
    uint8_t buf[PEACHOS_SECTOR_SIZE];
    memset(data[0][7], 'A', PEACHOS_SECTOR_SIZE);
    memset(data[1][7], 'B', PEACHOS_SECTOR_SIZE);
    ata_reads = 0;

    CHECK_EQ(disk_read_block(disk_get(0), 7, 1, buf), 0);
    CHECK_EQ(buf[0], 'A');
    CHECK_EQ(disk_read_block(disk_get(1), 7, 1, buf), 0);
    CHECK_EQ(buf[0], 'B');
    CHECK_EQ(ata_reads, 2);

    CHECK_EQ(disk_read_block(disk_get(0), 7, 1, buf), 0);   /* agora do cache */
    CHECK_EQ(buf[0], 'A');
    CHECK_EQ(ata_reads, 2);
}

/* Write-through: o disco recebe na hora, e a leitura seguinte vem do cache. */
TEST(write_through)
{
    uint8_t buf[2 * PEACHOS_SECTOR_SIZE];
    memset(buf, 'C', sizeof(buf));
    ata_reads = ata_writes = 0;
    CHECK_EQ(disk_write_block(disk_get(1), 20, 2, buf), 0);
    CHECK_EQ(ata_writes, 1);
    CHECK_EQ(data[1][20][0], 'C');
    CHECK_EQ(data[1][21][511], 'C');

    memset(buf, 0, sizeof(buf));
    CHECK_EQ(disk_read_block(disk_get(1), 20, 2, buf), 0);
    CHECK_EQ(buf[0], 'C');
    CHECK_EQ(ata_reads, 0);
}

/* Nada fora do disco chega ao driver, nem por estouro de 32 bits. */
TEST(refuses_outside_the_disk)
{
    uint8_t buf[2 * PEACHOS_SECTOR_SIZE];
    struct disk* small = disk_get(1);   /* 50 setores */
    ata_reads = ata_writes = 0;

    CHECK_EQ(disk_read_block(small, 49, 1, buf), 0);   /* o último setor */
    CHECK_EQ(disk_read_block(small, 50, 1, buf), -EIO);
    CHECK_EQ(disk_read_block(small, 49, 2, buf), -EIO);
    CHECK_EQ(disk_read_block(small, 0xFFFFFFFFu, 2, buf), -EIO);
    CHECK_EQ(disk_write_block(small, 50, 1, buf), -EIO);
    CHECK_EQ(disk_write_block(small, 0xFFFFFFF0u, 0x20, buf), -EIO);

    struct disk stranger = *small;   /* não é da tabela */
    CHECK_EQ(disk_read_block(&stranger, 0, 1, buf), -EIO);
    CHECK_EQ(ata_reads, 1);   /* só a leitura válida */
    CHECK_EQ(ata_writes, 0);
}

int main(void)
{
    RUN(numbered_in_detection_order);
    RUN(cache_keeps_disks_apart);
    RUN(write_through);
    RUN(refuses_outside_the_disk);
    return test_summary("disk");
}
