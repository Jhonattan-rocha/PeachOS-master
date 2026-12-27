/* Os pacotes instalados, carregados do banco para as conferências. */

#include "installed.h"
#include "version.h"

static int installed_visit(const char* name, void* ctx)
{
    struct pkg_installed* set = ctx;
    if (set->count == set->capacity)
    {
        int capacity = set->capacity ? set->capacity * 2 : 8;
        struct pkg_installed_pkg* items = realloc(set->items, (size_t)capacity * sizeof(*items));
        if (!items)
        {
            set->result = pkg_fail(PKG_ENOMEM, "sem memoria para a lista de instalados");
            return 1;
        }
        set->items = items;
        set->capacity = capacity;
    }
    struct pkg_installed_pkg* p = &set->items[set->count];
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

void pkg_installed_free(struct pkg_installed* set)
{
    for (int i = 0; i < set->count; i++)
    {
        pkg_manifest_free(&set->items[i].m);
        pkg_filelist_free(&set->items[i].files);
    }
    free(set->items);
    memset(set, 0, sizeof(*set));
}

int pkg_installed_load(struct pkg_db* db, struct pkg_installed* set)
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
        pkg_installed_free(set);
    }
    return res;
}

int pkg_installed_find(const struct pkg_installed* set, const char* name)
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
bool pkg_satisfies(const struct pkg_manifest* m, const struct pkg_dep* dep)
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
int pkg_installed_provider(const struct pkg_installed* set, const struct pkg_dep* dep, int skip)
{
    for (int i = 0; i < set->count; i++)
    {
        if (i != skip && pkg_satisfies(&set->items[i].m, dep))
        {
            return i;
        }
    }
    return -1;
}

/* Algum instalado lista @p path (como arquivo ou diretório)? */
bool pkg_installed_lists(const struct pkg_installed* set, const char* path)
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
