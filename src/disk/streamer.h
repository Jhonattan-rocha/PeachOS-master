#ifndef PEACHOS_DISK_STREAMER_H
#define PEACHOS_DISK_STREAMER_H

/**
 * @file streamer.h
 * @brief Leitura/escrita de bytes em posições arbitrárias de um disco.
 *
 * Traduz "N bytes a partir da posição P" em leituras/escritas de setores
 * inteiros, fazendo read-modify-write quando a escrita cobre só parte de um
 * setor.
 */

#include <stdint.h>
#include "disk/disk.h"

struct disk_stream
{
    uint32_t pos;          /**< posição atual em bytes desde o início do disco */
    struct disk* disk;
};

/** Cria um stream para o disco @p disk_id. Devolve NULL em erro. */
struct disk_stream* diskstreamer_new(int disk_id);

/** Posiciona o stream no byte @p pos. */
int diskstreamer_seek(struct disk_stream* stream, uint32_t pos);

/** Lê @p total bytes para @p out e avança a posição. 0 ou erro negativo. */
int diskstreamer_read(struct disk_stream* stream, void* out, uint32_t total);

/** Escreve @p total bytes de @p in e avança a posição. 0 ou erro negativo. */
int diskstreamer_write(struct disk_stream* stream, const void* in, uint32_t total);

/** Libera o stream. */
void diskstreamer_close(struct disk_stream* stream);

#endif
