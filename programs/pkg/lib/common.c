#include "pkg.h"
#include <stdarg.h>

static char detail[512];

const char* pkg_strerror(int error)
{
    switch (error)
    {
    case PKG_OK:           return "sucesso";
    case PKG_ENOMEM:       return "memoria insuficiente";
    case PKG_EIO:          return "erro de leitura/escrita";
    case PKG_ENOENT:       return "nao encontrado";
    case PKG_EFORMAT:      return "formato invalido";
    case PKG_EUNSUPPORTED: return "formato mais novo que este pkg";
    case PKG_EINVAL:       return "valor invalido";
    case PKG_ECHECKSUM:    return "checksum nao confere";
    case PKG_EEXIST:       return "ja existe";
    case PKG_ECONFLICT:    return "conflito";
    case PKG_EPATH:        return "caminho invalido no pacote";
    case PKG_EDEPEND:      return "dependencia";
    case PKG_EPERM:        return "operacao recusada";
    case PKG_EINCOMPATIBLE: return "incompativel com este sistema";
    default:               return "erro desconhecido";
    }
}

int pkg_fail_wrap(int error, const char* fmt, ...)
{
    /* O detalhe anterior é copiado antes: formatar em cima dele mesmo
     * (vsnprintf com origem = destino) seria comportamento indefinido. */
    char previous[sizeof(detail)];
    snprintf(previous, sizeof(previous), "%s", detail);
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    /* ": anterior", cortado se não couber */
    if (previous[0] && n >= 0 && (size_t)n + 3 < sizeof(detail))
    {
        size_t pos = (size_t)n;
        detail[pos++] = ':';
        detail[pos++] = ' ';
        size_t len = strlen(previous);
        size_t room = sizeof(detail) - pos - 1;
        if (len > room)
        {
            len = room;
        }
        memcpy(detail + pos, previous, len);
        detail[pos + len] = '\0';
    }
    return error;
}

const char* pkg_error_detail(void)
{
    return detail;
}

int pkg_fail(int error, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    return error;
}

bool pkg_path_safe(const char* relative)
{
    size_t len = strlen(relative);
    if (len == 0 || len > PKG_PATH_MAX - 64 || relative[0] == '/' || strchr(relative, '\\') ||
        strchr(relative, ':'))
    {
        return false;
    }

    const char* part = relative;
    while (*part)
    {
        size_t n = strcspn(part, "/");
        if (n == 0 || (n == 1 && part[0] == '.') || (n == 2 && part[0] == '.' && part[1] == '.'))
        {
            return false;   /* "a//b", "./a", "a/../b" */
        }
        for (size_t i = 0; i < n; i++)
        {
            if ((unsigned char)part[i] < 0x20)
            {
                return false;
            }
        }
        part += n;
        if (*part == '/')
        {
            part++;
            if (*part == '\0')
            {
                return true;   /* "DIR/" (diretório) é aceito */
            }
        }
    }
    return true;
}

int pkg_path_join(char* out, size_t size, const char* root, const char* relative)
{
    size_t root_len = strlen(root);
    const char* sep = (root_len && root[root_len - 1] == '/') ? "" : "/";
    while (*relative == '/')
    {
        relative++;
    }
    int n = snprintf(out, size, "%s%s%s", root, sep, relative);
    if (n < 0 || (size_t)n >= size)
    {
        return pkg_fail(PKG_EINVAL, "caminho longo demais: %s%s", root, relative);
    }
    return PKG_OK;
}
