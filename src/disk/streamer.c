#include "disk/streamer.h"
#include "memory/heap/kheap.h"
#include "memory/memory.h"
#include "config.h"
#include "status.h"

/*
 * O disco só lê e escreve setores inteiros (512 bytes). O streamer oferece
 * uma visão de "fluxo de bytes": posição arbitrária, tamanho arbitrário.
 *
 * As versões originais eram recursivas (uma chamada por setor, cada uma com
 * um buffer de 512 bytes na pilha). Ler os 16 KiB do diretório raiz
 * empilhava 32 níveis e estourava a pilha do kernel, corrompendo a GDT que
 * fica logo abaixo dela no .bss (bug F11). Agora é um laço simples.
 */

struct disk_stream* diskstreamer_new(int disk_id)
{
    struct disk* disk = disk_get(disk_id);
    if (!disk)
    {
        return NULL;
    }

    struct disk_stream* streamer = kzalloc(sizeof(struct disk_stream));
    if (!streamer)
    {
        return NULL;
    }

    streamer->pos = 0;
    streamer->disk = disk;
    return streamer;
}

int diskstreamer_seek(struct disk_stream* stream, uint32_t pos)
{
    stream->pos = pos;
    return PEACHOS_ALL_OK;
}

int diskstreamer_read(struct disk_stream* stream, void* out, uint32_t total)
{
    uint8_t buf[PEACHOS_SECTOR_SIZE];
    uint8_t* dst = out;

    while (total > 0)
    {
        uint32_t sector = stream->pos / PEACHOS_SECTOR_SIZE;
        uint32_t offset = stream->pos % PEACHOS_SECTOR_SIZE;
        uint32_t chunk = PEACHOS_SECTOR_SIZE - offset;
        if (chunk > total)
        {
            chunk = total;
        }

        int res = disk_read_block(stream->disk, sector, 1, buf);
        if (res < 0)
        {
            return res;
        }

        memcpy(dst, buf + offset, chunk);
        dst += chunk;
        stream->pos += chunk;
        total -= chunk;
    }

    return PEACHOS_ALL_OK;
}

int diskstreamer_write(struct disk_stream* stream, const void* in, uint32_t total)
{
    uint8_t buf[PEACHOS_SECTOR_SIZE];
    const uint8_t* src = in;

    while (total > 0)
    {
        uint32_t sector = stream->pos / PEACHOS_SECTOR_SIZE;
        uint32_t offset = stream->pos % PEACHOS_SECTOR_SIZE;
        uint32_t chunk = PEACHOS_SECTOR_SIZE - offset;
        if (chunk > total)
        {
            chunk = total;
        }

        /* Escrita parcial do setor: lê o conteúdo atual para não perdê-lo. */
        if (chunk < PEACHOS_SECTOR_SIZE)
        {
            int res = disk_read_block(stream->disk, sector, 1, buf);
            if (res < 0)
            {
                return res;
            }
        }

        memcpy(buf + offset, src, chunk);

        int res = disk_write_block(stream->disk, sector, 1, buf);
        if (res < 0)
        {
            return res;
        }

        src += chunk;
        stream->pos += chunk;
        total -= chunk;
    }

    return PEACHOS_ALL_OK;
}

void diskstreamer_close(struct disk_stream* stream)
{
    kfree(stream);
}
