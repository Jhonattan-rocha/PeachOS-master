#include "resolve.h"

#define RESOLVE_DEPTH_MAX 32   /* cadeia de dependências mais longa aceita */

void pkg_plan_free(struct pkg_plan* plan)
{
    free(plan->items);
    memset(plan, 0, sizeof(*plan));
}

static bool plan_has(const struct pkg_plan* plan, const struct pkg_sync_entry* e)
{
    for (int i = 0; i < plan->count; i++)
    {
        if (plan->items[i].e == e)
        {
            return true;
        }
    }
    return false;
}

static bool plan_satisfies(const struct pkg_plan* plan, const struct pkg_dep* dep)
{
    for (int i = 0; i < plan->count; i++)
    {
        if (pkg_satisfies(&plan->items[i].e->m, dep))
        {
            return true;
        }
    }
    return false;
}

static int plan_append(struct pkg_plan* plan, const struct pkg_sync_entry* e, bool upgrade)
{
    if (plan->count == plan->capacity)
    {
        int capacity = plan->capacity ? plan->capacity * 2 : 8;
        struct pkg_plan_item* items = realloc(plan->items, (size_t)capacity * sizeof(*items));
        if (!items)
        {
            return pkg_fail(PKG_ENOMEM, "sem memoria para o plano");
        }
        plan->items = items;
        plan->capacity = capacity;
    }
    plan->items[plan->count++] = (struct pkg_plan_item){ .e = e, .upgrade = upgrade };
    return PKG_OK;
}

struct walk
{
    struct pkg_plan* plan;
    const struct pkg_sync* sync;
    const struct pkg_installed* installed;
    const struct pkg_sync_entry* path[RESOLVE_DEPTH_MAX];   /* a cadeia atual */
    int depth;
};

/* "a -> b -> a", para a mensagem de ciclo */
static void describe_cycle(const struct walk* w, const struct pkg_sync_entry* again, char* out, size_t size)
{
    out[0] = '\0';
    int start = 0;
    while (start < w->depth && w->path[start] != again)
    {
        start++;
    }
    for (int i = start; i < w->depth; i++)
    {
        size_t len = strlen(out);
        snprintf(out + len, size - len, "%s -> ", w->path[i]->m.name);
    }
    size_t len = strlen(out);
    snprintf(out + len, size - len, "%s", again->m.name);
}

/* Busca em profundidade: as dependências entram no plano antes do pacote. */
static int visit(struct walk* w, const struct pkg_sync_entry* e)
{
    if (plan_has(w->plan, e))
    {
        return PKG_OK;
    }
    for (int i = 0; i < w->depth; i++)
    {
        if (w->path[i] == e)
        {
            char cycle[256];
            describe_cycle(w, e, cycle, sizeof(cycle));
            return pkg_fail(PKG_EDEPEND, "dependencia circular: %s", cycle);
        }
    }
    if (w->depth == RESOLVE_DEPTH_MAX)
    {
        return pkg_fail(PKG_EDEPEND, "cadeia de dependencias mais longa que %d", RESOLVE_DEPTH_MAX);
    }

    w->path[w->depth++] = e;
    int res = PKG_OK;
    for (int i = 0; res == PKG_OK && i < e->m.depends.count; i++)
    {
        struct pkg_dep dep;
        if (pkg_dep_parse(e->m.depends.items[i], &dep) != PKG_OK)
        {
            continue;   /* o manifesto já foi validado ao ler o índice */
        }
        if (pkg_installed_provider(w->installed, &dep, -1) >= 0 || plan_satisfies(w->plan, &dep))
        {
            continue;
        }
        const struct pkg_sync_entry* provider = pkg_sync_provider(w->sync, &dep);
        int installed = provider ? pkg_installed_find(w->installed, provider->m.name) : -1;
        if (!provider)
        {
            res = pkg_fail(PKG_EDEPEND, "'%s' precisa de '%s', que nenhum repositorio tem", e->m.name,
                           e->m.depends.items[i]);
        }
        else if (installed >= 0 &&
                 pkg_vercmp(provider->m.version, w->installed->items[installed].m.version) <= 0)
        {
            /* só serviria voltando de versão: isso nunca é automático */
            res = pkg_fail(PKG_EDEPEND, "'%s' precisa de '%s'; o instalado e %s %s", e->m.name,
                           e->m.depends.items[i], provider->m.name,
                           w->installed->items[installed].m.version);
        }
        else
        {
            res = visit(w, provider);
        }
    }
    w->depth--;
    if (res != PKG_OK)
    {
        return res;
    }
    return plan_append(w->plan, e, pkg_installed_find(w->installed, e->m.name) >= 0);
}

int pkg_plan_add(struct pkg_plan* plan, const struct pkg_sync* sync,
                 const struct pkg_installed* installed, const char* name)
{
    int index = pkg_installed_find(installed, name);
    if (index >= 0)
    {
        return pkg_fail(PKG_EEXIST, "'%s' ja esta instalado (versao %s)", name,
                        installed->items[index].m.version);
    }
    const struct pkg_sync_entry* e = pkg_sync_find(sync, name);
    if (!e)
    {
        /* "pkg install sh": alguém que forneça sh */
        struct pkg_dep dep = { .op = PKG_DEP_ANY };
        snprintf(dep.name, sizeof(dep.name), "%s", name);
        e = pkg_sync_provider(sync, &dep);
    }
    if (!e)
    {
        return pkg_fail(PKG_ENOENT, "nenhum repositorio tem o pacote '%s'", name);
    }
    struct walk w = { .plan = plan, .sync = sync, .installed = installed };
    return visit(&w, e);
}

int pkg_plan_upgrade(struct pkg_plan* plan, const struct pkg_sync* sync,
                     const struct pkg_installed* installed, const char* name)
{
    int index = pkg_installed_find(installed, name);
    if (index < 0)
    {
        return pkg_fail(PKG_ENOENT, "'%s' nao esta instalado", name);
    }
    const struct pkg_sync_entry* e = pkg_sync_find(sync, name);   /* vale o 1º repositório */
    if (!e)
    {
        return pkg_fail(PKG_ENOENT, "nenhum repositorio tem o pacote '%s'", name);
    }
    if (pkg_vercmp(e->m.version, installed->items[index].m.version) <= 0)
    {
        return pkg_fail(PKG_EEXIST, "'%s' ja esta na versao mais nova (%s)", name,
                        installed->items[index].m.version);
    }
    struct walk w = { .plan = plan, .sync = sync, .installed = installed };
    return visit(&w, e);
}

/* Algum pacote de @p plan (fora o de índice @p skip) satisfaz @p dep? */
static const struct pkg_sync_entry* plan_provider(const struct pkg_plan* plan, const struct pkg_dep* dep,
                                                  int skip)
{
    for (int i = 0; i < plan->count; i++)
    {
        if (i != skip && pkg_satisfies(&plan->items[i].e->m, dep))
        {
            return plan->items[i].e;
        }
    }
    return NULL;
}

/* O instalado @p name sai no estado final (o plano o atualiza)? */
static bool replaced(const struct pkg_plan* plan, const char* name)
{
    for (int i = 0; i < plan->count; i++)
    {
        if (plan->items[i].upgrade && strcmp(plan->items[i].e->m.name, name) == 0)
        {
            return true;
        }
    }
    return false;
}

/* @p dep é satisfeita no estado final por alguém que não seja @p self? */
static bool final_satisfies(const struct pkg_plan* plan, const struct pkg_installed* installed,
                            const struct pkg_dep* dep, const char* self)
{
    for (int i = 0; i < plan->count; i++)
    {
        const struct pkg_manifest* m = &plan->items[i].e->m;
        if (strcmp(m->name, self) != 0 && pkg_satisfies(m, dep))
        {
            return true;
        }
    }
    for (int i = 0; i < installed->count; i++)
    {
        const struct pkg_manifest* m = &installed->items[i].m;
        if (strcmp(m->name, self) != 0 && !replaced(plan, m->name) && pkg_satisfies(m, dep))
        {
            return true;
        }
    }
    return false;
}

int pkg_plan_check(const struct pkg_plan* plan, const struct pkg_installed* installed,
                   const struct pkg_options* opts)
{
    for (int i = 0; i < plan->count; i++)
    {
        const struct pkg_manifest* m = &plan->items[i].e->m;
        if (opts && opts->arch && strcmp(m->arch, opts->arch) != 0)
        {
            return pkg_fail(PKG_EINCOMPATIBLE, "'%s' e para %s; este sistema e %s", m->name, m->arch,
                            opts->arch);
        }
        if (opts && opts->abi > 0 && m->abi > opts->abi)
        {
            return pkg_fail(PKG_EINCOMPATIBLE, "'%s' precisa da ABI %d; este sistema tem a %d", m->name,
                            m->abi, opts->abi);
        }

        for (int d = 0; d < m->depends.count; d++)
        {
            struct pkg_dep dep;
            if (pkg_dep_parse(m->depends.items[d], &dep) == PKG_OK &&
                !final_satisfies(plan, installed, &dep, m->name))
            {
                return pkg_fail(PKG_EDEPEND, "'%s' precisa de '%s', que o plano deixaria sem ninguem",
                                m->name, m->depends.items[d]);
            }
        }

        for (int c = 0; c < m->conflicts.count; c++)
        {
            struct pkg_dep conflict;
            if (pkg_dep_parse(m->conflicts.items[c], &conflict) != PKG_OK)
            {
                continue;
            }
            for (int p = 0; p < installed->count; p++)
            {
                const struct pkg_manifest* other = &installed->items[p].m;
                if (strcmp(other->name, m->name) != 0 && !replaced(plan, other->name) &&
                    pkg_satisfies(other, &conflict))
                {
                    return pkg_fail(PKG_ECONFLICT, "'%s' conflita com '%s', que esta instalado", m->name,
                                    other->name);
                }
            }
            const struct pkg_sync_entry* other = plan_provider(plan, &conflict, i);
            if (other)
            {
                return pkg_fail(PKG_ECONFLICT, "'%s' e '%s' estao no plano e conflitam", m->name,
                                other->m.name);
            }
        }
        for (int p = 0; p < installed->count; p++)
        {
            const struct pkg_manifest* other = &installed->items[p].m;
            if (strcmp(other->name, m->name) == 0 || replaced(plan, other->name))
            {
                continue;   /* a versão que sai não conta */
            }
            for (int c = 0; c < other->conflicts.count; c++)
            {
                struct pkg_dep conflict;
                if (pkg_dep_parse(other->conflicts.items[c], &conflict) == PKG_OK &&
                    pkg_satisfies(m, &conflict))
                {
                    return pkg_fail(PKG_ECONFLICT, "'%s', que esta instalado, conflita com '%s'",
                                    other->name, m->name);
                }
            }
        }
    }

    /* Quem fica como está e estava satisfeito continua satisfeito? (Uma
     * dependência que já estava quebrada antes não é culpa deste plano.) */
    for (int p = 0; p < installed->count; p++)
    {
        const struct pkg_manifest* other = &installed->items[p].m;
        if (replaced(plan, other->name))
        {
            continue;
        }
        for (int d = 0; d < other->depends.count; d++)
        {
            struct pkg_dep dep;
            if (pkg_dep_parse(other->depends.items[d], &dep) == PKG_OK &&
                pkg_installed_provider(installed, &dep, p) >= 0 &&
                !final_satisfies(plan, installed, &dep, other->name))
            {
                return pkg_fail(PKG_EDEPEND, "o plano quebraria '%s', que precisa de '%s'", other->name,
                                other->depends.items[d]);
            }
        }
    }
    return PKG_OK;
}
