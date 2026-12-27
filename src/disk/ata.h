#ifndef PEACHOS_ATA_H
#define PEACHOS_ATA_H

/**
 * @file ata.h
 * @brief Discos ATA (IDE) em modo PIO, endereçamento LBA28.
 *
 * Um PC tem dois canais IDE, e cada canal aceita dois discos:
 *
 *   posição  canal        portas          disco    -drive do QEMU
 *     0      primário     0x1F0 / 0x3F6   mestre   index=0
 *     1      primário     0x1F0 / 0x3F6   escravo  index=1
 *     2      secundário   0x170 / 0x376   mestre   index=2 (o CD-ROM padrão)
 *     3      secundário   0x170 / 0x376   escravo  index=3
 *
 * PIO = "programmed I/O": a CPU copia cada palavra de 16 bits pela porta de
 * dados. É o modo mais simples (sem DMA e sem interrupções: o kernel espera
 * o disco lendo o registrador de status).
 */

#include <stdint.h>

#define ATA_POSITIONS 4

struct ata_device
{
    uint16_t io;          /* base dos registradores: 0x1F0 ou 0x170          */
    uint16_t control;     /* registrador de controle: 0x3F6 ou 0x376         */
    uint8_t slave;        /* 0 mestre, 1 escravo                             */
    uint8_t position;     /* 0–3, como na tabela acima                       */
    uint32_t sectors;     /* capacidade endereçável (LBA28: até 128 GiB)     */
    char model[41];       /* o que o disco diz ser, ex.: "QEMU HARDDISK"     */
};

/**
 * Procura discos nas 4 posições, nesta ordem, com o comando IDENTIFY.
 * Preenche @p out com os encontrados e devolve quantos são. CD-ROMs (ATAPI)
 * e posições vazias são pulados.
 */
int ata_detect(struct ata_device out[ATA_POSITIONS]);

/** Lê @p count setores (1–255) a partir de @p lba. 0 ou -EIO. */
int ata_read(const struct ata_device* dev, uint32_t lba, uint8_t count, void* buf);

/** Escreve @p count setores (1–255) e esvazia o cache interno do disco. */
int ata_write(const struct ata_device* dev, uint32_t lba, uint8_t count, const void* buf);

/** "primario, mestre", "secundario, escravo"... */
const char* ata_position_name(uint8_t position);

#endif
