#include "manifest.h"
#include "fs.h"
#include "version.h"

int pkg_list_add(struct pkg_list* list, const char* item)
{
    if (list->count == list->capacity)
    {
        int capacity = list->capacity ? list->capacity * 2 : 4;
        char** items = realloc(list->items, (size_t)capacity * sizeof(char*));
        if (!items)
        {
            return PKG_ENOMEM;
        }
        list->items = items;
        list->capacity = capacity;
    }
    size_t len = strlen(item);
    char* copy = malloc(len + 1);
    if (!copy)
    {
        return PKG_ENOMEM;
    }
    memcpy(copy, item, len + 1);
    list->items[list->count++] = copy;
    return PKG_OK;
}

void pkg_list_free(struct pkg_list* list)
{
    for (int i = 0; i < list->count; i++)
    {
        free(list->items[i]);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

void pkg_manifest_free(struct pkg_manifest* m)
{
    pkg_list_free(&m->depends);
    pkg_list_free(&m->conflicts);
    pkg_list_free(&m->provides);
    pkg_list_free(&m->backups);
}

/* ---- Leitura ----------------------------------------------------------- */

struct field
{
    const char* key;
    size_t offset;      /* onde fica no struct (texto) */
    size_t size;
};

#define TEXT_FIELD(k, member) { k, offsetof(struct pkg_manifest, member), sizeof(((struct pkg_manifest*)0)->member) }

static const struct field text_fields[] = {
    TEXT_FIELD("name", name),
    TEXT_FIELD("version", version),
    TEXT_FIELD("arch", arch),
    TEXT_FIELD("description", description),
    TEXT_FIELD("license", license),
    TEXT_FIELD("url", url),
};

static int parse_int(const char* value, int* out)
{
    char* end;
    long v = strtol(value, &end, 10);
    if (end == value || *end != '\0' || v < 0 || v > 1000000)
    {
        return PKG_EINVAL;
    }
    *out = (int)v;
    return PKG_OK;
}

static char* trim(char* s)
{
    while (*s == ' ' || *s == '\t')
    {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r'))
    {
        s[--len] = '\0';
    }
    return s;
}

/* Bits de "esta chave única já apareceu". */
enum
{
    SEEN_FORMAT = 1 << 0,
    SEEN_ABI = 1 << 1,
    SEEN_ESSENTIAL = 1 << 2,
    SEEN_TEXT = 1 << 3,   /* + índice em text_fields */
};

static int apply(struct pkg_manifest* m, const char* key, const char* value, int line, unsigned* seen)
{
    if (strcmp(key, "format") == 0 || strcmp(key, "abi") == 0)
    {
        bool is_format = key[0] == 'f';
        unsigned bit = is_format ? SEEN_FORMAT : SEEN_ABI;
        if (*seen & bit)
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: chave '%s' repetida", line, key);
        }
        *seen |= bit;
        if (parse_int(value, is_format ? &m->format : &m->abi) != PKG_OK)
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: '%s' precisa ser um numero", line, key);
        }
        return PKG_OK;
    }

    if (strcmp(key, "essential") == 0)
    {
        if (*seen & SEEN_ESSENTIAL)
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: chave 'essential' repetida", line);
        }
        *seen |= SEEN_ESSENTIAL;
        if (strcmp(value, "yes") != 0 && strcmp(value, "no") != 0)
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: 'essential' deve ser yes ou no", line);
        }
        m->essential = value[0] == 'y';
        return PKG_OK;
    }

    for (size_t i = 0; i < sizeof(text_fields) / sizeof(text_fields[0]); i++)
    {
        if (strcmp(key, text_fields[i].key) != 0)
        {
            continue;
        }
        unsigned bit = SEEN_TEXT << i;
        if (*seen & bit)
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: chave '%s' repetida", line, key);
        }
        *seen |= bit;
        if (strlen(value) >= text_fields[i].size)
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: valor de '%s' longo demais", line, key);
        }
        snprintf((char*)m + text_fields[i].offset, text_fields[i].size, "%s", value);
        return PKG_OK;
    }

    struct pkg_list* list = strcmp(key, "depend") == 0   ? &m->depends
                          : strcmp(key, "conflict") == 0 ? &m->conflicts
                          : strcmp(key, "provide") == 0  ? &m->provides
                          : strcmp(key, "backup") == 0   ? &m->backups
                                                         : NULL;
    if (!list)
    {
        return PKG_OK;   /* chave desconhecida: de uma versão mais nova do formato */
    }

    if (list == &m->backups)
    {
        if (!pkg_path_safe(value))
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: caminho invalido em backup: '%s'", line, value);
        }
    }
    else
    {
        struct pkg_dep dep;
        if (pkg_dep_parse(value, &dep) != PKG_OK)
        {
            return pkg_fail(PKG_EFORMAT, "linha %d: %s", line, pkg_error_detail());
        }
    }
    return pkg_list_add(list, value);
}

static int validate(const struct pkg_manifest* m)
{
    if (m->format == 0)
    {
        return pkg_fail(PKG_EFORMAT, "falta o campo 'format'");
    }
    if (m->format > PKG_FORMAT_VERSION)
    {
        return pkg_fail(PKG_EUNSUPPORTED, "pacote no formato %d; este pkg entende ate o %d",
                        m->format, PKG_FORMAT_VERSION);
    }
    if (!pkg_name_valid(m->name))
    {
        return pkg_fail(PKG_EFORMAT, "nome de pacote invalido: '%s'", m->name);
    }
    if (!pkg_version_valid(m->version))
    {
        return pkg_fail(PKG_EFORMAT, "versao invalida: '%s' (esperado versao-revisao, ex.: 1.0-1)",
                        m->version);
    }
    if (m->arch[0] == '\0')
    {
        return pkg_fail(PKG_EFORMAT, "falta o campo 'arch'");
    }
    if (m->abi == 0)
    {
        return pkg_fail(PKG_EFORMAT, "falta o campo 'abi'");
    }
    return PKG_OK;
}

int pkg_manifest_parse(const char* text, size_t len, struct pkg_manifest* out)
{
    memset(out, 0, sizeof(*out));
    char line_buf[512];
    unsigned seen = 0;
    int line = 0;
    size_t pos = 0;

    while (pos < len)
    {
        size_t end = pos;
        while (end < len && text[end] != '\n')
        {
            end++;
        }
        line++;
        if (end - pos >= sizeof(line_buf))
        {
            pkg_manifest_free(out);
            return pkg_fail(PKG_EFORMAT, "linha %d longa demais", line);
        }
        memcpy(line_buf, text + pos, end - pos);
        line_buf[end - pos] = '\0';
        pos = end + 1;

        char* s = trim(line_buf);
        if (*s == '\0' || *s == '#')
        {
            continue;
        }
        char* eq = strchr(s, '=');
        if (!eq)
        {
            pkg_manifest_free(out);
            return pkg_fail(PKG_EFORMAT, "linha %d: esperado 'chave = valor'", line);
        }
        *eq = '\0';
        char* key = trim(s);
        char* value = trim(eq + 1);
        for (const char* k = key; *k; k++)
        {
            if (!(islower((unsigned char)*k) || *k == '_'))
            {
                pkg_manifest_free(out);
                return pkg_fail(PKG_EFORMAT, "linha %d: chave invalida '%s'", line, key);
            }
        }
        if (*key == '\0')
        {
            pkg_manifest_free(out);
            return pkg_fail(PKG_EFORMAT, "linha %d: chave vazia", line);
        }

        int res = apply(out, key, value, line, &seen);
        if (res != PKG_OK)
        {
            pkg_manifest_free(out);
            return res;
        }
    }

    int res = validate(out);
    if (res != PKG_OK)
    {
        pkg_manifest_free(out);
    }
    return res;
}

int pkg_manifest_load(const char* path, struct pkg_manifest* out)
{
    char* text;
    size_t len;
    int res = pkg_fs_read_all(path, PKG_META_MAX, &text, &len);
    if (res == PKG_OK)
    {
        res = pkg_manifest_parse(text, len, out);
        free(text);
    }
    return res;
}

/* ---- Escrita ----------------------------------------------------------- */

int pkg_manifest_write(const struct pkg_manifest* m, FILE* out)
{
    fprintf(out, "format = %d\n", m->format);
    fprintf(out, "name = %s\n", m->name);
    fprintf(out, "version = %s\n", m->version);
    fprintf(out, "arch = %s\n", m->arch);
    fprintf(out, "abi = %d\n", m->abi);
    if (m->description[0])
    {
        fprintf(out, "description = %s\n", m->description);
    }
    if (m->license[0])
    {
        fprintf(out, "license = %s\n", m->license);
    }
    if (m->url[0])
    {
        fprintf(out, "url = %s\n", m->url);
    }
    if (m->essential)
    {
        fprintf(out, "essential = yes\n");
    }

    const struct { const char* key; const struct pkg_list* list; } lists[] = {
        { "depend", &m->depends }, { "conflict", &m->conflicts },
        { "provide", &m->provides }, { "backup", &m->backups },
    };
    for (size_t l = 0; l < sizeof(lists) / sizeof(lists[0]); l++)
    {
        for (int i = 0; i < lists[l].list->count; i++)
        {
            fprintf(out, "%s = %s\n", lists[l].key, lists[l].list->items[i]);
        }
    }
    return ferror(out) ? pkg_fail(PKG_EIO, "erro escrevendo o manifesto") : PKG_OK;
}
