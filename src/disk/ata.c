#include "disk/ata.h"
#include "io/io.h"
#include "config.h"
#include "status.h"
#include "lib/string.h"

/* Registradores, a partir da base do canal (0x1F0 ou 0x170). */
#define REG_DATA      0
#define REG_ERROR     1
#define REG_COUNT     2
#define REG_LBA_LOW   3
#define REG_LBA_MID   4
#define REG_LBA_HIGH  5
#define REG_DRIVE     6
#define REG_STATUS    7   /* leitura */
#define REG_COMMAND   7   /* escrita */

#define ATA_CMD_READ_SECTORS  0x20
#define ATA_CMD_WRITE_SECTORS 0x30
#define ATA_CMD_CACHE_FLUSH   0xE7
#define ATA_CMD_IDENTIFY      0xEC

#define ATA_SR_BSY  0x80   /* ocupado: os outros bits não valem nada   */
#define ATA_SR_DF   0x20   /* falha do dispositivo                     */
#define ATA_SR_DRQ  0x08   /* o disco quer transferir dados agora      */
#define ATA_SR_ERR  0x01   /* erro: detalhes em REG_ERROR              */

#define ATA_CONTROL_NIEN 0x02   /* o disco não gera IRQ: usamos polling */

#define ATA_TIMEOUT 10000000

/* Words do bloco de 512 bytes devolvido pelo IDENTIFY (especificação ATA). */
#define ID_CAPABILITIES   49   /* bit 9: suporta LBA                     */
#define ID_MODEL          27   /* 20 words = 40 caracteres               */
#define ID_LBA28_SECTORS  60   /* 2 words: total de setores em LBA28     */

static const struct
{
    uint16_t io;
    uint16_t control;
} channels[2] = {
    { 0x1F0, 0x3F6 },   /* primário   */
    { 0x170, 0x376 },   /* secundário */
};

static inline uint8_t reg_read(const struct ata_device* dev, uint16_t reg)
{
    return insb((uint16_t)(dev->io + reg));
}

static inline void reg_write(const struct ata_device* dev, uint16_t reg, uint8_t value)
{
    outb((uint16_t)(dev->io + reg), value);
}

/* Ler o status 4 vezes dá ~400 ns, o tempo que o disco precisa depois de
 * trocar de drive ou receber um comando para o status ficar válido. */
static void delay_400ns(const struct ata_device* dev)
{
    for (int i = 0; i < 4; i++)
    {
        reg_read(dev, REG_STATUS);
    }
}

static int wait_not_busy(const struct ata_device* dev)
{
    for (int i = 0; i < ATA_TIMEOUT; i++)
    {
        uint8_t status = reg_read(dev, REG_STATUS);
        if (!(status & ATA_SR_BSY))
        {
            return (status & (ATA_SR_ERR | ATA_SR_DF)) ? -EIO : PEACHOS_ALL_OK;
        }
    }
    return -EIO;
}

/* Espera o disco pedir/entregar dados (DRQ), ou acusar erro. */
static int wait_drq(const struct ata_device* dev)
{
    for (int i = 0; i < ATA_TIMEOUT; i++)
    {
        uint8_t status = reg_read(dev, REG_STATUS);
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

/* ---- Detecção --------------------------------------------------------- */

/* O IDENTIFY devolve o texto com os 2 bytes de cada word trocados
 * ("EQUM" para "QEMU") e completado com espaços. */
static void copy_model(char out[41], const uint16_t* id)
{
    for (int i = 0; i < 20; i++)
    {
        uint16_t word = id[ID_MODEL + i];
        out[2 * i] = (char)(word >> 8);
        out[2 * i + 1] = (char)(word & 0xFF);
    }
    out[40] = '\0';
    for (int i = 39; i >= 0 && (out[i] == ' ' || out[i] == '\0'); i--)
    {
        out[i] = '\0';
    }
}

static int identify(struct ata_device* dev)
{
    /* 0xFF: barramento "flutuando", não há controladora neste canal. */
    if (reg_read(dev, REG_STATUS) == 0xFF)
    {
        return -ENODEV;
    }

    reg_write(dev, REG_DRIVE, (uint8_t)(0xA0 | (dev->slave << 4)));
    delay_400ns(dev);
    reg_write(dev, REG_COUNT, 0);
    reg_write(dev, REG_LBA_LOW, 0);
    reg_write(dev, REG_LBA_MID, 0);
    reg_write(dev, REG_LBA_HIGH, 0);
    reg_write(dev, REG_COMMAND, ATA_CMD_IDENTIFY);
    delay_400ns(dev);

    if (reg_read(dev, REG_STATUS) == 0)
    {
        return -ENODEV;   /* ninguém nesta posição */
    }
    for (int i = 0; reg_read(dev, REG_STATUS) & ATA_SR_BSY; i++)
    {
        if (i == ATA_TIMEOUT)
        {
            return -EIO;
        }
    }

    /* Um disco ATA deixa LBA_MID/HIGH em zero. CD-ROMs (ATAPI: 0x14/0xEB)
     * e discos SATA em modo nativo (0x3C/0xC3) respondem com assinaturas e
     * abortam o comando: não são para este driver. */
    if (reg_read(dev, REG_LBA_MID) != 0 || reg_read(dev, REG_LBA_HIGH) != 0)
    {
        return -ENODEV;
    }
    if (wait_drq(dev) < 0)
    {
        return -ENODEV;
    }

    uint16_t id[256];
    insw_rep((uint16_t)(dev->io + REG_DATA), id, 256);

    if (!(id[ID_CAPABILITIES] & (1u << 9)))
    {
        return -ENODEV;   /* sem LBA: só CHS, de antes de 1994 */
    }
    dev->sectors = (uint32_t)id[ID_LBA28_SECTORS] | ((uint32_t)id[ID_LBA28_SECTORS + 1] << 16);
    copy_model(dev->model, id);
    return dev->sectors ? PEACHOS_ALL_OK : -ENODEV;
}

int ata_detect(struct ata_device out[ATA_POSITIONS])
{
    /* nIEN nos dois canais: nenhum disco gera IRQ (14/15). */
    for (int c = 0; c < 2; c++)
    {
        outb(channels[c].control, ATA_CONTROL_NIEN);
    }

    int found = 0;
    for (uint8_t position = 0; position < ATA_POSITIONS; position++)
    {
        struct ata_device dev;
        memset(&dev, 0, sizeof(dev));
        dev.io = channels[position / 2].io;
        dev.control = channels[position / 2].control;
        dev.slave = position % 2;
        dev.position = position;
        if (identify(&dev) == PEACHOS_ALL_OK)
        {
            out[found++] = dev;
        }
    }
    return found;
}

const char* ata_position_name(uint8_t position)
{
    static const char* const names[ATA_POSITIONS] = {
        "primario, mestre", "primario, escravo", "secundario, mestre", "secundario, escravo",
    };
    return position < ATA_POSITIONS ? names[position] : "?";
}

/* ---- Leitura e escrita ------------------------------------------------- */

static int issue(const struct ata_device* dev, uint32_t lba, uint8_t count, uint8_t command)
{
    int res = wait_not_busy(dev);
    if (res < 0)
    {
        return res;
    }

    /* 0xE0 = modo LBA; bit 4 escolhe mestre/escravo; bits 0–3 são os 4
     * bits mais altos do LBA de 28 bits. */
    reg_write(dev, REG_DRIVE, (uint8_t)(0xE0 | (dev->slave << 4) | ((lba >> 24) & 0x0F)));
    delay_400ns(dev);
    reg_write(dev, REG_COUNT, count);
    reg_write(dev, REG_LBA_LOW, (uint8_t)lba);
    reg_write(dev, REG_LBA_MID, (uint8_t)(lba >> 8));
    reg_write(dev, REG_LBA_HIGH, (uint8_t)(lba >> 16));
    reg_write(dev, REG_COMMAND, command);
    delay_400ns(dev);
    return PEACHOS_ALL_OK;
}

int ata_read(const struct ata_device* dev, uint32_t lba, uint8_t count, void* buf)
{
    int res = issue(dev, lba, count, ATA_CMD_READ_SECTORS);
    for (uint8_t s = 0; res == PEACHOS_ALL_OK && s < count; s++)
    {
        res = wait_drq(dev);
        if (res == PEACHOS_ALL_OK)
        {
            insw_rep((uint16_t)(dev->io + REG_DATA), (uint8_t*)buf + s * PEACHOS_SECTOR_SIZE,
                     PEACHOS_SECTOR_SIZE / 2);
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
int ata_write(const struct ata_device* dev, uint32_t lba, uint8_t count, const void* buf)
{
    int res = issue(dev, lba, count, ATA_CMD_WRITE_SECTORS);
    for (uint8_t s = 0; res == PEACHOS_ALL_OK && s < count; s++)
    {
        res = wait_drq(dev);
        if (res == PEACHOS_ALL_OK)
        {
            outsw_rep((uint16_t)(dev->io + REG_DATA), (const uint8_t*)buf + s * PEACHOS_SECTOR_SIZE,
                      PEACHOS_SECTOR_SIZE / 2);
        }
    }
    if (res == PEACHOS_ALL_OK)
    {
        res = wait_not_busy(dev);
    }
    if (res < 0)
    {
        return res;
    }

    /* Garante que os dados saíram do cache interno do disco. */
    reg_write(dev, REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    delay_400ns(dev);
    return wait_not_busy(dev);
}
