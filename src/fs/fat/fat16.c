#include "fs/fat/fat16.h"
#include "disk/disk.h"
#include "drivers/rtc.h"
#include "memory/heap/kheap.h"
#include "kernel.h"
#include "console/console.h"
#include "status.h"
#include "config.h"
#include "lib/string.h"
#include "lib/ctype.h"
#include "lib/printf.h"
#include <stdbool.h>
#include <stdint.h>

/*
 * Reescrito do zero na revitalização. Princípios:
 *
 * 1. Dono explícito. Cada arquivo aberto é uma `struct fat_file` alocada
 *    pelo open e liberada pelo close. Nada devolve ponteiro para dentro do
 *    estado global (o original devolvia &fat_private->root_directory e o
 *    mkdir liberava, destruindo o fat_private — bug F01).
 * 2. Um diretório é identificado pelo primeiro cluster; 0 significa raiz.
 *    As entradas são lidas sob demanda (o cache de setores do disco torna
 *    isso barato), então não existe cópia em memória para ficar desatualizada.
 * 3. Toda escrita na FAT vai para TODAS as cópias.
 */

#define SECTOR_SIZE PEACHOS_SECTOR_SIZE

#define FAT_ENTRY_FREE     0x0000
#define FAT_ENTRY_BAD      0xFFF7
#define FAT_ENTRY_EOC_MIN  0xFFF8
#define FAT_ENTRY_EOC      0xFFFF

#define FAT_ATTR_READ_ONLY 0x01
#define FAT_ATTR_HIDDEN    0x02
#define FAT_ATTR_SYSTEM    0x04
#define FAT_ATTR_VOLUME_ID 0x08
#define FAT_ATTR_DIRECTORY 0x10
#define FAT_ATTR_ARCHIVE   0x20
#define FAT_ATTR_LFN       0x0F   /* entrada de nome longo (VFAT) */

#define DIRENT_END         0x00   /* esta e as seguintes estão livres */
#define DIRENT_DELETED     0xE5
#define DIRENT_KANJI_E5    0x05   /* nome que começa com o byte 0xE5 */

/* Byte "reservado" usado pelo Windows NT/Linux para nomes em minúsculas
 * sem precisar de entrada de nome longo. */
#define NT_LOWER_BASE      0x08
#define NT_LOWER_EXT       0x10

#define ROOT_CLUSTER       0      /* identificador da raiz */

struct fat_bpb
{
    uint8_t jmp[3];
    uint8_t oem[8];
    uint16_t bytes_per_sector;
    uint8_t sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t fat_copies;
    uint16_t root_dir_entries;
    uint16_t number_of_sectors;
    uint8_t media_type;
    uint16_t sectors_per_fat;
    uint16_t sectors_per_track;
    uint16_t number_of_heads;
    uint32_t hidden_sectors;
    uint32_t sectors_big;
    /* BPB estendido (DOS 4.0) */
    uint8_t drive_number;
    uint8_t win_nt_bit;
    uint8_t signature;
    uint32_t volume_id;
    uint8_t volume_label[11];
    uint8_t system_id[8];
} __attribute__((packed));

struct fat_dirent
{
    uint8_t name[11];             /* 8 + 3, maiúsculo, completado com espaços */
    uint8_t attr;
    uint8_t nt_flags;
    uint8_t ctime_tenth;
    uint16_t ctime;
    uint16_t cdate;
    uint16_t adate;
    uint16_t cluster_high;        /* sempre 0 no FAT16 */
    uint16_t mtime;
    uint16_t mdate;
    uint16_t cluster_low;
    uint32_t size;
} __attribute__((packed));

_Static_assert(sizeof(struct fat_dirent) == 32, "entrada de diretório FAT tem 32 bytes");
_Static_assert(sizeof(struct fat_bpb) == 62, "BPB FAT16 tem 62 bytes");

/* Estado do volume, guardado em disk->fs_private. */
struct fat_private
{
    struct disk* disk;
    struct fat_bpb bpb;
    uint32_t fat_start;            /* primeiro setor da FAT #1            */
    uint32_t fat_sectors;          /* setores de cada FAT                 */
    uint32_t fat_copies;
    uint32_t root_start;           /* primeiro setor do diretório raiz    */
    uint32_t root_entries;
    uint32_t data_start;           /* primeiro setor do cluster 2         */
    uint32_t sectors_per_cluster;
    uint32_t cluster_bytes;
    uint32_t cluster_count;        /* clusters válidos: 2 .. cluster_count+1 */
    uint32_t free_hint;            /* onde começar a procurar cluster livre */

    /* Arquivos abertos neste volume: unlink de arquivo aberto é recusado e
     * rename atualiza a posição da entrada deles. */
    struct fat_file* open_files;
};

/* Um arquivo ou diretório aberto. */
struct fat_file
{
    struct fat_private* fat;
    FILE_MODE mode;
    bool is_dir;
    uint32_t first_cluster;
    uint32_t size;
    uint32_t pos;
    uint8_t attr;
    uint16_t mdate;
    uint16_t mtime;

    /* Onde está a entrada deste arquivo (para atualizar tamanho/cluster). */
    bool has_entry;
    uint32_t entry_dir;
    uint32_t entry_index;

    /* Cache da última posição: leitura sequencial não refaz a cadeia toda. */
    uint32_t cursor_index;         /* índice do cluster na cadeia */
    uint32_t cursor_cluster;       /* 0 = cache vazio             */

    uint32_t dir_index;            /* próxima entrada do readdir  */

    struct fat_file* next_open;    /* lista fat_private->open_files */
};

/* Um item resolvido a partir de um caminho. */
struct fat_node
{
    struct fat_dirent entry;
    bool is_root;
    uint32_t parent;               /* diretório que contém a entrada */
    uint32_t index;                /* posição da entrada 8.3 nele    */
    uint32_t first_index;          /* primeira entrada LFN (ou index) */
};

/* ===========================================================================
 * E/S em bytes e acesso à FAT
 * ======================================================================== */

static int fat_io(struct fat_private* fat, uint32_t pos, void* buf, uint32_t n, bool write)
{
    uint8_t sector[SECTOR_SIZE];
    uint8_t* p = buf;

    while (n > 0)
    {
        uint32_t lba = pos / SECTOR_SIZE;
        uint32_t off = pos % SECTOR_SIZE;
        uint32_t chunk = SECTOR_SIZE - off;
        if (chunk > n)
        {
            chunk = n;
        }

        int res;
        if (!write && off == 0 && n >= SECTOR_SIZE)
        {
            /* Atalho: setores inteiros vão direto para o buffer de destino. */
            uint32_t whole = n / SECTOR_SIZE;
            res = disk_read_block(fat->disk, lba, whole, p);
            chunk = whole * SECTOR_SIZE;
        }
        else if (write && off == 0 && chunk == SECTOR_SIZE)
        {
            res = disk_write_block(fat->disk, lba, 1, p);
        }
        else
        {
            res = disk_read_block(fat->disk, lba, 1, sector);
            if (res == PEACHOS_ALL_OK)
            {
                if (write)
                {
                    memcpy(sector + off, p, chunk);
                    res = disk_write_block(fat->disk, lba, 1, sector);
                }
                else
                {
                    memcpy(p, sector + off, chunk);
                }
            }
        }

        if (res < 0)
        {
            return res;
        }
        p += chunk;
        pos += chunk;
        n -= chunk;
    }
    return PEACHOS_ALL_OK;
}

static inline uint32_t fat_cluster_to_sector(struct fat_private* fat, uint32_t cluster)
{
    return fat->data_start + (cluster - 2) * fat->sectors_per_cluster;
}

static inline bool fat_cluster_valid(struct fat_private* fat, uint32_t cluster)
{
    return cluster >= 2 && cluster < fat->cluster_count + 2;
}

static inline bool fat_is_eoc(uint32_t value)
{
    return value >= FAT_ENTRY_EOC_MIN;
}

static int fat_get_entry(struct fat_private* fat, uint32_t cluster, uint32_t* value)
{
    uint16_t raw;
    int res = fat_io(fat, fat->fat_start * SECTOR_SIZE + cluster * 2, &raw, sizeof(raw), false);
    *value = raw;
    return res;
}

static int fat_set_entry(struct fat_private* fat, uint32_t cluster, uint16_t value)
{
    for (uint32_t copy = 0; copy < fat->fat_copies; copy++)
    {
        uint32_t pos = (fat->fat_start + copy * fat->fat_sectors) * SECTOR_SIZE + cluster * 2;
        int res = fat_io(fat, pos, &value, sizeof(value), true);
        if (res < 0)
        {
            return res;
        }
    }
    return PEACHOS_ALL_OK;
}

/* Próximo cluster da cadeia: 0 = fim, negativo = cadeia corrompida. */
static int fat_next_cluster(struct fat_private* fat, uint32_t cluster, uint32_t* next)
{
    uint32_t value;
    int res = fat_get_entry(fat, cluster, &value);
    if (res < 0)
    {
        return res;
    }
    if (fat_is_eoc(value))
    {
        *next = 0;
        return PEACHOS_ALL_OK;
    }
    if (!fat_cluster_valid(fat, value))
    {
        return -EIO;   /* livre, defeituoso ou fora do volume no meio de uma cadeia */
    }
    *next = value;
    return PEACHOS_ALL_OK;
}

static int fat_zero_cluster(struct fat_private* fat, uint32_t cluster)
{
    static const uint8_t zeros[SECTOR_SIZE];
    uint32_t sector = fat_cluster_to_sector(fat, cluster);
    for (uint32_t i = 0; i < fat->sectors_per_cluster; i++)
    {
        int res = disk_write_block(fat->disk, sector + i, 1, zeros);
        if (res < 0)
        {
            return res;
        }
    }
    return PEACHOS_ALL_OK;
}

/*
 * Aloca um cluster livre, marca como fim de cadeia e (se `prev` != 0) o
 * encadeia depois de `prev`. O cluster novo é zerado — essencial para
 * diretórios (o original deixava lixo de arquivos antigos; F08).
 */
static int fat_alloc_cluster(struct fat_private* fat, uint32_t prev, uint32_t* out)
{
    for (uint32_t tried = 0; tried < fat->cluster_count; tried++)
    {
        uint32_t cluster = fat->free_hint;
        fat->free_hint = fat_cluster_valid(fat, cluster + 1) ? cluster + 1 : 2;

        uint32_t value;
        int res = fat_get_entry(fat, cluster, &value);
        if (res < 0)
        {
            return res;
        }
        if (value != FAT_ENTRY_FREE)
        {
            continue;
        }

        res = fat_set_entry(fat, cluster, FAT_ENTRY_EOC);
        if (res == PEACHOS_ALL_OK)
        {
            res = fat_zero_cluster(fat, cluster);
        }
        if (res == PEACHOS_ALL_OK && prev)
        {
            res = fat_set_entry(fat, prev, (uint16_t)cluster);
        }
        if (res < 0)
        {
            return res;
        }
        *out = cluster;
        return PEACHOS_ALL_OK;
    }
    return -ENOSPC;
}

static int fat_free_chain(struct fat_private* fat, uint32_t cluster)
{
    for (uint32_t steps = 0; cluster && steps <= fat->cluster_count; steps++)
    {
        if (!fat_cluster_valid(fat, cluster))
        {
            return -EIO;
        }
        uint32_t next;
        int res = fat_next_cluster(fat, cluster, &next);
        if (res < 0)
        {
            return res;
        }
        res = fat_set_entry(fat, cluster, FAT_ENTRY_FREE);
        if (res < 0)
        {
            return res;
        }
        cluster = next;
    }
    return PEACHOS_ALL_OK;
}

/* ===========================================================================
 * Nomes: 8.3 e nomes longos (VFAT)
 *
 * Todo arquivo tem uma entrada 8.3 ("ARQUIV~1.TXT"). Um nome que não cabe
 * nela ("Arquivo de teste.txt") ganha, LOGO ANTES da entrada 8.3, uma
 * sequência de entradas LFN com 13 caracteres UTF-16 cada, em ordem
 * decrescente:
 *
 *   [LFN 2|0x40] "o.txt"           ← a última parte vem primeiro
 *   [LFN 1]      "Arquivo de test"  (13 caracteres)
 *   [8.3]        ARQUIV~1 TXT      ← o arquivo de verdade
 *
 * Cada LFN guarda um checksum do nome 8.3; se não bater (por exemplo, um
 * sistema antigo renomeou só a entrada 8.3), o nome longo é ignorado.
 * Por dentro do PeachOS os nomes são UTF-8 (ABI v1).
 * ======================================================================== */

#define LFN_CHARS_PER_ENTRY 13
#define LFN_MAX_ENTRIES     20
#define LFN_MAX_CHARS       255
#define LFN_LAST_FLAG       0x40

/* Onde ficam os 13 caracteres UTF-16 dentro dos 32 bytes da entrada LFN. */
static const uint8_t lfn_char_offsets[LFN_CHARS_PER_ENTRY] = {
    1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
};
#define LFN_CHECKSUM_OFFSET 13
#define LFN_TYPE_OFFSET     12

/* Um nome pronto para gravar: a entrada 8.3 e, se preciso, o nome longo. */
struct fat_name
{
    uint8_t short_name[11];
    uint8_t nt_flags;
    bool needs_lfn;
    uint16_t lfn[LFN_MAX_CHARS + 1];
    int lfn_len;                       /* em unidades UTF-16 */
};

static bool fat_valid_short_char(unsigned char c)
{
    return pl_isalnum(c) || (c && strchr("!#$%&'()-@^_`{}~", c));
}

/* UTF-8 → um caractere (só o plano básico, até 3 bytes). -1 se inválido. */
static int32_t utf8_decode(const unsigned char** p)
{
    const unsigned char* s = *p;
    int32_t cp;
    int extra;
    if (s[0] < 0x80)
    {
        cp = s[0];
        extra = 0;
    }
    else if ((s[0] & 0xE0) == 0xC0)
    {
        cp = s[0] & 0x1F;
        extra = 1;
    }
    else if ((s[0] & 0xF0) == 0xE0)
    {
        cp = s[0] & 0x0F;
        extra = 2;
    }
    else
    {
        return -1;   /* 4 bytes (fora do plano básico) não é suportado */
    }
    for (int i = 1; i <= extra; i++)
    {
        if ((s[i] & 0xC0) != 0x80)
        {
            return -1;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    /* codificações "longas demais" e substitutos UTF-16 são inválidos */
    if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (cp >= 0xD800 && cp <= 0xDFFF))
    {
        return -1;
    }
    *p = s + 1 + extra;
    return cp;
}

/* UTF-16 (sem substitutos) → UTF-8. -1 se não couber ou for inválido. */
static int utf16_to_utf8(const uint16_t* in, int len, char* out, size_t size)
{
    size_t n = 0;
    for (int i = 0; i < len; i++)
    {
        uint16_t c = in[i];
        uint8_t bytes[3];
        int count;
        if (c >= 0xD800 && c <= 0xDFFF)
        {
            return -1;
        }
        if (c < 0x80)
        {
            bytes[0] = (uint8_t)c;
            count = 1;
        }
        else if (c < 0x800)
        {
            bytes[0] = (uint8_t)(0xC0 | (c >> 6));
            bytes[1] = (uint8_t)(0x80 | (c & 0x3F));
            count = 2;
        }
        else
        {
            bytes[0] = (uint8_t)(0xE0 | (c >> 12));
            bytes[1] = (uint8_t)(0x80 | ((c >> 6) & 0x3F));
            bytes[2] = (uint8_t)(0x80 | (c & 0x3F));
            count = 3;
        }
        if (n + (size_t)count + 1 > size)
        {
            return -1;
        }
        memcpy(out + n, bytes, (size_t)count);
        n += (size_t)count;
    }
    out[n] = '\0';
    return (int)n;
}

/*
 * Regras de um nome (as do Windows): 1–255 caracteres, até 255 bytes em
 * UTF-8, sem caracteres de controle nem  " * / : < > ? \ |, e sem terminar
 * em ponto ou espaço. Preenche o nome em UTF-16.
 */
static int fat_parse_long_name(const char* str, struct fat_name* out)
{
    size_t bytes = strlen(str);
    if (bytes == 0 || bytes >= PEACHOS_MAX_NAME || strcmp(str, ".") == 0 || strcmp(str, "..") == 0 ||
        str[bytes - 1] == '.' || str[bytes - 1] == ' ')
    {
        return -EBADPATH;
    }

    const unsigned char* p = (const unsigned char*)str;
    out->lfn_len = 0;
    while (*p)
    {
        int32_t cp = utf8_decode(&p);
        if (cp < 0x20 || cp == 0x7F || (cp < 0x80 && strchr("\"*/:<>?\\|", (int)cp)) ||
            out->lfn_len >= LFN_MAX_CHARS)
        {
            return -EBADPATH;
        }
        out->lfn[out->lfn_len++] = (uint16_t)cp;
    }
    out->lfn[out->lfn_len] = 0;
    return PEACHOS_ALL_OK;
}

/*
 * O nome cabe EXATAMENTE em 8.3? Cabe quando base ≤ 8 e extensão ≤ 3, com
 * caracteres permitidos e cada parte toda maiúscula ou toda minúscula (as
 * flags do NT registram minúsculas). Devolve true e preenche a entrada 8.3.
 * Caso contrário ("Notas.txt", "dados.json", "a b.txt"), precisa de LFN.
 */
static bool fat_fits_short(const char* str, uint8_t out[11], uint8_t* nt_flags)
{
    const char* dot = strrchr(str, '.');
    size_t base_len = dot ? (size_t)(dot - str) : strlen(str);
    size_t ext_len = dot ? strlen(dot + 1) : 0;

    if (base_len == 0 || base_len > 8 || ext_len > 3 || (dot && ext_len == 0))
    {
        return false;
    }

    memset(out, ' ', 11);
    *nt_flags = 0;
    bool upper[2] = { false, false }, lower[2] = { false, false };
    for (size_t i = 0; i < base_len + (dot ? 1 + ext_len : 0); i++)
    {
        if (dot && str + i == dot)
        {
            continue;
        }
        unsigned char c = (unsigned char)str[i];
        if (!fat_valid_short_char(c))
        {
            return false;
        }
        int part = (dot && str + i > dot) ? 1 : 0;
        upper[part] |= pl_isupper(c);
        lower[part] |= pl_islower(c);
        size_t at = part ? 8 + (size_t)(str + i - dot - 1) : i;
        out[at] = (uint8_t)pl_toupper(c);
    }
    if ((upper[0] && lower[0]) || (upper[1] && lower[1]))
    {
        return false;   /* caixa misturada só sobrevive num nome longo */
    }
    if (lower[0])
    {
        *nt_flags |= NT_LOWER_BASE;
    }
    if (lower[1])
    {
        *nt_flags |= NT_LOWER_EXT;
    }
    return true;
}

static void fat_name_to_string(const struct fat_dirent* e, char* out)
{
    size_t n = 0;
    for (int i = 0; i < 8 && e->name[i] != ' '; i++)
    {
        uint8_t c = (i == 0 && e->name[0] == DIRENT_KANJI_E5) ? 0xE5 : e->name[i];
        out[n++] = (char)((e->nt_flags & NT_LOWER_BASE) ? pl_tolower(c) : c);
    }
    if (e->name[8] != ' ')
    {
        out[n++] = '.';
        for (int i = 8; i < 11 && e->name[i] != ' '; i++)
        {
            out[n++] = (char)((e->nt_flags & NT_LOWER_EXT) ? pl_tolower(e->name[i]) : e->name[i]);
        }
    }
    out[n] = '\0';
}

static uint8_t fat_lfn_checksum(const uint8_t short_name[11])
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
    {
        sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + short_name[i]);
    }
    return sum;
}

static inline uint32_t fat_entry_cluster(const struct fat_dirent* e)
{
    return ((uint32_t)e->cluster_high << 16) | e->cluster_low;
}

/* Data: bits 15–9 ano desde 1980, 8–5 mês, 4–0 dia.
 * Hora: bits 15–11 hora, 10–5 minuto, 4–0 segundos/2. */
static void fat_datetime(const struct rtc_time* t, uint16_t* date, uint16_t* time)
{
    int year = t->year >= 1980 ? t->year - 1980 : 0;
    *date = (uint16_t)((year << 9) | (t->month << 5) | t->day);
    *time = (uint16_t)((t->hour << 11) | (t->minute << 5) | (t->second / 2));
}

static void fat_stamp(struct fat_dirent* e, bool created)
{
    struct rtc_time now;
    rtc_read(&now);
    uint16_t date, time;
    fat_datetime(&now, &date, &time);
    e->mdate = date;
    e->mtime = time;
    e->adate = date;
    if (created)
    {
        e->cdate = date;
        e->ctime = time;
    }
}

/* ===========================================================================
 * Diretórios
 * ======================================================================== */

/* Posição em bytes da entrada `index` do diretório; -ENOENT além do fim. */
static int fat_dir_entry_pos(struct fat_private* fat, uint32_t dir, uint32_t index, uint32_t* pos)
{
    if (dir == ROOT_CLUSTER)
    {
        if (index >= fat->root_entries)
        {
            return -ENOENT;
        }
        *pos = fat->root_start * SECTOR_SIZE + index * sizeof(struct fat_dirent);
        return PEACHOS_ALL_OK;
    }

    uint32_t per_cluster = fat->cluster_bytes / sizeof(struct fat_dirent);
    uint32_t cluster = dir;
    for (uint32_t i = 0; i < index / per_cluster; i++)
    {
        int res = fat_next_cluster(fat, cluster, &cluster);
        if (res < 0)
        {
            return res;
        }
        if (!cluster)
        {
            return -ENOENT;
        }
    }
    *pos = fat_cluster_to_sector(fat, cluster) * SECTOR_SIZE +
           (index % per_cluster) * sizeof(struct fat_dirent);
    return PEACHOS_ALL_OK;
}

static int fat_dir_read(struct fat_private* fat, uint32_t dir, uint32_t index, struct fat_dirent* out)
{
    uint32_t pos;
    int res = fat_dir_entry_pos(fat, dir, index, &pos);
    return res < 0 ? res : fat_io(fat, pos, out, sizeof(*out), false);
}

static int fat_dir_write(struct fat_private* fat, uint32_t dir, uint32_t index, const struct fat_dirent* in)
{
    uint32_t pos;
    int res = fat_dir_entry_pos(fat, dir, index, &pos);
    return res < 0 ? res : fat_io(fat, pos, (void*)in, sizeof(*in), true);
}

/* Uma entrada "de verdade" do diretório, já com o nome montado. */
struct fat_entry_info
{
    struct fat_dirent e;            /* a entrada 8.3                              */
    uint32_t index;                 /* posição da entrada 8.3                     */
    uint32_t first_index;           /* primeira LFN dela (== index se não tiver)  */
    bool has_long_name;
    char name[PEACHOS_MAX_NAME];    /* nome longo em UTF-8, ou o 8.3              */
};

typedef int (*fat_visit_fn)(const struct fat_entry_info* info, void* ctx);

/* Estado da montagem de um nome longo enquanto o diretório é percorrido. */
struct lfn_state
{
    uint16_t chars[LFN_MAX_ENTRIES * LFN_CHARS_PER_ENTRY + 1];
    int total;          /* nº de entradas LFN anunciado pela primeira (0 = nenhum) */
    int expected;       /* próxima ordem esperada; 0 = sequência completa          */
    uint8_t checksum;
    uint32_t first_index;
};

static void lfn_take(struct lfn_state* s, const struct fat_dirent* e, uint32_t index)
{
    const uint8_t* raw = (const uint8_t*)e;
    uint8_t order = raw[0];

    if (order & LFN_LAST_FLAG)
    {
        int count = order & 0x1F;
        if (count == 0 || count > LFN_MAX_ENTRIES)
        {
            s->total = 0;
            return;
        }
        s->total = count;
        s->expected = count;
        s->checksum = raw[LFN_CHECKSUM_OFFSET];
        s->first_index = index;
    }

    if (s->total == 0 || s->expected == 0 || (order & 0x1F) != s->expected ||
        raw[LFN_CHECKSUM_OFFSET] != s->checksum)
    {
        s->total = 0;   /* sequência quebrada: ignora o nome longo */
        return;
    }

    uint16_t* dst = &s->chars[(s->expected - 1) * LFN_CHARS_PER_ENTRY];
    for (int i = 0; i < LFN_CHARS_PER_ENTRY; i++)
    {
        dst[i] = (uint16_t)(raw[lfn_char_offsets[i]] | (raw[lfn_char_offsets[i] + 1] << 8));
    }
    s->expected--;
}

/* Fecha a montagem ao chegar na entrada 8.3. true = nome longo válido. */
static bool lfn_finish(struct lfn_state* s, const struct fat_dirent* e, char* name)
{
    bool ok = s->total > 0 && s->expected == 0 && fat_lfn_checksum(e->name) == s->checksum;
    if (ok)
    {
        int len = 0;
        int max = s->total * LFN_CHARS_PER_ENTRY;
        while (len < max && s->chars[len] != 0x0000)
        {
            len++;
        }
        ok = utf16_to_utf8(s->chars, len, name, PEACHOS_MAX_NAME) > 0;
    }
    s->total = 0;
    return ok;
}

/*
 * Percorre o diretório chamando visit() para cada entrada "de verdade",
 * com o nome longo já montado. Pula entradas apagadas, o rótulo do volume e
 * nomes longos órfãos (o original mostrava tudo isso no ls — F09).
 * Para quando visit() devolve != 0.
 */
static int fat_dir_foreach(struct fat_private* fat, uint32_t dir, fat_visit_fn visit, void* ctx)
{
    struct lfn_state lfn = { .total = 0 };
    struct fat_entry_info info;

    for (uint32_t index = 0;; index++)
    {
        int res = fat_dir_read(fat, dir, index, &info.e);
        if (res == -ENOENT)
        {
            return 0;
        }
        if (res < 0)
        {
            return res;
        }
        if (info.e.name[0] == DIRENT_END)
        {
            return 0;
        }
        if (info.e.name[0] == DIRENT_DELETED)
        {
            lfn.total = 0;
            continue;
        }
        if (info.e.attr == FAT_ATTR_LFN)
        {
            lfn_take(&lfn, &info.e, index);
            continue;
        }
        if (info.e.attr & FAT_ATTR_VOLUME_ID)
        {
            lfn.total = 0;
            continue;
        }

        info.index = index;
        info.first_index = lfn.first_index;
        info.has_long_name = lfn_finish(&lfn, &info.e, info.name);
        if (!info.has_long_name)
        {
            info.first_index = index;
            fat_name_to_string(&info.e, info.name);
        }

        res = visit(&info, ctx);
        if (res)
        {
            return res;
        }
    }
}

struct find_ctx
{
    const char* name;
    struct fat_node* out;
    uint32_t dir;
};

static int fat_find_visit(const struct fat_entry_info* info, void* ctx)
{
    struct find_ctx* f = ctx;
    bool match = istrcmp(info->name, f->name) == 0;
    if (!match && info->has_long_name)
    {
        char short_name[PEACHOS_MAX_NAME];
        fat_name_to_string(&info->e, short_name);   /* também acha pelo apelido 8.3 */
        match = istrcmp(short_name, f->name) == 0;
    }
    if (!match)
    {
        return 0;
    }
    f->out->entry = info->e;
    f->out->is_root = false;
    f->out->parent = f->dir;
    f->out->index = info->index;
    f->out->first_index = info->first_index;
    return 1;
}

/* Procura pelo nome longo ou pelo 8.3, sem diferenciar maiúsculas (ASCII). */
static int fat_find_in_dir(struct fat_private* fat, uint32_t dir, const char* name, struct fat_node* out)
{
    struct find_ctx ctx = { .name = name, .out = out, .dir = dir };
    int res = fat_dir_foreach(fat, dir, fat_find_visit, &ctx);
    if (res < 0)
    {
        return res;
    }
    return res == 1 ? PEACHOS_ALL_OK : -ENOENT;
}

static int fat_short_exists_visit(const struct fat_entry_info* info, void* ctx)
{
    return memcmp(info->e.name, ctx, 11) == 0;
}

static void fat_root_node(struct fat_node* out)
{
    memset(out, 0, sizeof(*out));
    out->is_root = true;
    out->entry.attr = FAT_ATTR_DIRECTORY;
}

static uint32_t fat_node_dir_cluster(const struct fat_node* node)
{
    return node->is_root ? ROOT_CLUSTER : fat_entry_cluster(&node->entry);
}

/* Segue o caminho a partir da raiz. path == NULL é a própria raiz. */
static int fat_resolve(struct fat_private* fat, struct path_part* path, struct fat_node* out)
{
    fat_root_node(out);
    for (struct path_part* part = path; part; part = part->next)
    {
        if (!(out->entry.attr & FAT_ATTR_DIRECTORY))
        {
            return -ENOTDIR;
        }
        int res = fat_find_in_dir(fat, fat_node_dir_cluster(out), part->part, out);
        if (res < 0)
        {
            return res;
        }
    }
    return PEACHOS_ALL_OK;
}

/* Resolve tudo menos o último componente, que é devolvido em *last. */
static int fat_resolve_parent(struct fat_private* fat, struct path_part* path,
                              uint32_t* parent_dir, const char** last)
{
    if (!path)
    {
        return -EEXIST;   /* a raiz sempre existe */
    }

    struct path_part* tail = path;
    while (tail->next)
    {
        tail = tail->next;
    }

    struct fat_node node;
    fat_root_node(&node);
    for (struct path_part* part = path; part != tail; part = part->next)
    {
        int res = fat_find_in_dir(fat, fat_node_dir_cluster(&node), part->part, &node);
        if (res < 0)
        {
            return res;
        }
        if (!(node.entry.attr & FAT_ATTR_DIRECTORY))
        {
            return -ENOTDIR;
        }
    }

    *parent_dir = fat_node_dir_cluster(&node);
    *last = tail->part;
    return PEACHOS_ALL_OK;
}

/*
 * Apelido 8.3 de um nome longo, no estilo do Windows: maiúsculas, sem
 * espaços nem pontos extras, caracteres não permitidos viram '_', até 6
 * letras + "~N" e a extensão. N sobe até não colidir no diretório.
 * "Arquivo de teste.txt" → "ARQUIV~1.TXT".
 */
static int fat_make_alias(struct fat_private* fat, uint32_t dir, const char* name, uint8_t out[11])
{
    while (*name == '.' || *name == ' ')
    {
        name++;   /* ".config" → "CONFIG~1" */
    }
    const char* dot = strrchr(name, '.');

    char base[9] = "";
    char ext[4] = "";
    size_t base_len = 0, ext_len = 0;
    for (const char* p = name; *p && (!dot || p < dot); p++)
    {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '.' || (c & 0xC0) == 0x80)
        {
            continue;   /* espaços, pontos e bytes de continuação UTF-8 somem */
        }
        if (base_len < 8)
        {
            base[base_len++] = fat_valid_short_char(c) ? (char)pl_toupper(c) : '_';
        }
    }
    for (const char* p = dot ? dot + 1 : ""; *p && ext_len < 3; p++)
    {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || (c & 0xC0) == 0x80)
        {
            continue;
        }
        ext[ext_len++] = fat_valid_short_char(c) ? (char)pl_toupper(c) : '_';
    }
    if (base_len == 0)
    {
        base[base_len++] = '_';
    }

    for (uint32_t n = 1; n < 1000000; n++)
    {
        char suffix[9];
        int suffix_len = snprintf(suffix, sizeof(suffix), "~%u", (unsigned)n);
        size_t keep = base_len < (size_t)(8 - suffix_len) ? base_len : (size_t)(8 - suffix_len);

        memset(out, ' ', 11);
        memcpy(out, base, keep);
        memcpy(out + keep, suffix, (size_t)suffix_len);
        memcpy(out + 8, ext, ext_len);

        int res = fat_dir_foreach(fat, dir, fat_short_exists_visit, out);
        if (res < 0)
        {
            return res;
        }
        if (res == 0)
        {
            return PEACHOS_ALL_OK;
        }
    }
    return -EEXIST;
}

/*
 * Monta as entradas a gravar para `name`: só a 8.3, ou as LFN + a 8.3.
 * `proto` traz atributos, cluster, tamanho e datas. Devolve a quantidade.
 */
static int fat_build_entries(struct fat_private* fat, uint32_t dir, const char* name,
                             const struct fat_dirent* proto, struct fat_dirent* out)
{
    static struct fat_name parsed;   /* 520 bytes: fora da pilha do kernel */
    int res = fat_parse_long_name(name, &parsed);
    if (res < 0)
    {
        return res;
    }

    struct fat_dirent entry = *proto;
    parsed.needs_lfn = !fat_fits_short(name, entry.name, &entry.nt_flags);
    if (!parsed.needs_lfn)
    {
        out[0] = entry;
        return 1;
    }

    res = fat_make_alias(fat, dir, name, entry.name);
    if (res < 0)
    {
        return res;
    }
    entry.nt_flags = 0;

    int count = (parsed.lfn_len + LFN_CHARS_PER_ENTRY - 1) / LFN_CHARS_PER_ENTRY;
    uint8_t checksum = fat_lfn_checksum(entry.name);
    for (int i = 0; i < count; i++)
    {
        int order = count - i;   /* a primeira gravada é a última parte do nome */
        uint8_t* raw = (uint8_t*)&out[i];
        memset(raw, 0, sizeof(struct fat_dirent));
        raw[0] = (uint8_t)(order | (i == 0 ? LFN_LAST_FLAG : 0));
        raw[11] = FAT_ATTR_LFN;
        raw[LFN_TYPE_OFFSET] = 0;
        raw[LFN_CHECKSUM_OFFSET] = checksum;
        for (int k = 0; k < LFN_CHARS_PER_ENTRY; k++)
        {
            int at = (order - 1) * LFN_CHARS_PER_ENTRY + k;
            /* depois do fim do nome: um 0x0000 e o resto 0xFFFF */
            uint16_t c = at < parsed.lfn_len ? parsed.lfn[at] : (at == parsed.lfn_len ? 0x0000 : 0xFFFF);
            raw[lfn_char_offsets[k]] = (uint8_t)(c & 0xFF);
            raw[lfn_char_offsets[k] + 1] = (uint8_t)(c >> 8);
        }
    }
    out[count] = entry;
    return count + 1;
}

/*
 * Grava `count` entradas CONSECUTIVAS no diretório (as LFN precisam ficar
 * coladas na 8.3). Usa um trecho livre (apagadas ou depois do fim); um
 * subdiretório cresce ganhando clusters, a raiz não (-ENOSPC).
 * *last_index recebe a posição da última (a 8.3).
 */
static int fat_dir_add_run(struct fat_private* fat, uint32_t dir, const struct fat_dirent* entries,
                           uint32_t count, uint32_t* last_index)
{
    struct fat_dirent cur;
    uint32_t run_start = 0, run_len = 0;
    bool past_end = false;
    uint32_t index = 0;

    for (;; index++)
    {
        int res = past_end ? PEACHOS_ALL_OK : fat_dir_read(fat, dir, index, &cur);
        if (res == -ENOENT)
        {
            break;
        }
        if (res < 0)
        {
            return res;
        }
        if (!past_end && cur.name[0] == DIRENT_END)
        {
            past_end = true;   /* daqui em diante tudo está livre */
        }
        if (past_end)
        {
            /* confere se o índice ainda existe no espaço já alocado */
            uint32_t pos;
            res = fat_dir_entry_pos(fat, dir, index, &pos);
            if (res == -ENOENT)
            {
                break;
            }
            if (res < 0)
            {
                return res;
            }
        }

        if (past_end || cur.name[0] == DIRENT_DELETED)
        {
            if (run_len == 0)
            {
                run_start = index;
            }
            if (++run_len == count)
            {
                goto write;
            }
        }
        else
        {
            run_len = 0;
        }
    }

    /* Sem espaço contíguo suficiente: só um subdiretório pode crescer. */
    if (dir == ROOT_CLUSTER)
    {
        return -ENOSPC;
    }
    if (run_len == 0)
    {
        run_start = index;
    }
    while (run_len < count)
    {
        uint32_t last = dir;
        for (uint32_t next = dir; next;)
        {
            last = next;
            int res = fat_next_cluster(fat, last, &next);
            if (res < 0)
            {
                return res;
            }
        }
        uint32_t fresh;
        int res = fat_alloc_cluster(fat, last, &fresh);
        if (res < 0)
        {
            return res;
        }
        run_len += fat->cluster_bytes / sizeof(struct fat_dirent);
    }

write:
    for (uint32_t i = 0; i < count; i++)
    {
        int res = fat_dir_write(fat, dir, run_start + i, &entries[i]);
        if (res < 0)
        {
            return res;
        }
    }
    *last_index = run_start + count - 1;
    return PEACHOS_ALL_OK;
}

static int fat_new_entry(struct fat_private* fat, uint32_t dir, const char* name, uint8_t attr,
                         uint32_t cluster, struct fat_node* out)
{
    struct fat_node existing;
    int res = fat_find_in_dir(fat, dir, name, &existing);
    if (res == PEACHOS_ALL_OK)
    {
        return -EEXIST;   /* o original aceitava nomes duplicados (F08) */
    }
    if (res != -ENOENT)
    {
        return res;
    }

    struct fat_dirent proto;
    memset(&proto, 0, sizeof(proto));
    proto.attr = attr;
    proto.cluster_low = (uint16_t)cluster;
    fat_stamp(&proto, true);

    static struct fat_dirent entries[LFN_MAX_ENTRIES + 1];
    int count = fat_build_entries(fat, dir, name, &proto, entries);
    if (count < 0)
    {
        return count;
    }

    uint32_t index;
    res = fat_dir_add_run(fat, dir, entries, (uint32_t)count, &index);
    if (res < 0)
    {
        return res;
    }

    out->entry = entries[count - 1];
    out->is_root = false;
    out->parent = dir;
    out->index = index;
    out->first_index = index + 1 - (uint32_t)count;
    return PEACHOS_ALL_OK;
}

/* Apaga a entrada 8.3 e as LFN dela (o trecho [first_index, index]). */
static int fat_delete_entry(struct fat_private* fat, uint32_t dir, uint32_t first_index, uint32_t index)
{
    for (uint32_t i = first_index; i <= index; i++)
    {
        struct fat_dirent e;
        int res = fat_dir_read(fat, dir, i, &e);
        if (res == PEACHOS_ALL_OK)
        {
            e.name[0] = DIRENT_DELETED;
            res = fat_dir_write(fat, dir, i, &e);
        }
        if (res < 0)
        {
            return res;
        }
    }
    return PEACHOS_ALL_OK;
}

static struct fat_file* fat_find_open(struct fat_private* fat, uint32_t dir, uint32_t index)
{
    for (struct fat_file* f = fat->open_files; f; f = f->next_open)
    {
        if (f->has_entry && f->entry_dir == dir && f->entry_index == index)
        {
            return f;
        }
    }
    return NULL;
}

/* ===========================================================================
 * Operações da VFS
 * ======================================================================== */

static int fat16_resolve(struct disk* disk);
static void* fat16_open(struct disk* disk, struct path_part* path, FILE_MODE mode);
static int fat16_read(struct disk* disk, void* private, void* out, uint32_t size);
static int fat16_write(struct disk* disk, void* private, const void* in, uint32_t size);
static int fat16_seek(void* private, int32_t offset, FILE_SEEK_MODE seek_mode);
static int fat16_stat(struct disk* disk, void* private, struct peachos_stat* stat);
static int fat16_readdir(struct disk* disk, void* private, struct peachos_dirent* out);
static int fat16_close(void* private);
static int fat16_mkdir(struct disk* disk, struct path_part* path);
static int fat16_unlink(struct disk* disk, struct path_part* path);
static int fat16_rename(struct disk* disk, struct path_part* from, struct path_part* to);

static struct filesystem fat16_fs = {
    .resolve = fat16_resolve,
    .open = fat16_open,
    .read = fat16_read,
    .write = fat16_write,
    .seek = fat16_seek,
    .stat = fat16_stat,
    .readdir = fat16_readdir,
    .close = fat16_close,
    .mkdir = fat16_mkdir,
    .unlink = fat16_unlink,
    .rename = fat16_rename,
    .name = "FAT16",
};

struct filesystem* fat16_init(void)
{
    return &fat16_fs;
}

/* Rótulo do BPB estendido (só existe com a assinatura 0x29), sem os
 * espaços do fim. "NO NAME" é o que o formatador grava quando não há. */
static void fat_volume_label(const struct fat_bpb* bpb, char out[12])
{
    out[0] = '\0';
    if (bpb->signature != 0x29)
    {
        return;
    }
    memcpy(out, bpb->volume_label, 11);
    out[11] = '\0';
    for (int i = 10; i >= 0 && out[i] == ' '; i--)
    {
        out[i] = '\0';
    }
    if (strcmp(out, "NO NAME") == 0)
    {
        out[0] = '\0';
    }
}

static int fat16_resolve(struct disk* disk)
{
    struct fat_private* fat = kzalloc(sizeof(struct fat_private));
    if (!fat)
    {
        return -ENOMEM;
    }
    fat->disk = disk;

    uint8_t sector[SECTOR_SIZE];
    int res = disk_read_block(disk, 0, 1, sector);
    if (res < 0)
    {
        kfree(fat);
        return res;
    }
    memcpy(&fat->bpb, sector, sizeof(fat->bpb));

    struct fat_bpb* bpb = &fat->bpb;
    uint32_t total = bpb->number_of_sectors ? bpb->number_of_sectors : bpb->sectors_big;
    if (bpb->bytes_per_sector != SECTOR_SIZE || bpb->sectors_per_cluster == 0 ||
        bpb->fat_copies == 0 || bpb->sectors_per_fat == 0 || total == 0)
    {
        kfree(fat);
        return -EFSNOTUS;
    }

    /* Um volume que diz ter mais setores do que o disco (imagem truncada,
     * BPB corrompido) acabaria lendo e gravando fora do disco. */
    if (total > disk->sectors)
    {
        kprintf("  [fat16] disco %d: o volume diz ter %u setores, mas o disco tem %u\n",
                disk->id, (unsigned)total, (unsigned)disk->sectors);
        kfree(fat);
        return -EFSNOTUS;
    }

    fat->fat_start = bpb->reserved_sectors;
    fat->fat_sectors = bpb->sectors_per_fat;
    fat->fat_copies = bpb->fat_copies;
    fat->root_start = fat->fat_start + fat->fat_copies * fat->fat_sectors;
    fat->root_entries = bpb->root_dir_entries;
    uint32_t root_sectors = (fat->root_entries * sizeof(struct fat_dirent) + SECTOR_SIZE - 1) / SECTOR_SIZE;
    fat->data_start = fat->root_start + root_sectors;
    fat->sectors_per_cluster = bpb->sectors_per_cluster;
    fat->cluster_bytes = fat->sectors_per_cluster * SECTOR_SIZE;
    fat->cluster_count = (total - fat->data_start) / fat->sectors_per_cluster;
    fat->free_hint = 2;

    /* O tipo de FAT é definido SÓ pelo número de clusters (especificação
     * da Microsoft): menos de 4085 é FAT12, 65525 ou mais é FAT32. */
    if (fat->cluster_count < 4085 || fat->cluster_count >= 65525)
    {
        kfree(fat);
        return -EFSNOTUS;
    }

    disk->fs_private = fat;
    fat_volume_label(bpb, disk->label);
    return PEACHOS_ALL_OK;
}

static struct fat_file* fat_file_from_node(struct fat_private* fat, const struct fat_node* node, FILE_MODE mode)
{
    struct fat_file* file = kzalloc(sizeof(struct fat_file));
    if (!file)
    {
        return NULL;
    }
    file->fat = fat;
    file->mode = mode;
    file->is_dir = (node->entry.attr & FAT_ATTR_DIRECTORY) != 0;
    file->first_cluster = fat_node_dir_cluster(node);
    file->size = file->is_dir ? 0 : node->entry.size;
    file->attr = node->entry.attr;
    file->mdate = node->entry.mdate;
    file->mtime = node->entry.mtime;
    file->has_entry = !node->is_root;
    file->entry_dir = node->parent;
    file->entry_index = node->index;
    return file;
}

/* Grava tamanho, primeiro cluster e data de modificação na entrada. */
static int fat_file_sync_entry(struct fat_file* file)
{
    if (!file->has_entry)
    {
        return PEACHOS_ALL_OK;
    }

    struct fat_dirent e;
    int res = fat_dir_read(file->fat, file->entry_dir, file->entry_index, &e);
    if (res < 0)
    {
        return res;
    }
    e.size = file->size;
    e.cluster_low = (uint16_t)file->first_cluster;
    e.cluster_high = 0;
    e.attr |= FAT_ATTR_ARCHIVE;
    fat_stamp(&e, false);
    file->mdate = e.mdate;
    file->mtime = e.mtime;
    return fat_dir_write(file->fat, file->entry_dir, file->entry_index, &e);
}

static void* fat16_open(struct disk* disk, struct path_part* path, FILE_MODE mode)
{
    struct fat_private* fat = disk->fs_private;
    struct fat_node node;

    int res = fat_resolve(fat, path, &node);
    if (res == -ENOENT && mode != FILE_MODE_READ)
    {
        uint32_t parent;
        const char* name;
        res = fat_resolve_parent(fat, path, &parent, &name);
        if (res == PEACHOS_ALL_OK)
        {
            res = fat_new_entry(fat, parent, name, FAT_ATTR_ARCHIVE, 0, &node);
        }
    }
    if (res < 0)
    {
        return ERROR(res);
    }

    bool is_dir = (node.entry.attr & FAT_ATTR_DIRECTORY) != 0;
    if (is_dir && mode != FILE_MODE_READ)
    {
        return ERROR(-EISDIR);
    }
    if ((node.entry.attr & FAT_ATTR_READ_ONLY) && mode != FILE_MODE_READ)
    {
        return ERROR(-ERDONLY);
    }

    struct fat_file* file = fat_file_from_node(fat, &node, mode);
    if (!file)
    {
        return ERROR(-ENOMEM);
    }

    if (mode == FILE_MODE_WRITE && (file->size || file->first_cluster))
    {
        /* "w" trunca: devolve os clusters e zera o tamanho. */
        res = fat_free_chain(fat, file->first_cluster);
        file->first_cluster = 0;
        file->size = 0;
        if (res == PEACHOS_ALL_OK)
        {
            res = fat_file_sync_entry(file);
        }
        if (res < 0)
        {
            kfree(file);
            return ERROR(res);
        }
    }
    else if (mode == FILE_MODE_APPEND)
    {
        file->pos = file->size;
    }

    file->next_open = fat->open_files;
    fat->open_files = file;
    return file;
}

/*
 * Cluster que contém o byte `pos` do arquivo. Com `extend`, aloca o que
 * faltar no fim da cadeia (escrita). Aproveita o cursor da chamada anterior
 * para leituras/escritas sequenciais custarem O(1) em vez de O(n).
 */
static int fat_file_cluster_at(struct fat_file* file, uint32_t pos, bool extend, uint32_t* out)
{
    struct fat_private* fat = file->fat;
    uint32_t index = pos / fat->cluster_bytes;

    if (!file->first_cluster)
    {
        if (!extend)
        {
            return -EIO;
        }
        int res = fat_alloc_cluster(fat, 0, &file->first_cluster);
        if (res < 0)
        {
            return res;
        }
        file->cursor_cluster = 0;
    }

    uint32_t cluster = file->first_cluster;
    uint32_t at = 0;
    if (file->cursor_cluster && file->cursor_index <= index)
    {
        cluster = file->cursor_cluster;
        at = file->cursor_index;
    }

    for (; at < index; at++)
    {
        uint32_t next;
        int res = fat_next_cluster(fat, cluster, &next);
        if (res < 0)
        {
            return res;
        }
        if (!next)
        {
            if (!extend)
            {
                return -EIO;
            }
            res = fat_alloc_cluster(fat, cluster, &next);
            if (res < 0)
            {
                return res;
            }
        }
        cluster = next;
    }

    file->cursor_cluster = cluster;
    file->cursor_index = index;
    *out = cluster;
    return PEACHOS_ALL_OK;
}

static int fat16_read(struct disk* disk, void* private, void* out, uint32_t size)
{
    struct fat_file* file = private;
    if (file->is_dir)
    {
        return -EISDIR;
    }

    /* Nunca lê além do fim do arquivo (o original lia, F07). */
    if (file->pos >= file->size)
    {
        return 0;
    }
    if (size > file->size - file->pos)
    {
        size = file->size - file->pos;
    }

    uint8_t* dst = out;
    uint32_t done = 0;
    while (done < size)
    {
        uint32_t cluster;
        int res = fat_file_cluster_at(file, file->pos, false, &cluster);
        if (res < 0)
        {
            return res;
        }

        /* No máximo até o fim DESTE cluster; o próximo pedaço segue a cadeia.
         * O original lia `cluster_bytes` a partir do meio e invadia o cluster
         * fisicamente vizinho (F06). */
        uint32_t offset = file->pos % file->fat->cluster_bytes;
        uint32_t chunk = file->fat->cluster_bytes - offset;
        if (chunk > size - done)
        {
            chunk = size - done;
        }

        uint32_t byte_pos = fat_cluster_to_sector(file->fat, cluster) * SECTOR_SIZE + offset;
        res = fat_io(file->fat, byte_pos, dst + done, chunk, false);
        if (res < 0)
        {
            return res;
        }
        done += chunk;
        file->pos += chunk;
    }
    return (int)done;
}

static int fat16_write(struct disk* disk, void* private, const void* in, uint32_t size)
{
    struct fat_file* file = private;
    if (file->is_dir)
    {
        return -EISDIR;
    }
    if (file->mode == FILE_MODE_READ)
    {
        return -EBADF;
    }
    if (size == 0)
    {
        return 0;
    }

    const uint8_t* src = in;
    uint32_t done = 0;
    int res = PEACHOS_ALL_OK;
    while (done < size)
    {
        uint32_t cluster;
        res = fat_file_cluster_at(file, file->pos, true, &cluster);
        if (res < 0)
        {
            break;
        }

        uint32_t offset = file->pos % file->fat->cluster_bytes;
        uint32_t chunk = file->fat->cluster_bytes - offset;
        if (chunk > size - done)
        {
            chunk = size - done;
        }

        uint32_t byte_pos = fat_cluster_to_sector(file->fat, cluster) * SECTOR_SIZE + offset;
        res = fat_io(file->fat, byte_pos, (void*)(src + done), chunk, true);
        if (res < 0)
        {
            break;
        }
        done += chunk;
        file->pos += chunk;
    }

    if (file->pos > file->size)
    {
        file->size = file->pos;
    }

    /* Mesmo numa falha parcial, registra o que foi escrito. */
    int sync = fat_file_sync_entry(file);
    if (done > 0)
    {
        return (int)done;
    }
    return res < 0 ? res : sync;
}

static int fat16_seek(void* private, int32_t offset, FILE_SEEK_MODE seek_mode)
{
    struct fat_file* file = private;
    if (file->is_dir)
    {
        return -EISDIR;
    }

    int64_t base;
    switch (seek_mode)
    {
    case SEEK_SET: base = 0; break;
    case SEEK_CUR: base = file->pos; break;
    case SEEK_END: base = file->size; break;
    default:       return -EINVARG;
    }

    int64_t target = base + offset;
    if (target < 0 || target > (int64_t)file->size)
    {
        return -ESEEK;
    }
    file->pos = (uint32_t)target;
    return (int)file->pos;
}

static int fat16_stat(struct disk* disk, void* private, struct peachos_stat* stat)
{
    struct fat_file* file = private;
    memset(stat, 0, sizeof(*stat));
    stat->size = file->size;
    stat->mdate = file->mdate;
    stat->mtime = file->mtime;
    if (file->is_dir)
    {
        stat->flags |= PEACHOS_STAT_DIRECTORY;
    }
    if (file->attr & FAT_ATTR_READ_ONLY)
    {
        stat->flags |= PEACHOS_STAT_READ_ONLY;
    }
    return PEACHOS_ALL_OK;
}

struct readdir_ctx
{
    struct peachos_dirent* out;
    uint32_t start;
    uint32_t found_index;
};

static int fat_readdir_visit(const struct fat_entry_info* info, void* ctx)
{
    struct readdir_ctx* r = ctx;
    if (info->index < r->start)
    {
        return 0;
    }

    const struct fat_dirent* e = &info->e;
    memset(r->out, 0, sizeof(*r->out));
    strlcpy(r->out->name, info->name, sizeof(r->out->name));
    r->out->size = e->size;
    r->out->mdate = e->mdate;
    r->out->mtime = e->mtime;
    if (e->attr & FAT_ATTR_DIRECTORY)
    {
        r->out->flags |= PEACHOS_STAT_DIRECTORY;
        r->out->size = 0;
    }
    if (e->attr & FAT_ATTR_READ_ONLY)
    {
        r->out->flags |= PEACHOS_STAT_READ_ONLY;
    }
    r->found_index = info->index;
    return 1;
}

static int fat16_readdir(struct disk* disk, void* private, struct peachos_dirent* out)
{
    struct fat_file* file = private;
    if (!file->is_dir)
    {
        return -ENOTDIR;
    }

    struct readdir_ctx ctx = { .out = out, .start = file->dir_index };
    int res = fat_dir_foreach(file->fat, file->first_cluster, fat_readdir_visit, &ctx);
    if (res <= 0)
    {
        return res;   /* 0 = fim do diretório */
    }
    file->dir_index = ctx.found_index + 1;
    return 1;
}

static int fat16_close(void* private)
{
    struct fat_file* file = private;
    struct fat_file** link = &file->fat->open_files;
    while (*link && *link != file)
    {
        link = &(*link)->next_open;
    }
    if (*link)
    {
        *link = file->next_open;
    }
    kfree(file);
    return PEACHOS_ALL_OK;
}

/*
 * Cria um diretório: aloca um cluster ZERADO, grava "." (ele mesmo) e ".."
 * (o pai; 0 quando o pai é a raiz — o original gravava o cluster da primeira
 * entrada da raiz) e só então cria a entrada no pai. Se algo falhar no meio,
 * o cluster é devolvido.
 */
static int fat16_mkdir(struct disk* disk, struct path_part* path)
{
    struct fat_private* fat = disk->fs_private;
    uint32_t parent;
    const char* name;

    int res = fat_resolve_parent(fat, path, &parent, &name);
    if (res < 0)
    {
        return res;
    }

    struct fat_node existing;
    res = fat_find_in_dir(fat, parent, name, &existing);
    if (res == PEACHOS_ALL_OK)
    {
        return -EEXIST;
    }
    if (res != -ENOENT)
    {
        return res;
    }

    uint32_t cluster;
    res = fat_alloc_cluster(fat, 0, &cluster);
    if (res < 0)
    {
        return res;
    }

    struct fat_dirent dots[2];
    memset(dots, 0, sizeof(dots));
    memcpy(dots[0].name, ".          ", 11);
    memcpy(dots[1].name, "..         ", 11);
    for (int i = 0; i < 2; i++)
    {
        dots[i].attr = FAT_ATTR_DIRECTORY;
        fat_stamp(&dots[i], true);
    }
    dots[0].cluster_low = (uint16_t)cluster;
    dots[1].cluster_low = (uint16_t)parent;

    res = fat_dir_write(fat, cluster, 0, &dots[0]);
    if (res == PEACHOS_ALL_OK)
    {
        res = fat_dir_write(fat, cluster, 1, &dots[1]);
    }

    struct fat_node created;
    if (res == PEACHOS_ALL_OK)
    {
        res = fat_new_entry(fat, parent, name, FAT_ATTR_DIRECTORY, cluster, &created);
    }

    if (res < 0)
    {
        fat_free_chain(fat, cluster);
    }
    return res;
}

static int fat_count_visit(const struct fat_entry_info* info, void* ctx)
{
    const struct fat_dirent* e = &info->e;
    bool is_dot = e->name[0] == '.' && (e->name[1] == ' ' || (e->name[1] == '.' && e->name[2] == ' '));
    if (!is_dot)
    {
        *(int*)ctx = 1;
        return 1;
    }
    return 0;
}

static int fat16_unlink(struct disk* disk, struct path_part* path)
{
    struct fat_private* fat = disk->fs_private;
    struct fat_node node;

    if (!path)
    {
        return -EPERM;   /* a raiz não pode ser apagada */
    }

    int res = fat_resolve(fat, path, &node);
    if (res < 0)
    {
        return res;
    }
    if (node.entry.attr & FAT_ATTR_READ_ONLY)
    {
        return -ERDONLY;
    }

    if (fat_find_open(fat, node.parent, node.index))
    {
        return -EBUSY;   /* liberar os clusters agora estragaria quem está lendo */
    }

    uint32_t cluster = fat_entry_cluster(&node.entry);
    if (node.entry.attr & FAT_ATTR_DIRECTORY)
    {
        int not_empty = 0;
        res = fat_dir_foreach(fat, cluster, fat_count_visit, &not_empty);
        if (res < 0)
        {
            return res;
        }
        if (not_empty)
        {
            return -ENOTEMPTY;
        }
    }

    if (cluster)
    {
        res = fat_free_chain(fat, cluster);
        if (res < 0)
        {
            return res;
        }
    }

    return fat_delete_entry(fat, node.parent, node.first_index, node.index);
}

/*
 * Renomeia/move: grava a entrada no destino (mesmo cluster, tamanho e datas)
 * e só DEPOIS apaga a original. Se faltar energia entre os dois passos, o
 * arquivo aparece em dois lugares (o fsck conserta), em vez de sumir.
 * Um diretório que muda de pai tem o seu ".." atualizado.
 */
static int fat16_rename(struct disk* disk, struct path_part* from, struct path_part* to)
{
    struct fat_private* fat = disk->fs_private;
    struct fat_node src;

    int res = fat_resolve(fat, from, &src);
    if (res < 0)
    {
        return res;
    }

    uint32_t parent;
    const char* name;
    res = fat_resolve_parent(fat, to, &parent, &name);
    if (res < 0)
    {
        return res;
    }

    /* O destino não pode existir, a não ser que seja o próprio arquivo com
     * outra caixa ("notas.txt" → "Notas.txt"). */
    struct fat_node existing;
    res = fat_find_in_dir(fat, parent, name, &existing);
    if (res == PEACHOS_ALL_OK && (existing.parent != src.parent || existing.index != src.index))
    {
        return -EEXIST;
    }
    if (res < 0 && res != -ENOENT)
    {
        return res;
    }

    static struct fat_dirent entries[LFN_MAX_ENTRIES + 1];
    int count = fat_build_entries(fat, parent, name, &src.entry, entries);
    if (count < 0)
    {
        return count;
    }
    struct fat_dirent moved = entries[count - 1];

    uint32_t new_index;
    res = fat_dir_add_run(fat, parent, entries, (uint32_t)count, &new_index);
    if (res == PEACHOS_ALL_OK)
    {
        res = fat_delete_entry(fat, src.parent, src.first_index, src.index);
    }
    if (res < 0)
    {
        return res;
    }

    if ((moved.attr & FAT_ATTR_DIRECTORY) && parent != src.parent)
    {
        struct fat_dirent dotdot;
        uint32_t cluster = fat_entry_cluster(&moved);
        res = fat_dir_read(fat, cluster, 1, &dotdot);
        if (res == PEACHOS_ALL_OK && memcmp(dotdot.name, "..         ", 11) == 0)
        {
            dotdot.cluster_low = (uint16_t)parent;   /* 0 quando o pai é a raiz */
            res = fat_dir_write(fat, cluster, 1, &dotdot);
        }
    }

    /* Quem estava com o arquivo aberto passa a atualizar a entrada nova. */
    for (struct fat_file* f = fat->open_files; f; f = f->next_open)
    {
        if (f->has_entry && f->entry_dir == src.parent && f->entry_index == src.index)
        {
            f->entry_dir = parent;
            f->entry_index = new_index;
        }
    }
    return res;
}
