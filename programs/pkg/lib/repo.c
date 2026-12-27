#include "repo.h"
#include "fs.h"
#include "installed.h"
#include "os.h"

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

/* Divide "chave = valor" (já sem espaços nas pontas). false se não tem '='. */
static bool split_pair(char* line, char** key, char** value)
{
    char* eq = strchr(line, '=');
    if (!eq)
    {
        return false;
    }
    *eq = '\0';
    *key = trim(line);
    *value = trim(eq + 1);
    return true;
}

/* ---- REPOS ------------------------------------------------------------- */

int pkg_repos_parse(const char* text, size_t len, struct pkg_repos* out)
{
    memset(out, 0, sizeof(*out));
    struct pkg_repo* current = NULL;
    char line_buf[PKG_PATH_MAX + 64];
    size_t pos = 0;
    int line = 0;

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
            return pkg_fail(PKG_EFORMAT, "REPOS linha %d longa demais", line);
        }
        memcpy(line_buf, text + pos, end - pos);
        line_buf[end - pos] = '\0';
        pos = end + 1;

        char* s = trim(line_buf);
        if (*s == '\0' || *s == '#')
        {
            continue;
        }
        if (*s == '[')
        {
            size_t n = strlen(s);
            if (s[n - 1] != ']')
            {
                return pkg_fail(PKG_EFORMAT, "REPOS linha %d: esperado '[nome]'", line);
            }
            s[n - 1] = '\0';
            char* name = trim(s + 1);
            if (!pkg_name_valid(name))
            {
                return pkg_fail(PKG_EFORMAT, "REPOS linha %d: nome de repositorio invalido '%s'", line, name);
            }
            for (int i = 0; i < out->count; i++)
            {
                if (strcmp(out->items[i].name, name) == 0)
                {
                    return pkg_fail(PKG_EFORMAT, "REPOS linha %d: repositorio '%s' repetido", line, name);
                }
            }
            if (out->count == PKG_REPOS_MAX)
            {
                return pkg_fail(PKG_EFORMAT, "REPOS: mais de %d repositorios", PKG_REPOS_MAX);
            }
            current = &out->items[out->count++];
            snprintf(current->name, sizeof(current->name), "%s", name);
            continue;
        }

        char *key, *value;
        if (!split_pair(s, &key, &value))
        {
            return pkg_fail(PKG_EFORMAT, "REPOS linha %d: esperado 'chave = valor' ou '[nome]'", line);
        }
        if (!current)
        {
            return pkg_fail(PKG_EFORMAT, "REPOS linha %d: '%s' fora de um [repositorio]", line, key);
        }
        if (strcmp(key, "origin") == 0)
        {
            if (current->origin[0])
            {
                return pkg_fail(PKG_EFORMAT, "REPOS linha %d: 'origin' repetido", line);
            }
            if (!*value || strlen(value) >= sizeof(current->origin) - 64)
            {
                return pkg_fail(PKG_EFORMAT, "REPOS linha %d: origem vazia ou longa demais", line);
            }
            snprintf(current->origin, sizeof(current->origin), "%s", value);
        }
        /* chave desconhecida: ignorada (campos novos não quebram o pkg antigo) */
    }

    for (int i = 0; i < out->count; i++)
    {
        if (!out->items[i].origin[0])
        {
            return pkg_fail(PKG_EFORMAT, "REPOS: o repositorio '%s' nao tem 'origin'", out->items[i].name);
        }
    }
    return PKG_OK;
}

int pkg_repos_load(const struct pkg_db* db, struct pkg_repos* out)
{
    char path[PKG_PATH_MAX];
    char* text;
    size_t len;
    int res = pkg_path_join(path, sizeof(path), db->root, PKG_REPOS_FILE);
    if (res == PKG_OK) res = pkg_fs_read_all(path, PKG_META_MAX, &text, &len);
    if (res == PKG_ENOENT)
    {
        return pkg_fail(PKG_ENOENT, "nenhum repositorio configurado (%s nao existe)", path);
    }
    if (res != PKG_OK)
    {
        return res;
    }
    res = pkg_repos_parse(text, len, out);
    free(text);
    return res;
}

/* ---- INDEX ------------------------------------------------------------- */

struct index_reader
{
    const char* path;
    const char* expect_repo;
    int repo;
    pkg_index_fn fn;
    void* ctx;
    int count;
    bool header_done;

    /* nomes já vistos, para recusar pacote repetido */
    struct pkg_list names;
};

static bool is_lower_hex(const char* s, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        if (!isxdigit((unsigned char)s[i]) || isupper((unsigned char)s[i]))
        {
            return false;
        }
    }
    return s[n] == '\0';
}

/* Próxima linha "chave = valor" do bloco (pula comentários). NULL no fim. */
static char* next_pair(char** cursor, char** key, char** value)
{
    while (**cursor)
    {
        char* line = *cursor;
        char* nl = strchr(line, '\n');
        if (nl)
        {
            *nl = '\0';
            *cursor = nl + 1;
        }
        else
        {
            *cursor = line + strlen(line);
        }
        char* s = trim(line);
        if (*s && *s != '#' && split_pair(s, key, value))
        {
            return s;
        }
    }
    return NULL;
}

static int read_header(struct index_reader* r, char* block, int line)
{
    int format = 0;
    char repo[PKG_NAME_MAX + 1] = "";
    char *key, *value;
    while (next_pair(&block, &key, &value))
    {
        if (strcmp(key, "index") == 0)
        {
            format = (int)strtol(value, NULL, 10);
        }
        else if (strcmp(key, "repo") == 0)
        {
            snprintf(repo, sizeof(repo), "%s", value);
        }
    }
    if (format <= 0)
    {
        return pkg_fail(PKG_EFORMAT, "%s: cabecalho sem 'index' (linha %d)", r->path, line);
    }
    if (format > PKG_INDEX_FORMAT_VERSION)
    {
        return pkg_fail(PKG_EUNSUPPORTED, "%s: indice no formato %d; este pkg entende ate o %d",
                        r->path, format, PKG_INDEX_FORMAT_VERSION);
    }
    if (!pkg_name_valid(repo))
    {
        return pkg_fail(PKG_EFORMAT, "%s: cabecalho sem 'repo' valido", r->path);
    }
    if (r->expect_repo && strcmp(repo, r->expect_repo) != 0)
    {
        return pkg_fail(PKG_EFORMAT, "%s e o indice do repositorio '%s', nao de '%s'", r->path, repo,
                        r->expect_repo);
    }
    r->header_done = true;
    return PKG_OK;
}

/* repo_file, repo_size e repo_checksum de um bloco (o resto é do manifesto). */
static int read_repo_keys(char* block, struct pkg_sync_entry* e)
{
    bool has_file = false, has_size = false, has_sum = false;
    char *key, *value;
    while (next_pair(&block, &key, &value))
    {
        if (strncmp(key, "repo_", 5) != 0)
        {
            continue;
        }
        if (strcmp(key, "repo_file") == 0)
        {
            /* um nome simples, sem diretórios: é o nome no cache também */
            if (has_file || !pkg_path_safe(value) || strchr(value, '/') || value[0] == '.' ||
                strlen(value) >= sizeof(e->file))
            {
                return pkg_fail(PKG_EFORMAT, "repo_file invalido ou repetido: '%s'", value);
            }
            snprintf(e->file, sizeof(e->file), "%s", value);
            has_file = true;
        }
        else if (strcmp(key, "repo_size") == 0)
        {
            char* end;
            unsigned long size = strtoul(value, &end, 10);
            if (has_size || end == value || *end || size > 0x7FFFFFFFul)
            {
                return pkg_fail(PKG_EFORMAT, "repo_size invalido ou repetido: '%s'", value);
            }
            e->size = (uint32_t)size;
            has_size = true;
        }
        else if (strcmp(key, "repo_checksum") == 0)
        {
            /* "sha256:<64 hex>"; outro algoritmo seria um pkg mais novo */
            if (has_sum || strncmp(value, "sha256:", 7) != 0 || !is_lower_hex(value + 7, 64))
            {
                return pkg_fail(PKG_EFORMAT, "repo_checksum invalido ou repetido (esperado sha256:<64 hex>)");
            }
            memcpy(e->sha256, value + 7, 65);
            has_sum = true;
        }
    }
    if (!has_file || !has_size || !has_sum)
    {
        return pkg_fail(PKG_EFORMAT, "faltam repo_file, repo_size ou repo_checksum");
    }
    return PKG_OK;
}

static int read_block(struct index_reader* r, char* block, size_t len, int line)
{
    if (!r->header_done)
    {
        return read_header(r, block, line);
    }

    struct pkg_sync_entry e;
    memset(&e, 0, sizeof(e));
    e.repo = r->repo;
    int res = pkg_manifest_parse(block, len, &e.m);   /* primeiro: read_repo_keys corta o texto */
    if (res == PKG_OK)
    {
        res = read_repo_keys(block, &e);
    }
    if (res == PKG_OK)
    {
        for (int i = 0; i < r->names.count; i++)
        {
            if (strcmp(r->names.items[i], e.m.name) == 0)
            {
                res = pkg_fail(PKG_EFORMAT, "'%s' aparece duas vezes", e.m.name);
                break;
            }
        }
    }
    if (res == PKG_OK) res = pkg_list_add(&r->names, e.m.name);
    if (res != PKG_OK)
    {
        pkg_manifest_free(&e.m);
        return pkg_fail_wrap(res, "%s, pacote na linha %d", r->path, line);
    }
    r->count++;
    if (!r->fn)
    {
        pkg_manifest_free(&e.m);
        return PKG_OK;
    }
    return r->fn(&e, r->ctx);
}

static bool is_blank(const char* line)
{
    for (; *line; line++)
    {
        if (*line != ' ' && *line != '\t' && *line != '\r' && *line != '\n')
        {
            return false;
        }
    }
    return true;
}

int pkg_index_read(const char* path, const char* expect_repo, int repo,
                   pkg_index_fn fn, void* ctx, int* count)
{
    FILE* f = fopen(path, "rb");
    if (!f)
    {
        return pkg_fail(PKG_ENOENT, "nao foi possivel abrir %s", path);
    }
    struct index_reader r = { .path = path, .expect_repo = expect_repo, .repo = repo, .fn = fn, .ctx = ctx };

    /* Um bloco por vez: a memória não cresce com o tamanho do índice. */
    enum { BLOCK_MAX = 16 * 1024 };
    char* block = malloc(BLOCK_MAX);
    char line[600];
    size_t used = 0;
    int number = 0, block_line = 0;
    int res = block ? PKG_OK : pkg_fail(PKG_ENOMEM, "sem memoria lendo %s", path);
    bool eof = false;

    while (res == PKG_OK && !eof)
    {
        eof = fgets(line, sizeof(line), f) == NULL;
        if (!eof)
        {
            number++;
            size_t n = strlen(line);
            if (n == sizeof(line) - 1 && line[n - 1] != '\n')
            {
                res = pkg_fail(PKG_EFORMAT, "%s linha %d longa demais", path, number);
                break;
            }
            if (!is_blank(line))
            {
                if (used == 0)
                {
                    block_line = number;
                }
                if (used + n + 1 > BLOCK_MAX)
                {
                    res = pkg_fail(PKG_EFORMAT, "%s: bloco da linha %d grande demais", path, block_line);
                    break;
                }
                memcpy(block + used, line, n);   /* a linha original, com o '\n' */
                used += n;
                block[used] = '\0';
                continue;
            }
        }
        if (used > 0)   /* linha em branco ou fim do arquivo: fecha o bloco */
        {
            res = read_block(&r, block, used, block_line);
            used = 0;
        }
    }

    if (res == PKG_OK && ferror(f))
    {
        res = pkg_fail(PKG_EIO, "erro lendo %s", path);
    }
    if (res == PKG_OK && !r.header_done)
    {
        res = pkg_fail(PKG_EFORMAT, "%s esta vazio", path);
    }
    fclose(f);
    free(block);
    pkg_list_free(&r.names);
    if (count)
    {
        *count = r.count;
    }
    return res;
}

/* ---- O conjunto dos repositórios ---------------------------------------- */

static int sync_add(struct pkg_sync_entry* e, void* ctx)
{
    struct pkg_sync* sync = ctx;
    if (sync->count == sync->capacity)
    {
        int capacity = sync->capacity ? sync->capacity * 2 : 16;
        struct pkg_sync_entry* items = realloc(sync->items, (size_t)capacity * sizeof(*items));
        if (!items)
        {
            pkg_manifest_free(&e->m);
            return pkg_fail(PKG_ENOMEM, "sem memoria para o indice");
        }
        sync->items = items;
        sync->capacity = capacity;
    }
    sync->items[sync->count++] = *e;
    return PKG_OK;
}

void pkg_sync_free(struct pkg_sync* sync)
{
    for (int i = 0; i < sync->count; i++)
    {
        pkg_manifest_free(&sync->items[i].m);
    }
    free(sync->items);
    memset(sync, 0, sizeof(*sync));
}

int pkg_sync_load(struct pkg_db* db, struct pkg_sync* out)
{
    memset(out, 0, sizeof(*out));
    int res = pkg_repos_load(db, &out->repos);
    if (res != PKG_OK)
    {
        return res;
    }

    int synced = 0;
    for (int i = 0; i < out->repos.count; i++)
    {
        char dir[PKG_PATH_MAX], path[PKG_PATH_MAX];
        struct pkg_os_stat st;
        res = pkg_path_join(dir, sizeof(dir), db->root, PKG_SYNC_DIR);
        if (res == PKG_OK) res = pkg_path_join(path, sizeof(path), dir, out->repos.items[i].name);
        if (res != PKG_OK)
        {
            break;
        }
        if (pkg_os_stat(path, &st) != PKG_OK)
        {
            continue;   /* nunca sincronizado: os outros ainda servem */
        }
        res = pkg_index_read(path, out->repos.items[i].name, i, sync_add, out, NULL);
        if (res != PKG_OK)
        {
            break;
        }
        out->synced[i] = true;
        synced++;
    }
    if (res == PKG_OK && synced == 0)
    {
        res = pkg_fail(PKG_ENOENT, "nenhum indice de repositorio; rode 'pkg update'");
    }
    if (res != PKG_OK)
    {
        pkg_sync_free(out);
    }
    return res;
}

const struct pkg_sync_entry* pkg_sync_find(const struct pkg_sync* sync, const char* name)
{
    for (int i = 0; i < sync->count; i++)   /* em ordem de repositório */
    {
        if (strcmp(sync->items[i].m.name, name) == 0)
        {
            return &sync->items[i];
        }
    }
    return NULL;
}

const struct pkg_sync_entry* pkg_sync_provider(const struct pkg_sync* sync, const struct pkg_dep* dep)
{
    for (int i = 0; i < sync->count; i++)
    {
        const struct pkg_manifest* m = &sync->items[i].m;
        if (strcmp(m->name, dep->name) == 0 && pkg_dep_satisfied(dep, m->version))
        {
            return &sync->items[i];
        }
    }
    for (int i = 0; i < sync->count; i++)
    {
        if (pkg_satisfies(&sync->items[i].m, dep))
        {
            return &sync->items[i];
        }
    }
    return NULL;
}
