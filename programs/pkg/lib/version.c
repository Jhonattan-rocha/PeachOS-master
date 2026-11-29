/*
 * Comparação de versões — porte do vercmp do pacman (lib/libalpm/version.c).
 *
 * A versão é quebrada em trechos só de dígitos ou só de letras, separados
 * por qualquer outra coisa. Trechos numéricos comparam como números
 * (1.10 > 1.9), trechos de letras como texto, e um número no mesmo ponto
 * que letras é mais novo (1.0.1 > 1.0.a). No final, sobrar letras significa
 * pré-lançamento (1.0rc < 1.0).
 */

#include "version.h"

static int sign(int value)
{
    return (value > 0) - (value < 0);
}

/* Compara trechos de tamanhos possivelmente diferentes como strcmp faria. */
static int segment_compare(const char* a, size_t alen, const char* b, size_t blen)
{
    size_t n = alen < blen ? alen : blen;
    int rc = memcmp(a, b, n);
    if (rc)
    {
        return sign(rc);
    }
    return alen == blen ? 0 : (alen < blen ? -1 : 1);
}

static int rpmvercmp(const char* a, const char* b)
{
    if (strcmp(a, b) == 0)
    {
        return 0;
    }

    const char* one = a;
    const char* two = b;
    const char* sep1 = a;   /* onde começaram os separadores atuais */
    const char* sep2 = b;

    while (*one && *two)
    {
        while (*one && !isalnum((unsigned char)*one))
        {
            one++;
        }
        while (*two && !isalnum((unsigned char)*two))
        {
            two++;
        }
        if (!*one || !*two)
        {
            break;
        }
        if ((one - sep1) != (two - sep2))   /* separadores de tamanhos diferentes */
        {
            return (one - sep1) < (two - sep2) ? -1 : 1;
        }

        const char* end1 = one;
        const char* end2 = two;
        bool numeric = isdigit((unsigned char)*one);
        if (numeric)
        {
            while (isdigit((unsigned char)*end1))
            {
                end1++;
            }
            while (isdigit((unsigned char)*end2))
            {
                end2++;
            }
        }
        else
        {
            while (isalpha((unsigned char)*end1))
            {
                end1++;
            }
            while (isalpha((unsigned char)*end2))
            {
                end2++;
            }
        }

        if (two == end2)
        {
            return numeric ? 1 : -1;   /* tipos diferentes: número vence letras */
        }

        if (numeric)
        {
            while (one < end1 && *one == '0')
            {
                one++;
            }
            while (two < end2 && *two == '0')
            {
                two++;
            }
            size_t l1 = (size_t)(end1 - one);
            size_t l2 = (size_t)(end2 - two);
            if (l1 != l2)
            {
                return l1 > l2 ? 1 : -1;   /* mais dígitos = número maior */
            }
        }

        int rc = segment_compare(one, (size_t)(end1 - one), two, (size_t)(end2 - two));
        if (rc)
        {
            return rc;
        }

        one = sep1 = end1;
        two = sep2 = end2;
    }

    if (!*one && !*two)
    {
        return 0;
    }
    /* Sobrar letras nunca vence ficar vazio: 1.0rc < 1.0. */
    if ((!*one && !isalpha((unsigned char)*two)) || isalpha((unsigned char)*one))
    {
        return -1;
    }
    return 1;
}

struct evr
{
    char buf[PKG_VERSION_MAX + 1];
    const char* epoch;
    const char* version;
    const char* release;   /* NULL se não houver */
};

/* "2:1.0-3" → época "2", versão "1.0", revisão "3". */
static void parse_evr(const char* text, struct evr* out)
{
    snprintf(out->buf, sizeof(out->buf), "%s", text);
    char* s = out->buf;
    while (*s && isdigit((unsigned char)*s))
    {
        s++;
    }
    char* dash = strrchr(s, '-');

    if (*s == ':')
    {
        *s++ = '\0';
        out->epoch = out->buf[0] ? out->buf : "0";
        out->version = s;
    }
    else
    {
        out->epoch = "0";
        out->version = out->buf;
    }
    if (dash)
    {
        *dash = '\0';
        out->release = dash + 1;
    }
    else
    {
        out->release = NULL;
    }
}

int pkg_vercmp(const char* a, const char* b)
{
    if (strcmp(a, b) == 0)
    {
        return 0;
    }

    static struct evr x, y;   /* fora da pilha: a libpkg também roda em processos com pilha pequena */
    parse_evr(a, &x);
    parse_evr(b, &y);

    int res = rpmvercmp(x.epoch, y.epoch);
    if (res == 0)
    {
        res = rpmvercmp(x.version, y.version);
        if (res == 0 && x.release && y.release)
        {
            res = rpmvercmp(x.release, y.release);
        }
    }
    return res;
}

bool pkg_name_valid(const char* name)
{
    size_t len = strlen(name);
    if (len == 0 || len > PKG_NAME_MAX || !(islower((unsigned char)name[0]) || isdigit((unsigned char)name[0])))
    {
        return false;
    }
    for (size_t i = 0; i < len; i++)
    {
        unsigned char c = (unsigned char)name[i];
        if (!(islower(c) || isdigit(c) || strchr("+._-", c)))
        {
            return false;
        }
    }
    return true;
}

static bool version_char(unsigned char c)
{
    return isalnum(c) || strchr("._+~", c);
}

/* [época:]versão[-revisão]; revisão obrigatória em versões de pacote. */
static bool version_valid(const char* v, bool require_release)
{
    size_t len = strlen(v);
    if (len == 0 || len > PKG_VERSION_MAX)
    {
        return false;
    }

    const char* p = v;
    const char* colon = strchr(v, ':');
    if (colon)
    {
        if (colon == v)
        {
            return false;
        }
        for (; p < colon; p++)
        {
            if (!isdigit((unsigned char)*p))
            {
                return false;
            }
        }
        p++;
    }

    const char* dash = strchr(p, '-');
    if (!dash && require_release)
    {
        return false;
    }
    const char* version_end = dash ? dash : p + strlen(p);
    if (version_end == p)
    {
        return false;
    }
    for (const char* q = p; q < version_end; q++)
    {
        if (!version_char((unsigned char)*q))
        {
            return false;
        }
    }
    if (!dash)
    {
        return true;
    }

    /* revisão: dígitos, opcionalmente ".dígitos" */
    const char* r = dash + 1;
    if (!isdigit((unsigned char)*r))
    {
        return false;
    }
    while (isdigit((unsigned char)*r))
    {
        r++;
    }
    if (*r == '.')
    {
        r++;
        if (!isdigit((unsigned char)*r))
        {
            return false;
        }
        while (isdigit((unsigned char)*r))
        {
            r++;
        }
    }
    return *r == '\0';
}

bool pkg_version_valid(const char* version)
{
    return version_valid(version, true);
}

int pkg_dep_parse(const char* text, struct pkg_dep* out)
{
    memset(out, 0, sizeof(*out));
    size_t name_len = strcspn(text, "<>=");
    if (name_len == 0 || name_len > PKG_NAME_MAX)
    {
        return pkg_fail(PKG_EINVAL, "dependencia invalida: '%s'", text);
    }
    memcpy(out->name, text, name_len);
    out->name[name_len] = '\0';
    if (!pkg_name_valid(out->name))
    {
        return pkg_fail(PKG_EINVAL, "nome invalido na dependencia: '%s'", text);
    }

    const char* op = text + name_len;
    if (*op == '\0')
    {
        out->op = PKG_DEP_ANY;
        return PKG_OK;
    }

    static const struct { const char* text; enum pkg_dep_op op; } ops[] = {
        { ">=", PKG_DEP_GE }, { "<=", PKG_DEP_LE }, { ">", PKG_DEP_GT },
        { "<", PKG_DEP_LT },  { "=", PKG_DEP_EQ },
    };
    for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); i++)
    {
        size_t len = strlen(ops[i].text);
        if (strncmp(op, ops[i].text, len) == 0)
        {
            const char* version = op + len;
            if (!version_valid(version, false))
            {
                return pkg_fail(PKG_EINVAL, "versao invalida na dependencia: '%s'", text);
            }
            out->op = ops[i].op;
            snprintf(out->version, sizeof(out->version), "%s", version);
            return PKG_OK;
        }
    }
    return pkg_fail(PKG_EINVAL, "operador invalido na dependencia: '%s'", text);
}

bool pkg_dep_satisfied(const struct pkg_dep* dep, const char* version)
{
    if (dep->op == PKG_DEP_ANY)
    {
        return true;
    }
    int cmp = pkg_vercmp(version, dep->version);
    switch (dep->op)
    {
    case PKG_DEP_EQ: return cmp == 0;
    case PKG_DEP_LT: return cmp < 0;
    case PKG_DEP_LE: return cmp <= 0;
    case PKG_DEP_GT: return cmp > 0;
    case PKG_DEP_GE: return cmp >= 0;
    default:         return true;
    }
}
