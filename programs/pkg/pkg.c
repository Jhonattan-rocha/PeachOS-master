/*
 * pkg — gerenciador de pacotes do PeachOS.
 *
 * Este arquivo é só a interface de linha de comando; o trabalho está na
 * libpkg (lib/). O mesmo código compila para o PeachOS e para o Linux
 * (PEACHOS_HOST), onde é usado com --root para montar a imagem de disco.
 *
 * Desenho: docs/design/gerenciador-de-pacotes.md
 * Formatos: docs/conceitos/08-pacotes.md
 */

#include "lib/pkg.h"
#include "lib/db.h"
#include "lib/package.h"
#include "lib/version.h"

#ifdef PEACHOS_HOST
#define DEFAULT_ROOT NULL   /* no Linux a raiz é obrigatória (--root) */
#else
#define DEFAULT_ROOT "0:/"
#endif

static const char* root = DEFAULT_ROOT;

static int usage(void)
{
    printf("uso: pkg [--root DIR] COMANDO [argumentos]\n"
           "\n"
           "  info ARQUIVO.pkg     mostra o manifesto e os arquivos de um pacote\n"
           "  verify ARQUIVO.pkg   confere a estrutura e o SHA-256 de cada arquivo\n"
           "  list                 lista os pacotes instalados\n"
           "  vercmp A B           compara duas versoes (imprime -1, 0 ou 1)\n"
           "  help                 esta ajuda\n");
    return 2;
}

static int report(int error)
{
    const char* detail = pkg_error_detail();
    if (detail[0])
    {
        printf("pkg: %s: %s\n", pkg_strerror(error), detail);
    }
    else
    {
        printf("pkg: %s\n", pkg_strerror(error));
    }
    return 1;
}

static void print_list(const char* label, const struct pkg_list* list)
{
    for (int i = 0; i < list->count; i++)
    {
        printf("%-13s %s\n", i == 0 ? label : "", list->items[i]);
    }
}

static int cmd_info(int argc, char** argv)
{
    if (argc != 1)
    {
        return usage();
    }
    struct pkg_package pkg;
    int res = pkg_package_open(argv[0], &pkg);
    if (res != PKG_OK)
    {
        return report(res);
    }

    const struct pkg_manifest* m = &pkg.manifest;
    printf("Nome          %s\n", m->name);
    printf("Versao        %s\n", m->version);
    if (m->description[0])
    {
        printf("Descricao     %s\n", m->description);
    }
    printf("Arquitetura   %s (ABI %d)\n", m->arch, m->abi);
    if (m->license[0])
    {
        printf("Licenca       %s\n", m->license);
    }
    print_list("Depende de", &m->depends);
    print_list("Conflita com", &m->conflicts);
    print_list("Fornece", &m->provides);

    uint32_t total = 0;
    printf("Arquivos:\n");
    for (int i = 0; i < pkg.files.count; i++)
    {
        const struct pkg_file_entry* e = &pkg.files.items[i];
        if (e->is_dir)
        {
            printf("  %10s  %s/\n", "", e->path);
        }
        else
        {
            printf("  %10u  %s\n", (unsigned)e->size, e->path);
            total += e->size;
        }
    }
    printf("Total: %u bytes\n", (unsigned)total);
    pkg_package_close(&pkg);
    return 0;
}

static int cmd_verify(int argc, char** argv)
{
    if (argc != 1)
    {
        return usage();
    }
    int res = pkg_package_verify(argv[0]);
    if (res != PKG_OK)
    {
        return report(res);
    }
    printf("%s: ok\n", argv[0]);
    return 0;
}

static int list_visit(const char* name, void* ctx)
{
    struct pkg_db* db = ctx;
    struct pkg_manifest m;
    if (pkg_db_get(db, name, &m) == PKG_OK)
    {
        printf("%-24s %s\n", m.name, m.version);
        pkg_manifest_free(&m);
    }
    else
    {
        printf("%-24s (registro ilegivel: %s)\n", name, pkg_error_detail());
    }
    return 0;
}

static int cmd_list(int argc, char** argv)
{
    if (argc != 0)
    {
        return usage();
    }
    struct pkg_db db;
    int res = pkg_db_open(&db, root, false);
    if (res == PKG_ENOENT)
    {
        printf("nenhum pacote instalado (sem banco em %sVAR/LIB/PKG)\n", root);
        return 0;
    }
    if (res != PKG_OK)
    {
        return report(res);
    }
    return pkg_db_list(&db, list_visit, &db) < 0 ? 1 : 0;
}

static int cmd_vercmp(int argc, char** argv)
{
    if (argc != 2)
    {
        return usage();
    }
    printf("%d\n", pkg_vercmp(argv[0], argv[1]));
    return 0;
}

int main(int argc, char** argv)
{
    int i = 1;
    if (i + 1 < argc && strcmp(argv[i], "--root") == 0)
    {
        root = argv[i + 1];
        i += 2;
    }
    if (i >= argc || strcmp(argv[i], "help") == 0)
    {
        return usage();
    }

    const char* command = argv[i++];
    if (strcmp(command, "vercmp") == 0)
    {
        return cmd_vercmp(argc - i, argv + i);
    }
    if (!root)
    {
        printf("pkg: no Linux, informe a raiz com --root DIR\n");
        return 2;
    }

    if (strcmp(command, "info") == 0)
    {
        return cmd_info(argc - i, argv + i);
    }
    if (strcmp(command, "verify") == 0)
    {
        return cmd_verify(argc - i, argv + i);
    }
    if (strcmp(command, "list") == 0)
    {
        return cmd_list(argc - i, argv + i);
    }
    printf("pkg: comando desconhecido '%s'\n", command);
    return usage();
}
