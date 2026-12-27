/* Disco 0 simulado: a imagem inteira em memória, lida/escrita de um arquivo. */

#include "tests/unit/stubs.h"
#include "disk/disk.h"
#include "fs/file.h"
#include "status.h"
#include "config.h"
#include "lib/string.h"
#include <stdio.h>
#include <stdlib.h>

static struct disk disk;
static unsigned char* image = NULL;
static size_t image_size = 0;

int disk_mock_load(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f)
    {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    image_size = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    image = realloc(image, image_size);
    size_t got = fread(image, 1, image_size, f);
    fclose(f);
    return got == image_size ? 0 : -1;
}

int disk_mock_save(const char* path)
{
    FILE* f = fopen(path, "wb");
    if (!f)
    {
        return -1;
    }
    size_t put = fwrite(image, 1, image_size, f);
    fclose(f);
    return put == image_size ? 0 : -1;
}

void disk_mock_unload(void)
{
    free(image);
    image = NULL;
    image_size = 0;
}

int disk_mock_mount_sectors(uint32_t sectors)
{
    memset(&disk, 0, sizeof(disk));
    disk.type = PEACHOS_DISK_TYPE_REAL;
    disk.sector_size = PEACHOS_SECTOR_SIZE;
    disk.id = 0;
    disk.sectors = sectors;
    disk.filesystem = fs_resolve(&disk);
    return disk.filesystem ? 0 : -1;
}

int disk_mock_mount(void)
{
    return disk_mock_mount_sectors((uint32_t)(image_size / PEACHOS_SECTOR_SIZE));
}

int disk_count(void)
{
    return 1;
}

struct disk* disk_get(int index)
{
    return index == 0 ? &disk : NULL;
}

static int in_range(uint32_t lba, uint32_t total)
{
    return (uint64_t)(lba + total) * PEACHOS_SECTOR_SIZE <= image_size;
}

int disk_read_block(struct disk* idisk, uint32_t lba, uint32_t total, void* buf)
{
    if (idisk != &disk || !in_range(lba, total))
    {
        return -EIO;
    }
    memcpy(buf, image + (size_t)lba * PEACHOS_SECTOR_SIZE, (size_t)total * PEACHOS_SECTOR_SIZE);
    return 0;
}

int disk_write_block(struct disk* idisk, uint32_t lba, uint32_t total, const void* buf)
{
    if (idisk != &disk || !in_range(lba, total))
    {
        return -EIO;
    }
    memcpy(image + (size_t)lba * PEACHOS_SECTOR_SIZE, buf, (size_t)total * PEACHOS_SECTOR_SIZE);
    return 0;
}
