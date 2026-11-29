#include "package.h"

/* ---- .FILES ------------------------------------------------------------ */

int pkg_filelist_add(struct pkg_filelist* list, const struct pkg_file_entry* entry)
{
    if (list->count == list->capacity)
    {
        int capacity = list->capacity ? list->capacity * 2 : 16;
        struct pkg_file_entry* items = realloc(list->items, (size_t)capacity * sizeof(*items));
        if (!items)
        {
            return pkg_fail(PKG_ENOMEM, "sem memoria para a lista de arquivos");
        }
        list->items = items;
        list->capacity = capacity;
    }
    list->items[list->count++] = *entry;
    return PKG_OK;
}

void pkg_filelist_free(struct pkg_filelist* list)
{
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static void strip_trailing_slash(char* path)
{
    size_t len = strlen(path);
    while (len > 0 && path[len - 1] == '/')
    {
        path[--len] = '\0';
    }
}

static bool is_hex64(const char* s)
{
    for (int i = 0; i < 64; i++)
    {
        if (!isxdigit((unsigned char)s[i]) || isupper((unsigned char)s[i]))
        {
            return false;
        }
    }
    return s[64] == '\0';
}

/* "f <sha256> <tamanho> <caminho>" ou "d - 0 <caminho>/" */
static int parse_file_line(char* line, int number, struct pkg_file_entry* out)
{
    memset(out, 0, sizeof(*out));
    char* fields[3];
    char* p = line;
    for (int i = 0; i < 3; i++)
    {
        fields[i] = p;
        p = strchr(p, ' ');
        if (!p)
        {
            return pkg_fail(PKG_EFORMAT, ".FILES linha %d: esperado 'tipo sha256 tamanho caminho'", number);
        }
        *p++ = '\0';
    }
    const char* path = p;

    if (strcmp(fields[0], "d") == 0)
    {
        out->is_dir = true;
        if (strcmp(fields[1], "-") != 0 || strcmp(fields[2], "0") != 0)
        {
            return pkg_fail(PKG_EFORMAT, ".FILES linha %d: diretorio com sha256/tamanho", number);
        }
    }
    else if (strcmp(fields[0], "f") == 0)
    {
        if (!is_hex64(fields[1]))
        {
            return pkg_fail(PKG_EFORMAT, ".FILES linha %d: sha256 invalido", number);
        }
        memcpy(out->sha256, fields[1], 65);
        char* end;
        unsigned long size = strtoul(fields[2], &end, 10);
        if (end == fields[2] || *end || size > PKG_TAR_MAX_ENTRY)
        {
            return pkg_fail(PKG_EFORMAT, ".FILES linha %d: tamanho invalido", number);
        }
        out->size = (uint32_t)size;
    }
    else
    {
        return pkg_fail(PKG_EFORMAT, ".FILES linha %d: tipo '%s' desconhecido", number, fields[0]);
    }

    if (!pkg_path_safe(path) || strlen(path) >= sizeof(out->path))
    {
        return pkg_fail(PKG_EPATH, ".FILES linha %d: caminho perigoso '%s'", number, path);
    }
    snprintf(out->path, sizeof(out->path), "%s", path);
    strip_trailing_slash(out->path);
    return PKG_OK;
}

int pkg_filelist_find(const struct pkg_filelist* list, const char* path)
{
    char wanted[PKG_PATH_MAX];
    snprintf(wanted, sizeof(wanted), "%s", path);
    strip_trailing_slash(wanted);
    for (int i = 0; i < list->count; i++)
    {
        if (strcasecmp(list->items[i].path, wanted) == 0)
        {
            return i;
        }
    }
    return -1;
}

int pkg_filelist_parse(const char* text, size_t len, struct pkg_filelist* out)
{
    memset(out, 0, sizeof(*out));
    char line[PKG_PATH_MAX + 96];
    size_t pos = 0;
    int number = 0;
    while (pos < len)
    {
        size_t end = pos;
        while (end < len && text[end] != '\n')
        {
            end++;
        }
        number++;
        size_t n = end - pos;
        if (n >= sizeof(line))
        {
            pkg_filelist_free(out);
            return pkg_fail(PKG_EFORMAT, ".FILES linha %d longa demais", number);
        }
        memcpy(line, text + pos, n);
        line[n] = '\0';
        pos = end + 1;
        if (n && line[n - 1] == '\r')
        {
            line[n - 1] = '\0';
        }
        if (line[0] == '\0' || line[0] == '#')
        {
            continue;
        }

        struct pkg_file_entry entry;
        int res = parse_file_line(line, number, &entry);
        if (res == PKG_OK && pkg_filelist_find(out, entry.path) >= 0)
        {
            res = pkg_fail(PKG_EFORMAT, ".FILES linha %d: '%s' repetido", number, entry.path);
        }
        if (res == PKG_OK)
        {
            res = pkg_filelist_add(out, &entry);
        }
        if (res != PKG_OK)
        {
            pkg_filelist_free(out);
            return res;
        }
    }
    return PKG_OK;
}

int pkg_filelist_load(const char* path, struct pkg_filelist* out)
{
    FILE* f = fopen(path, "rb");
    if (!f)
    {
        return pkg_fail(PKG_ENOENT, "nao foi possivel abrir %s", path);
    }
    size_t cap = 4096, len = 0;
    char* text = malloc(cap);
    size_t n;
    while (text && (n = fread(text + len, 1, cap - len, f)) > 0)
    {
        len += n;
        if (len == cap)
        {
            char* bigger = realloc(text, cap * 2);
            if (!bigger)
            {
                free(text);
                text = NULL;
                break;
            }
            text = bigger;
            cap *= 2;
        }
    }
    fclose(f);
    if (!text)
    {
        return pkg_fail(PKG_ENOMEM, "sem memoria lendo %s", path);
    }
    int res = pkg_filelist_parse(text, len, out);
    free(text);
    return res;
}

int pkg_filelist_write(const struct pkg_filelist* list, FILE* out)
{
    for (int i = 0; i < list->count; i++)
    {
        const struct pkg_file_entry* e = &list->items[i];
        if (e->is_dir)
        {
            fprintf(out, "d - 0 %s/\n", e->path);
        }
        else
        {
            fprintf(out, "f %s %u %s\n", e->sha256, (unsigned)e->size, e->path);
        }
    }
    return ferror(out) ? pkg_fail(PKG_EIO, "erro escrevendo a lista de arquivos") : PKG_OK;
}

/* ---- Pacote ------------------------------------------------------------- */

/* Lê o membro atual inteiro para a memória (só para .PKGINFO e .FILES). */
static int slurp(struct pkg_tar* tar, uint32_t size, char** out)
{
    char* buf = malloc((size_t)size + 1);
    if (!buf)
    {
        return pkg_fail(PKG_ENOMEM, "sem memoria lendo o pacote");
    }
    uint32_t got = 0;
    while (got < size)
    {
        int n = pkg_tar_read(tar, buf + got, size - got);
        if (n <= 0)
        {
            free(buf);
            return n < 0 ? n : pkg_fail(PKG_EFORMAT, "tar truncado");
        }
        got += (uint32_t)n;
    }
    buf[size] = '\0';
    *out = buf;
    return PKG_OK;
}

static int expect_member(struct pkg_package* pkg, const char* name, char** text, size_t* len)
{
    struct pkg_tar_entry entry;
    int res = pkg_tar_next(&pkg->tar, &entry);
    if (res < 0)
    {
        return res;
    }
    if (res == 0 || entry.is_dir || strcmp(entry.path, name) != 0)
    {
        return pkg_fail(PKG_EFORMAT, "pacote invalido: o membro '%s' precisa vir %s", name,
                        strcmp(name, ".PKGINFO") == 0 ? "primeiro" : "logo depois do .PKGINFO");
    }
    if (entry.size > 256 * 1024)
    {
        return pkg_fail(PKG_EFORMAT, "%s grande demais", name);
    }
    *len = entry.size;
    return slurp(&pkg->tar, entry.size, text);
}

void pkg_package_close(struct pkg_package* pkg)
{
    if (pkg->f)
    {
        fclose(pkg->f);
    }
    pkg_manifest_free(&pkg->manifest);
    pkg_filelist_free(&pkg->files);
    free(pkg->manifest_text);
    free(pkg->files_text);
    free(pkg->seen);
    memset(pkg, 0, sizeof(*pkg));
}

int pkg_package_open(const char* path, struct pkg_package* pkg)
{
    memset(pkg, 0, sizeof(*pkg));
    pkg->current = -1;
    pkg->f = fopen(path, "rb");
    if (!pkg->f)
    {
        return pkg_fail(PKG_ENOENT, "nao foi possivel abrir %s", path);
    }
    pkg_tar_init(&pkg->tar, pkg->f);

    int res = expect_member(pkg, ".PKGINFO", &pkg->manifest_text, &pkg->manifest_len);
    if (res == PKG_OK)
    {
        res = pkg_manifest_parse(pkg->manifest_text, pkg->manifest_len, &pkg->manifest);
    }
    if (res == PKG_OK)
    {
        res = expect_member(pkg, ".FILES", &pkg->files_text, &pkg->files_len);
    }
    if (res == PKG_OK)
    {
        res = pkg_filelist_parse(pkg->files_text, pkg->files_len, &pkg->files);
    }
    if (res == PKG_OK)
    {
        pkg->seen = calloc((size_t)pkg->files.count + 1, sizeof(bool));
        if (!pkg->seen)
        {
            res = pkg_fail(PKG_ENOMEM, "sem memoria");
        }
    }
    if (res != PKG_OK)
    {
        pkg_package_close(pkg);
    }
    return res;
}

/* Fecha o membro atual: lê o que faltou e confere o SHA-256. */
static int finish_current(struct pkg_package* pkg)
{
    if (pkg->current < 0)
    {
        return PKG_OK;
    }
    uint8_t buf[512];
    int n;
    while ((n = pkg_package_read(pkg, buf, sizeof(buf))) > 0)
    {
    }
    return n < 0 ? n : PKG_OK;
}

int pkg_package_read(struct pkg_package* pkg, void* buf, size_t size)
{
    if (pkg->current < 0)
    {
        return 0;
    }
    int n = pkg_tar_read(&pkg->tar, buf, size);
    if (n < 0)
    {
        return n;
    }
    pkg_sha256_update(&pkg->hash, buf, (size_t)n);

    if (pkg->tar.remaining == 0)
    {
        const struct pkg_file_entry* listed = &pkg->files.items[pkg->current];
        int index = pkg->current;
        pkg->current = -1;
        if (!listed->is_dir)
        {
            uint8_t digest[32];
            char hex[PKG_SHA256_HEX];
            pkg_sha256_final(&pkg->hash, digest);
            pkg_sha256_hex(digest, hex);
            if (strcmp(hex, listed->sha256) != 0)
            {
                return pkg_fail(PKG_ECHECKSUM, "'%s' foi alterado ou corrompido (sha256 nao confere)",
                                pkg->files.items[index].path);
            }
        }
    }
    return n;
}

int pkg_package_next(struct pkg_package* pkg, struct pkg_tar_entry* entry, int* listed)
{
    int res = finish_current(pkg);
    if (res < 0)
    {
        return res;
    }

    res = pkg_tar_next(&pkg->tar, entry);
    if (res < 0)
    {
        return res;
    }
    if (res == 0)
    {
        for (int i = 0; i < pkg->files.count; i++)
        {
            if (!pkg->seen[i])
            {
                return pkg_fail(PKG_EFORMAT, "'%s' esta no .FILES mas falta no pacote",
                                pkg->files.items[i].path);
            }
        }
        return 0;
    }

    strip_trailing_slash(entry->path);
    if (entry->path[0] == '.')
    {
        return pkg_fail(PKG_EFORMAT, "membro reservado '%s' fora do lugar", entry->path);
    }
    int index = pkg_filelist_find(&pkg->files, entry->path);
    if (index < 0)
    {
        return pkg_fail(PKG_EFORMAT, "'%s' esta no pacote mas nao no .FILES", entry->path);
    }
    const struct pkg_file_entry* item = &pkg->files.items[index];
    if (pkg->seen[index])
    {
        return pkg_fail(PKG_EFORMAT, "'%s' aparece duas vezes no pacote", entry->path);
    }
    if (item->is_dir != entry->is_dir || item->size != entry->size)
    {
        return pkg_fail(PKG_EFORMAT, "'%s' difere do .FILES (tipo ou tamanho)", entry->path);
    }
    pkg->seen[index] = true;

    pkg->current = index;
    pkg_sha256_init(&pkg->hash);
    if (entry->size == 0)
    {
        /* arquivo vazio ou diretório: uma leitura de 0 bytes já fecha o
         * membro e confere o sha256 (de "", para arquivos vazios) */
        uint8_t nothing;
        res = pkg_package_read(pkg, &nothing, 0);
        if (res < 0)
        {
            return res;
        }
    }
    *listed = index;
    return 1;
}

int pkg_package_verify(const char* path)
{
    struct pkg_package pkg;
    int res = pkg_package_open(path, &pkg);
    if (res != PKG_OK)
    {
        return res;
    }
    struct pkg_tar_entry entry;
    int listed;
    while ((res = pkg_package_next(&pkg, &entry, &listed)) > 0)
    {
    }
    pkg_package_close(&pkg);
    return res;
}
