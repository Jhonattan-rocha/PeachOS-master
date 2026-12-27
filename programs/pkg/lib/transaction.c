/*
 * Instalar, remover e conferir pacotes. O desenho do diário e do ponto de
 * confirmação está em transaction.h; aqui, a ordem exata dos passos.
 */

#include "transaction.h"
#include "fs.h"
#include "os.h"
#include "version.h"
#include <stdarg.h>

#define JOURNAL_NEW     ".novo-"
#define JOURNAL_INSTALL "instalar-"
#define JOURNAL_REMOVE  "remover-"

struct tx
{
    struct pkg_db* db;
    const struct pkg_options* opts;
    char stage[PKG_PATH_MAX];   /* <raiz>/VAR/LIB/PKG/STAGE */
    int steps;
    bool interrupted;           /* a "queda" simulada aconteceu: não limpar nada */
};

static const struct pkg_options default_options;

static int tx_init(struct tx* tx, struct pkg_db* db, const struct pkg_options* opts)
{
    memset(tx, 0, sizeof(*tx));
    tx->db = db;
    tx->opts = opts ? opts : &default_options;
    return pkg_path_join(tx->stage, sizeof(tx->stage), db->root, "VAR/LIB/PKG/STAGE");
}

/* Um passo que muda o disco. Nos testes, a queda de energia simulada
 * acontece logo depois do passo N: o que já foi feito fica feito. */
static int step(struct tx* tx)
{
    tx->steps++;
    if (tx->opts->interrupt_after > 0 && tx->steps == tx->opts->interrupt_after)
    {
        tx->interrupted = true;
        return pkg_fail(PKG_EIO, "interrompido no passo %d (queda simulada)", tx->steps);
    }
    return PKG_OK;
}

static void notice(struct tx* tx, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void notice(struct tx* tx, const char* fmt, ...)
{
    if (!tx->opts->notice)
    {
        return;
    }
    char message[2 * PKG_PATH_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(message, sizeof(message), fmt, ap);
    va_end(ap);
    tx->opts->notice(message, tx->opts->ctx);
}

static int join(char* out, const char* base, const char* name)
{
    return pkg_path_join(out, PKG_PATH_MAX, base, name);
}

static int journal_path(struct tx* tx, const char* prefix, const char* name, char* out)
{
    char entry[PKG_NAME_MAX + 16];
    snprintf(entry, sizeof(entry), "%s%s", prefix, name);
    return join(out, tx->stage, entry);
}

static bool starts_with(const char* s, const char* prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static void append(char* out, size_t size, const char* item)
{
    size_t len = strlen(out);
    snprintf(out + len, size - len, "%s%s", len ? ", " : "", item);
}

static int depth(const char* path)
{
    int n = 0;
    for (; *path; path++)
    {
        n += *path == '/';
    }
    return n;
}

/* ---- Pacotes instalados -------------------------------------------------- */

/* Tudo o que está no banco, carregado uma vez por operação. */
struct installed_pkg
{
    struct pkg_manifest m;
    struct pkg_filelist files;
};

struct installed
{
    struct pkg_db* db;
    struct installed_pkg* items;
    int count;
    int capacity;
    int result;
};

static int installed_visit(const char* name, void* ctx)
{
    struct installed* set = ctx;
    if (set->count == set->capacity)
    {
        int capacity = set->capacity ? set->capacity * 2 : 8;
        struct installed_pkg* items = realloc(set->items, (size_t)capacity * sizeof(*items));
        if (!items)
        {
            set->result = pkg_fail(PKG_ENOMEM, "sem memoria para a lista de instalados");
            return 1;
        }
        set->items = items;
        set->capacity = capacity;
    }
    struct installed_pkg* p = &set->items[set->count];
    int res = pkg_db_get(set->db, name, &p->m);
    if (res == PKG_OK)
    {
        res = pkg_db_files(set->db, name, &p->files);
        if (res != PKG_OK)
        {
            pkg_manifest_free(&p->m);
        }
    }
    if (res != PKG_OK)
    {
        set->result = pkg_fail_wrap(res, "registro de '%s' ilegivel", name);
        return 1;
    }
    set->count++;
    return 0;
}

static void installed_free(struct installed* set)
{
    for (int i = 0; i < set->count; i++)
    {
        pkg_manifest_free(&set->items[i].m);
        pkg_filelist_free(&set->items[i].files);
    }
    free(set->items);
    memset(set, 0, sizeof(*set));
}

static int installed_load(struct pkg_db* db, struct installed* set)
{
    memset(set, 0, sizeof(*set));
    set->db = db;
    int res = pkg_db_list(db, installed_visit, set);
    if (set->result == PKG_OK && res < 0)
    {
        set->result = pkg_fail(res, "nao foi possivel listar %s", db->local);
    }
    res = set->result;
    if (res != PKG_OK)
    {
        installed_free(set);
    }
    return res;
}

static int find_installed(const struct installed* set, const char* name)
{
    for (int i = 0; i < set->count; i++)
    {
        if (strcmp(set->items[i].m.name, name) == 0)
        {
            return i;
        }
    }
    return -1;
}

/* @p m satisfaz @p dep pelo nome e versão, ou por um `provide`?
 * "provide = sh" satisfaz só "depend = sh"; com versão ("provide = sh=1.0")
 * satisfaz também "depend = sh>=1.0". É a regra do pacman. */
static bool satisfies(const struct pkg_manifest* m, const struct pkg_dep* dep)
{
    if (strcmp(m->name, dep->name) == 0 && pkg_dep_satisfied(dep, m->version))
    {
        return true;
    }
    for (int i = 0; i < m->provides.count; i++)
    {
        struct pkg_dep p;
        if (pkg_dep_parse(m->provides.items[i], &p) != PKG_OK || strcmp(p.name, dep->name) != 0)
        {
            continue;
        }
        if (dep->op == PKG_DEP_ANY || (p.op == PKG_DEP_EQ && pkg_dep_satisfied(dep, p.version)))
        {
            return true;
        }
    }
    return false;
}

/* Índice de um instalado (que não seja @p skip) que satisfaz @p dep, ou -1. */
static int find_provider(const struct installed* set, const struct pkg_dep* dep, int skip)
{
    for (int i = 0; i < set->count; i++)
    {
        if (i != skip && satisfies(&set->items[i].m, dep))
        {
            return i;
        }
    }
    return -1;
}

/* Algum instalado lista @p path (como arquivo ou diretório)? */
static bool listed_by_installed(const struct installed* set, const char* path)
{
    for (int i = 0; i < set->count; i++)
    {
        if (pkg_filelist_find(&set->items[i].files, path) >= 0)
        {
            return true;
        }
    }
    return false;
}

static bool is_backup(const struct pkg_manifest* m, const char* path)
{
    for (int i = 0; i < m->backups.count; i++)
    {
        char backup[PKG_PATH_MAX];
        snprintf(backup, sizeof(backup), "%s", m->backups.items[i]);
        size_t len = strlen(backup);
        while (len > 0 && backup[len - 1] == '/')
        {
            backup[--len] = '\0';
        }
        if (strcasecmp(backup, path) == 0)   /* FAT16: sem diferença de caixa */
        {
            return true;
        }
    }
    return false;
}

/* ---- Instalação: conferências -------------------------------------------- */

/* Nenhum diretório acima de @p relative pode existir como arquivo. */
static int check_parents(const char* root, const char* relative)
{
    char rel[PKG_PATH_MAX], path[PKG_PATH_MAX];
    snprintf(rel, sizeof(rel), "%s", relative);
    for (char* slash = strchr(rel, '/'); slash; slash = strchr(slash + 1, '/'))
    {
        *slash = '\0';
        struct pkg_os_stat st;
        bool exists = join(path, root, rel) == PKG_OK && pkg_os_stat(path, &st) == PKG_OK;
        if (exists && !st.is_dir)
        {
            return pkg_fail(PKG_ECONFLICT, "'%s' existe e nao e um diretorio", rel);
        }
        *slash = '/';
        if (!exists)
        {
            break;   /* o resto do caminho também não existe */
        }
    }
    return PKG_OK;
}

/*
 * Conflitos de arquivo. Tudo o que pode dar errado ao mover os arquivos
 * para o lugar precisa ser descoberto AQUI, antes do ponto de confirmação:
 * depois dele não há mais como desistir.
 */
static int check_files(struct tx* tx, const struct pkg_filelist* files, const struct installed* set)
{
    for (int i = 0; i < files->count; i++)
    {
        const struct pkg_file_entry* e = &files->items[i];
        for (int p = 0; p < set->count; p++)
        {
            const struct pkg_filelist* other = &set->items[p].files;
            int index = pkg_filelist_find(other, e->path);
            /* diretório listado por vários pacotes é normal (BIN/) */
            if (index >= 0 && !(e->is_dir && other->items[index].is_dir))
            {
                return pkg_fail(PKG_ECONFLICT, "'%s' ja pertence ao pacote '%s'", e->path,
                                set->items[p].m.name);
            }
        }

        int res = check_parents(tx->db->root, e->path);
        char target[PKG_PATH_MAX];
        if (res == PKG_OK)
        {
            res = join(target, tx->db->root, e->path);
        }
        if (res != PKG_OK)
        {
            return res;
        }
        struct pkg_os_stat st;
        if (pkg_os_stat(target, &st) != PKG_OK)
        {
            continue;
        }
        if (e->is_dir != st.is_dir)
        {
            return pkg_fail(PKG_ECONFLICT, "'%s' ja existe e %s um diretorio", e->path,
                            st.is_dir ? "e" : "nao e");
        }
        if (!e->is_dir)
        {
            if (!tx->opts->force)
            {
                return pkg_fail(PKG_ECONFLICT, "'%s' ja existe (use --force para sobrescrever)", e->path);
            }
            notice(tx, "%s ja existia e vai ser sobrescrito", e->path);
        }
    }
    return PKG_OK;
}

static int check_install(struct tx* tx, const struct pkg_package* pkg, const struct installed* set)
{
    const struct pkg_manifest* m = &pkg->manifest;
    const struct pkg_options* o = tx->opts;

    if (o->arch && strcmp(m->arch, o->arch) != 0)
    {
        return pkg_fail(PKG_EINCOMPATIBLE, "'%s' e para %s; este sistema e %s", m->name, m->arch, o->arch);
    }
    /* A ABI só cresce (decisão D10): programa feito para a 1 roda na 2. */
    if (o->abi > 0 && m->abi > o->abi)
    {
        return pkg_fail(PKG_EINCOMPATIBLE, "'%s' precisa da ABI %d; este sistema tem a %d", m->name,
                        m->abi, o->abi);
    }

    int index = find_installed(set, m->name);
    if (index >= 0)
    {
        return pkg_fail(PKG_EEXIST, "'%s' ja esta instalado (versao %s)", m->name,
                        set->items[index].m.version);
    }

    char missing[192] = "";
    for (int i = 0; i < m->depends.count; i++)
    {
        struct pkg_dep dep;
        if (pkg_dep_parse(m->depends.items[i], &dep) == PKG_OK && find_provider(set, &dep, -1) < 0)
        {
            append(missing, sizeof(missing), m->depends.items[i]);
        }
    }
    if (missing[0])
    {
        return pkg_fail(PKG_EDEPEND, "'%s' precisa de: %s", m->name, missing);
    }

    for (int i = 0; i < m->conflicts.count; i++)
    {
        struct pkg_dep conflict;
        if (pkg_dep_parse(m->conflicts.items[i], &conflict) == PKG_OK &&
            (index = find_provider(set, &conflict, -1)) >= 0)
        {
            return pkg_fail(PKG_ECONFLICT, "'%s' conflita com '%s', que esta instalado", m->name,
                            set->items[index].m.name);
        }
    }
    for (int p = 0; p < set->count; p++)
    {
        const struct pkg_manifest* other = &set->items[p].m;
        for (int i = 0; i < other->conflicts.count; i++)
        {
            struct pkg_dep conflict;
            if (pkg_dep_parse(other->conflicts.items[i], &conflict) == PKG_OK && satisfies(m, &conflict))
            {
                return pkg_fail(PKG_ECONFLICT, "'%s', que esta instalado, conflita com '%s'", other->name,
                                m->name);
            }
        }
    }

    return check_files(tx, &pkg->files, set);
}

/* ---- Instalação: passos -------------------------------------------------- */

/*
 * Extrai o pacote para o diário. Cada arquivo passa pelo SHA-256 enquanto é
 * gravado (package.c); se o pacote estiver corrompido, o erro aparece aqui,
 * quando ainda nada fora do diário foi tocado.
 */
static int stage_package(struct tx* tx, struct pkg_package* pkg, const char* dir)
{
    static uint8_t buf[4096];
    char path[PKG_PATH_MAX];
    int res = pkg_os_mkdir(dir);
    if (res == PKG_OK) res = join(path, dir, "PKGINFO");
    if (res == PKG_OK) res = pkg_fs_write_all(path, pkg->manifest_text, pkg->manifest_len);
    if (res == PKG_OK) res = join(path, dir, "FILES");
    if (res == PKG_OK) res = pkg_fs_write_all(path, pkg->files_text, pkg->files_len);

    struct pkg_tar_entry entry;
    int listed;
    while (res == PKG_OK && (res = pkg_package_next(pkg, &entry, &listed)) > 0)
    {
        res = PKG_OK;
        if (entry.is_dir)
        {
            continue;   /* diretórios são criados na hora de aplicar */
        }
        char name[16];
        snprintf(name, sizeof(name), "%d", listed);
        res = join(path, dir, name);
        if (res != PKG_OK)
        {
            break;
        }
        FILE* out = fopen(path, "wb");
        if (!out)
        {
            res = pkg_fail(PKG_EIO, "nao foi possivel criar %s", path);
            break;
        }
        int n;
        while ((n = pkg_package_read(pkg, buf, sizeof(buf))) > 0)
        {
            if (fwrite(buf, 1, (size_t)n, out) != (size_t)n)
            {
                n = pkg_fail(PKG_EIO, "erro gravando %s", path);
                break;
            }
        }
        if (fclose(out) != 0 && n == 0)
        {
            n = pkg_fail(PKG_EIO, "erro gravando %s", path);
        }
        res = n < 0 ? n : step(tx);
    }
    return res;
}

/*
 * Leva os arquivos do diário para o lugar e registra no banco. Pode ser
 * chamada de novo depois de uma queda: o que já foi movido não está mais
 * no diário e é pulado; um registro que já existe é aceito.
 */
static int finish_install(struct tx* tx, const char* journal)
{
    const char* root = tx->db->root;
    char path[PKG_PATH_MAX], target[PKG_PATH_MAX];
    char* manifest = NULL;
    size_t manifest_len = 0;
    struct pkg_filelist files = { 0 };

    int res = join(path, journal, "PKGINFO");
    if (res == PKG_OK) res = pkg_fs_read_all(path, PKG_META_MAX, &manifest, &manifest_len);
    if (res == PKG_OK) res = join(path, journal, "FILES");
    if (res == PKG_OK) res = pkg_filelist_load(path, &files);

    for (int i = 0; res == PKG_OK && i < files.count; i++)
    {
        const struct pkg_file_entry* e = &files.items[i];
        if (e->is_dir)
        {
            res = pkg_fs_mkdirs(root, e->path);
        }
        else
        {
            char name[16];
            struct pkg_os_stat st;
            snprintf(name, sizeof(name), "%d", i);
            res = join(path, journal, name);
            if (res != PKG_OK || pkg_os_stat(path, &st) != PKG_OK)
            {
                continue;   /* já movido antes da queda */
            }
            res = pkg_fs_mkparents(root, e->path);
            if (res == PKG_OK) res = join(target, root, e->path);
            if (res == PKG_OK && pkg_os_stat(target, &st) == PKG_OK)
            {
                /* só com --force (arquivo sem dono): rename nunca sobrescreve */
                res = st.is_dir ? pkg_fail(PKG_ECONFLICT, "'%s' virou um diretorio", e->path)
                                : pkg_os_remove(target);
            }
            if (res == PKG_OK) res = pkg_os_rename(path, target);
            if (res != PKG_OK)
            {
                res = pkg_fail_wrap(res, "nao foi possivel instalar %s", e->path);
            }
        }
        if (res == PKG_OK) res = step(tx);
    }

    if (res == PKG_OK)
    {
        res = pkg_db_add(tx->db, manifest, manifest_len, &files);
        if (res == PKG_EEXIST)
        {
            res = PKG_OK;   /* registrado antes da queda */
        }
    }
    if (res == PKG_OK) res = step(tx);
    if (res == PKG_OK) res = pkg_fs_remove_tree(journal);
    free(manifest);
    pkg_filelist_free(&files);
    return res;
}

/* ---- Remoção ------------------------------------------------------------- */

static int check_remove(struct tx* tx, const struct installed* set, const char* name)
{
    int index = find_installed(set, name);
    if (index < 0)
    {
        return pkg_fail(PKG_ENOENT, "pacote '%s' nao esta instalado", name);
    }
    const struct pkg_manifest* m = &set->items[index].m;
    if (m->essential)
    {
        if (!tx->opts->force)
        {
            return pkg_fail(PKG_EPERM, "'%s' e essencial para o sistema (use --force se tiver certeza)",
                            name);
        }
        notice(tx, "removendo '%s', que e essencial", name);
    }

    /* Quem depende de algo que só este pacote fornece? */
    char needed_by[192] = "";
    for (int p = 0; p < set->count; p++)
    {
        const struct pkg_manifest* other = &set->items[p].m;
        for (int d = 0; p != index && d < other->depends.count; d++)
        {
            struct pkg_dep dep;
            if (pkg_dep_parse(other->depends.items[d], &dep) == PKG_OK && satisfies(m, &dep) &&
                find_provider(set, &dep, index) < 0)
            {
                append(needed_by, sizeof(needed_by), other->name);
                break;
            }
        }
    }
    if (needed_by[0])
    {
        if (!tx->opts->force)
        {
            return pkg_fail(PKG_EDEPEND, "'%s' e necessario para: %s", name, needed_by);
        }
        notice(tx, "removendo '%s', necessario para: %s", name, needed_by);
    }
    return PKG_OK;
}

/* Apaga um arquivo do pacote; configuração modificada vira .pkgsave. */
static int remove_file(struct tx* tx, const struct pkg_manifest* m, const struct pkg_file_entry* e)
{
    char target[PKG_PATH_MAX];
    struct pkg_os_stat st;
    int res = join(target, tx->db->root, e->path);
    if (res != PKG_OK || pkg_os_stat(target, &st) != PKG_OK)
    {
        return res;   /* já apagado (antes da queda, ou pelo usuário) */
    }
    if (st.is_dir)
    {
        notice(tx, "%s agora e um diretorio; fica onde esta", e->path);
        return PKG_OK;
    }

    if (is_backup(m, e->path))
    {
        char hash[PKG_SHA256_HEX];
        uint32_t size;
        res = pkg_sha256_file(target, hash, &size);
        if (res != PKG_OK)
        {
            return res;
        }
        if (size != e->size || strcmp(hash, e->sha256) != 0)
        {
            char saved[PKG_PATH_MAX];
            int n = snprintf(saved, sizeof(saved), "%s.pkgsave", target);
            if (n < 0 || (size_t)n >= sizeof(saved))
            {
                return pkg_fail(PKG_EINVAL, "caminho longo demais: %s.pkgsave", target);
            }
            res = pkg_os_remove(saved);   /* um .pkgsave mais antigo */
            if (res == PKG_OK || res == PKG_ENOENT)
            {
                res = pkg_os_rename(target, saved);
            }
            if (res != PKG_OK)
            {
                return pkg_fail(res, "nao foi possivel guardar %s", saved);
            }
            notice(tx, "%s foi modificado: guardado como %s.pkgsave", e->path, e->path);
            return PKG_OK;
        }
    }

    res = pkg_os_remove(target);
    return res == PKG_OK || res == PKG_ENOENT ? PKG_OK : pkg_fail(res, "nao foi possivel apagar %s", target);
}

/*
 * Apaga o que o registro (já fora do banco) lista. Também pode ser chamada
 * de novo depois de uma queda: o que já foi apagado é pulado.
 */
static int finish_remove(struct tx* tx, const char* journal)
{
    char path[PKG_PATH_MAX];
    struct pkg_manifest m;
    struct pkg_filelist files = { 0 };
    struct installed set = { 0 };
    memset(&m, 0, sizeof(m));

    int res = join(path, journal, "PKGINFO");
    if (res == PKG_OK) res = pkg_manifest_load(path, &m);
    if (res == PKG_OK) res = join(path, journal, "FILES");
    if (res == PKG_OK) res = pkg_filelist_load(path, &files);
    if (res == PKG_OK) res = installed_load(tx->db, &set);

    int max_depth = 0;
    for (int i = 0; res == PKG_OK && i < files.count; i++)
    {
        const struct pkg_file_entry* e = &files.items[i];
        if (e->is_dir)
        {
            max_depth = depth(e->path) > max_depth ? depth(e->path) : max_depth;
            continue;
        }
        res = remove_file(tx, &m, e);
        if (res == PKG_OK) res = step(tx);
    }

    /* Diretórios, dos mais fundos para os mais rasos. Só saem os que nenhum
     * outro pacote lista; um que não ficou vazio (arquivo do usuário, um
     * .pkgsave) simplesmente fica. */
    for (int level = max_depth; res == PKG_OK && level >= 0; level--)
    {
        for (int i = 0; res == PKG_OK && i < files.count; i++)
        {
            const struct pkg_file_entry* e = &files.items[i];
            struct pkg_os_stat st;
            if (!e->is_dir || depth(e->path) != level || listed_by_installed(&set, e->path) ||
                join(path, tx->db->root, e->path) != PKG_OK || pkg_os_stat(path, &st) != PKG_OK)
            {
                continue;
            }
            pkg_os_remove(path);
            res = step(tx);
        }
    }

    if (res == PKG_OK) res = pkg_fs_remove_tree(journal);
    installed_free(&set);
    pkg_filelist_free(&files);
    pkg_manifest_free(&m);
    return res;
}

/* ---- Recuperação --------------------------------------------------------- */

static int collect_dir_visit(const char* name, bool is_dir, void* ctx)
{
    return is_dir && pkg_list_add(ctx, name) != PKG_OK ? 1 : 0;
}

static int recover(struct tx* tx)
{
    struct pkg_os_stat st;
    if (pkg_os_stat(tx->stage, &st) != PKG_OK)
    {
        return 0;   /* nunca houve operação */
    }
    struct pkg_list names = { 0 };
    int res = pkg_os_listdir(tx->stage, collect_dir_visit, &names);
    if (res > 0)
    {
        res = pkg_fail(PKG_ENOMEM, "sem memoria listando %s", tx->stage);
    }

    int handled = 0;
    for (int i = 0; res == PKG_OK && i < names.count; i++)
    {
        const char* entry = names.items[i];
        char path[PKG_PATH_MAX];
        res = join(path, tx->stage, entry);
        if (res != PKG_OK)
        {
            break;
        }
        if (starts_with(entry, JOURNAL_NEW))
        {
            notice(tx, "descartando a instalacao incompleta de '%s'", entry + strlen(JOURNAL_NEW));
            res = pkg_fs_remove_tree(path);
        }
        else if (starts_with(entry, JOURNAL_INSTALL))
        {
            notice(tx, "concluindo a instalacao interrompida de '%s'", entry + strlen(JOURNAL_INSTALL));
            res = finish_install(tx, path);
        }
        else if (starts_with(entry, JOURNAL_REMOVE))
        {
            notice(tx, "concluindo a remocao interrompida de '%s'", entry + strlen(JOURNAL_REMOVE));
            res = finish_remove(tx, path);
        }
        else
        {
            continue;   /* não é nosso: não mexe */
        }
        handled++;
    }
    pkg_list_free(&names);
    if (res != PKG_OK)
    {
        return tx->interrupted ? res : pkg_fail_wrap(res, "operacao interrompida pendente em %s", tx->stage);
    }
    return handled;
}

/* ---- API ----------------------------------------------------------------- */

int pkg_recover(struct pkg_db* db, const struct pkg_options* opts)
{
    struct tx tx;
    int res = tx_init(&tx, db, opts);
    return res == PKG_OK ? recover(&tx) : res;
}

static int ensure_stage(struct tx* tx)
{
    int res = pkg_os_mkdir(tx->stage);
    return res == PKG_OK || res == PKG_EEXIST ? PKG_OK : pkg_fail(res, "nao foi possivel criar %s", tx->stage);
}

int pkg_install(struct pkg_db* db, const char* package_path, const struct pkg_options* opts)
{
    struct tx tx;
    int res = tx_init(&tx, db, opts);
    if (res == PKG_OK) res = recover(&tx);
    if (res < 0)
    {
        return res;
    }

    struct pkg_package pkg;
    res = pkg_package_open(package_path, &pkg);
    if (res != PKG_OK)
    {
        return res;
    }
    struct installed set;
    res = installed_load(db, &set);
    if (res == PKG_OK)
    {
        res = check_install(&tx, &pkg, &set);
        installed_free(&set);
    }

    char name[PKG_NAME_MAX + 1], staging[PKG_PATH_MAX] = "", journal[PKG_PATH_MAX];
    snprintf(name, sizeof(name), "%s", pkg.manifest.name);
    if (res == PKG_OK) res = journal_path(&tx, JOURNAL_INSTALL, name, journal);
    if (res == PKG_OK) res = journal_path(&tx, JOURNAL_NEW, name, staging);
    if (res == PKG_OK) res = ensure_stage(&tx);
    if (res == PKG_OK) res = stage_package(&tx, &pkg, staging);
    pkg_package_close(&pkg);
    if (res != PKG_OK)
    {
        if (staging[0] && !tx.interrupted)
        {
            char detail[512];
            snprintf(detail, sizeof(detail), "%s", pkg_error_detail());
            pkg_fs_remove_tree(staging);
            pkg_fail(res, "%s", detail);
        }
        return res;
    }

    res = pkg_os_rename(staging, journal);   /* ← ponto de confirmação */
    if (res != PKG_OK)
    {
        pkg_fs_remove_tree(staging);
        return pkg_fail(res, "nao foi possivel confirmar a instalacao de '%s'", name);
    }
    res = step(&tx);
    if (res == PKG_OK) res = finish_install(&tx, journal);
    if (res != PKG_OK && !tx.interrupted)
    {
        return pkg_fail_wrap(res, "instalacao de '%s' incompleta (o pkg termina na proxima execucao)", name);
    }
    return res;
}

int pkg_remove(struct pkg_db* db, const char* name, const struct pkg_options* opts)
{
    struct tx tx;
    int res = tx_init(&tx, db, opts);
    if (res == PKG_OK) res = recover(&tx);
    if (res < 0)
    {
        return res;
    }

    struct installed set;
    res = installed_load(db, &set);
    if (res != PKG_OK)
    {
        return res;
    }
    res = check_remove(&tx, &set, name);
    installed_free(&set);

    char journal[PKG_PATH_MAX];
    if (res == PKG_OK) res = journal_path(&tx, JOURNAL_REMOVE, name, journal);
    if (res == PKG_OK) res = ensure_stage(&tx);
    if (res == PKG_OK) res = pkg_db_detach(db, name, journal);   /* ← ponto de confirmação */
    if (res != PKG_OK)
    {
        return res;
    }
    res = step(&tx);
    if (res == PKG_OK) res = finish_remove(&tx, journal);
    if (res != PKG_OK && !tx.interrupted)
    {
        return pkg_fail_wrap(res, "remocao de '%s' incompleta (o pkg termina na proxima execucao)", name);
    }
    return res;
}

int pkg_check(struct pkg_db* db, const char* name, pkg_check_fn fn, void* ctx)
{
    struct pkg_manifest m;
    struct pkg_filelist files;
    int res = pkg_db_get(db, name, &m);
    if (res != PKG_OK)
    {
        return res;
    }
    res = pkg_db_files(db, name, &files);
    if (res != PKG_OK)
    {
        pkg_manifest_free(&m);
        return res;
    }

    int problems = 0;
    for (int i = 0; res == PKG_OK && i < files.count; i++)
    {
        const struct pkg_file_entry* e = &files.items[i];
        char target[PKG_PATH_MAX];
        struct pkg_os_stat st;
        enum pkg_check_problem problem;
        res = join(target, db->root, e->path);
        if (res != PKG_OK)
        {
            break;
        }
        if (pkg_os_stat(target, &st) != PKG_OK)
        {
            problem = PKG_CHECK_MISSING;
        }
        else if (st.is_dir != e->is_dir)
        {
            problem = PKG_CHECK_TYPE;
        }
        else if (e->is_dir)
        {
            continue;
        }
        else
        {
            char hash[PKG_SHA256_HEX];
            uint32_t size;
            res = pkg_sha256_file(target, hash, &size);
            if (res != PKG_OK || (size == e->size && strcmp(hash, e->sha256) == 0))
            {
                continue;
            }
            problem = is_backup(&m, e->path) ? PKG_CHECK_CONFIG : PKG_CHECK_MODIFIED;
        }
        problems += problem != PKG_CHECK_CONFIG;
        if (fn)
        {
            fn(name, e->path, problem, ctx);
        }
    }
    pkg_filelist_free(&files);
    pkg_manifest_free(&m);
    return res == PKG_OK ? problems : res;
}
