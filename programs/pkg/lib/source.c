#include "source.h"
#include "os.h"

static int copy_local(const char* from, const char* dest, char sha256[PKG_SHA256_HEX], uint32_t* size)
{
    FILE* in = fopen(from, "rb");
    if (!in)
    {
        return pkg_fail(PKG_ENOENT, "nao foi possivel abrir %s", from);
    }
    FILE* out = fopen(dest, "wb");
    if (!out)
    {
        fclose(in);
        return pkg_fail(PKG_EIO, "nao foi possivel criar %s", dest);
    }

    static uint8_t buf[4096];
    struct pkg_sha256 ctx;
    pkg_sha256_init(&ctx);
    uint32_t total = 0;
    int res = PKG_OK;
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
    {
        pkg_sha256_update(&ctx, buf, n);
        total += (uint32_t)n;
        if (fwrite(buf, 1, n, out) != n)
        {
            res = pkg_fail(PKG_EIO, "erro gravando %s", dest);
            break;
        }
    }
    if (res == PKG_OK && ferror(in))
    {
        res = pkg_fail(PKG_EIO, "erro lendo %s", from);
    }
    fclose(in);
    if (fclose(out) != 0 && res == PKG_OK)
    {
        res = pkg_fail(PKG_EIO, "erro gravando %s", dest);
    }
    if (res != PKG_OK)
    {
        pkg_os_remove(dest);
        return res;
    }

    if (sha256)
    {
        uint8_t digest[32];
        pkg_sha256_final(&ctx, digest);
        pkg_sha256_hex(digest, sha256);
    }
    if (size)
    {
        *size = total;
    }
    return PKG_OK;
}

int pkg_source_fetch(const char* origin, const char* name, const char* dest,
                     char sha256[PKG_SHA256_HEX], uint32_t* size)
{
    if (strstr(origin, "://"))
    {
        return pkg_fail(PKG_EUNSUPPORTED, "origem '%s': por enquanto so diretorios locais "
                        "(tftp:// e http:// chegam com a rede)", origin);
    }
    char from[PKG_PATH_MAX];
    int res = pkg_path_join(from, sizeof(from), origin, name);
    return res == PKG_OK ? copy_local(from, dest, sha256, size) : res;
}
