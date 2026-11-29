#include "archive.h"

#define BLOCK 512

/* Campos do cabeçalho ustar (deslocamentos em bytes). */
#define H_NAME      0     /* 100 */
#define H_MODE      100   /* 8   */
#define H_SIZE      124   /* 12  */
#define H_CHECKSUM  148   /* 8   */
#define H_TYPE      156   /* 1   */
#define H_MAGIC     257   /* 6   */
#define H_PREFIX    345   /* 155 */

void pkg_tar_init(struct pkg_tar* tar, FILE* f)
{
    memset(tar, 0, sizeof(*tar));
    tar->f = f;
}

static int read_exact(FILE* f, void* buf, size_t n)
{
    return fread(buf, 1, n, f) == n ? PKG_OK : pkg_fail(PKG_EFORMAT, "tar truncado");
}

/* Pula o que sobrou do membro anterior (dados + preenchimento). */
static int skip_rest(struct pkg_tar* tar)
{
    uint8_t scratch[BLOCK];
    uint32_t left = tar->remaining + tar->padding;
    while (left > 0)
    {
        size_t chunk = left < BLOCK ? left : BLOCK;
        int res = read_exact(tar->f, scratch, chunk);
        if (res != PKG_OK)
        {
            return res;
        }
        left -= (uint32_t)chunk;
    }
    tar->remaining = tar->padding = 0;
    return PKG_OK;
}

/* Número octal em ASCII, terminado por espaço ou '\0'. */
static int parse_octal(const uint8_t* field, size_t len, uint32_t* out)
{
    uint64_t value = 0;
    size_t i = 0;
    while (i < len && field[i] == ' ')
    {
        i++;
    }
    if (i < len && (field[i] & 0x80))
    {
        return pkg_fail(PKG_EFORMAT, "tamanho em base-256 (arquivo grande demais)");
    }
    bool any = false;
    for (; i < len && field[i] >= '0' && field[i] <= '7'; i++)
    {
        value = value * 8 + (uint64_t)(field[i] - '0');
        any = true;
        if (value > 0xFFFFFFFFu)
        {
            return pkg_fail(PKG_EFORMAT, "numero grande demais no cabecalho tar");
        }
    }
    if (!any || (i < len && field[i] != ' ' && field[i] != '\0'))
    {
        return pkg_fail(PKG_EFORMAT, "numero octal invalido no cabecalho tar");
    }
    *out = (uint32_t)value;
    return PKG_OK;
}

static bool all_zero(const uint8_t* block)
{
    for (int i = 0; i < BLOCK; i++)
    {
        if (block[i])
        {
            return false;
        }
    }
    return true;
}

static int verify_checksum(const uint8_t* h)
{
    uint32_t stored;
    int res = parse_octal(h + H_CHECKSUM, 8, &stored);
    if (res != PKG_OK)
    {
        return res;
    }
    uint32_t sum = 0;
    for (int i = 0; i < BLOCK; i++)
    {
        sum += (i >= H_CHECKSUM && i < H_CHECKSUM + 8) ? ' ' : h[i];
    }
    return sum == stored ? PKG_OK : pkg_fail(PKG_EFORMAT, "checksum do cabecalho tar nao confere");
}

/* prefix + "/" + name, cada um podendo ocupar o campo inteiro sem '\0'. */
static int build_path(const uint8_t* h, char* out)
{
    char name[101], prefix[156];
    memcpy(name, h + H_NAME, 100);
    name[100] = '\0';
    memcpy(prefix, h + H_PREFIX, 155);
    prefix[155] = '\0';

    int n = prefix[0] ? snprintf(out, PKG_PATH_MAX, "%s/%s", prefix, name)
                      : snprintf(out, PKG_PATH_MAX, "%s", name);
    if (n < 0 || n >= PKG_PATH_MAX)
    {
        return pkg_fail(PKG_EPATH, "caminho longo demais no tar");
    }
    return PKG_OK;
}

int pkg_tar_next(struct pkg_tar* tar, struct pkg_tar_entry* out)
{
    if (tar->done)
    {
        return 0;
    }
    int res = skip_rest(tar);
    if (res != PKG_OK)
    {
        return res;
    }

    uint8_t h[BLOCK];
    if (fread(h, 1, BLOCK, tar->f) != BLOCK)
    {
        return pkg_fail(PKG_EFORMAT, "tar sem os blocos de fim");
    }
    if (all_zero(h))
    {
        tar->done = true;
        return 0;
    }

    res = verify_checksum(h);
    if (res != PKG_OK)
    {
        return res;
    }
    if (memcmp(h + H_MAGIC, "ustar", 5) != 0)
    {
        return pkg_fail(PKG_EFORMAT, "nao e um tar ustar");
    }

    memset(out, 0, sizeof(*out));
    char type = (char)h[H_TYPE];
    if (type == 'x' || type == 'g' || type == 'L' || type == 'K')
    {
        return pkg_fail(PKG_EFORMAT, "cabecalho tar estendido (PAX/GNU) nao suportado; gere em ustar");
    }
    if (type != '0' && type != '\0' && type != '5')
    {
        return pkg_fail(PKG_EFORMAT, "tipo de membro tar '%c' nao suportado (so arquivos e diretorios)", type);
    }
    out->is_dir = type == '5';

    res = build_path(h, out->path);
    if (res == PKG_OK)
    {
        res = parse_octal(h + H_SIZE, 12, &out->size);
    }
    if (res == PKG_OK)
    {
        res = parse_octal(h + H_MODE, 8, &out->mode);
    }
    if (res != PKG_OK)
    {
        return res;
    }

    if (!pkg_path_safe(out->path))
    {
        return pkg_fail(PKG_EPATH, "caminho perigoso no pacote: '%s'", out->path);
    }
    if (out->is_dir)
    {
        out->size = 0;
    }
    if (out->size > PKG_TAR_MAX_ENTRY)
    {
        return pkg_fail(PKG_EFORMAT, "membro '%s' grande demais", out->path);
    }

    tar->remaining = out->size;
    tar->padding = (BLOCK - out->size % BLOCK) % BLOCK;
    return 1;
}

int pkg_tar_read(struct pkg_tar* tar, void* buf, size_t size)
{
    if (size > tar->remaining)
    {
        size = tar->remaining;
    }
    if (size == 0)
    {
        return 0;
    }
    if (fread(buf, 1, size, tar->f) != size)
    {
        return pkg_fail(PKG_EFORMAT, "tar truncado no meio de um arquivo");
    }
    tar->remaining -= (uint32_t)size;
    return (int)size;
}
