#include "fs/pparser.h"
#include "config.h"
#include "status.h"
#include "memory/heap/kheap.h"
#include "lib/string.h"
#include "lib/ctype.h"
#include "peachos/types.h"
#include <stdint.h>

static int is_absolute(const char* path)
{
    return pl_isdigit(path[0]) && path[1] == ':' && path[2] == '/';
}

/* Acrescenta "/componente" a out (que já contém "N:"), tratando "." e "..". */
static int push_component(char* out, size_t out_size, size_t* len, const char* comp, size_t comp_len)
{
    if (comp_len == 0 || (comp_len == 1 && comp[0] == '.'))
    {
        return PEACHOS_ALL_OK;
    }

    if (comp_len == 2 && comp[0] == '.' && comp[1] == '.')
    {
        /* Volta até a barra anterior, sem passar de "N:" */
        while (*len > 2 && out[*len - 1] != '/')
        {
            (*len)--;
        }
        if (*len > 2)
        {
            (*len)--;   /* remove a própria barra */
        }
        out[*len] = '\0';
        return PEACHOS_ALL_OK;
    }

    if (*len + 1 + comp_len + 1 > out_size)
    {
        return -ENAMETOOLONG;
    }
    out[(*len)++] = '/';
    memcpy(out + *len, comp, comp_len);
    *len += comp_len;
    out[*len] = '\0';
    return PEACHOS_ALL_OK;
}

static int push_path(char* out, size_t out_size, size_t* len, const char* path)
{
    const char* p = path;
    while (*p)
    {
        while (*p == '/')
        {
            p++;
        }
        const char* start = p;
        while (*p && *p != '/')
        {
            p++;
        }
        int res = push_component(out, out_size, len, start, (size_t)(p - start));
        if (res < 0)
        {
            return res;
        }
    }
    return PEACHOS_ALL_OK;
}

int path_normalize(const char* cwd, const char* path, char* out, size_t out_size)
{
    if (!path || out_size < 4)
    {
        return -EBADPATH;
    }

    size_t len = 2;
    int res;

    if (is_absolute(path))
    {
        out[0] = path[0];
        out[1] = ':';
        out[2] = '\0';
        res = push_path(out, out_size, &len, path + 3);
    }
    else
    {
        if (!cwd || !is_absolute(cwd))
        {
            return -EBADPATH;
        }
        out[0] = cwd[0];
        out[1] = ':';
        out[2] = '\0';
        res = path[0] == '/' ? PEACHOS_ALL_OK : push_path(out, out_size, &len, cwd + 3);
        if (res == PEACHOS_ALL_OK)
        {
            res = push_path(out, out_size, &len, path);
        }
    }

    if (res < 0)
    {
        return res;
    }

    if (len == 2)   /* só "N:" → raiz */
    {
        out[2] = '/';
        out[3] = '\0';
    }
    return PEACHOS_ALL_OK;
}

const char* path_basename(const char* normalized_path)
{
    const char* slash = strrchr(normalized_path, '/');
    return slash ? slash + 1 : normalized_path;
}

struct path_root* pathparser_parse(const char* path, const char* current_directory_path)
{
    char normalized[PEACHOS_MAX_PATH];
    if (path_normalize(current_directory_path, path, normalized, sizeof(normalized)) < 0)
    {
        return NULL;
    }

    /* Conta os componentes para calcular o tamanho da alocação única. */
    size_t parts = 0;
    for (const char* p = normalized + 3; *p; p++)
    {
        if (p == normalized + 3 || p[-1] == '/')
        {
            parts++;
        }
    }

    size_t text_len = strlen(normalized) + 1;
    size_t total = sizeof(struct path_root) + parts * sizeof(struct path_part) + text_len;
    uint8_t* block = kzalloc(total);
    if (!block)
    {
        return NULL;
    }

    struct path_root* root = (struct path_root*)block;
    struct path_part* part_array = (struct path_part*)(block + sizeof(struct path_root));
    char* text = (char*)(part_array + parts);
    memcpy(text, normalized, text_len);

    root->drive_no = text[0] - '0';
    root->first = parts ? &part_array[0] : NULL;

    /* Troca as barras por '\0' e aponta cada parte para o seu texto. */
    char* p = text + 3;
    for (size_t i = 0; i < parts; i++)
    {
        part_array[i].part = p;
        part_array[i].next = (i + 1 < parts) ? &part_array[i + 1] : NULL;
        char* slash = strchr(p, '/');
        if (slash)
        {
            *slash = '\0';
            p = slash + 1;
        }
    }

    return root;
}

void pathparser_free(struct path_root* root)
{
    kfree(root);
}
