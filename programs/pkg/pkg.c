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
#include "lib/repo.h"
#include "lib/sync.h"
#include "lib/transaction.h"
#include "lib/version.h"
#include "peachos/syscall.h"   /* PEACHOS_ABI_VERSION */

#ifdef PEACHOS_HOST
#define DEFAULT_ROOT NULL   /* no Linux a raiz é obrigatória (--root) */
#else
#include "peachos.h"        /* uname */
#define DEFAULT_ROOT "0:/"
#endif

static const char* root = DEFAULT_ROOT;
static bool force;
static int interrupt_after;   /* --interrupt-after N: só para testes */

static int usage(void)
{
    printf("uso: pkg [--root DIR] COMANDO [argumentos]\n"
           "\n"
           "  update                         atualiza os indices dos repositorios\n"
           "  install NOME|ARQUIVO.pkg...    instala (de um repositorio, com as\n"
           "                                 dependencias, ou de um arquivo)\n"
           "  upgrade [NOME|ARQUIVO.pkg...]  atualiza (sem nomes: tudo o que os\n"
           "                                 repositorios tem mais novo)\n"
           "  remove NOME [--force]          remove um pacote instalado\n"
           "  list                           lista os pacotes instalados\n"
           "  search [TEXTO]                 procura nos repositorios\n"
           "  info NOME|ARQUIVO.pkg          mostra o manifesto\n"
           "  files NOME                     arquivos de um pacote instalado\n"
           "  owns CAMINHO                   qual pacote instalou o arquivo\n"
           "  check [NOME]                   confere os arquivos instalados\n"
           "  verify ARQUIVO.pkg             confere um pacote sem instalar\n"
           "  vercmp A B                     compara versoes (-1, 0 ou 1)\n"
           "\n"
           "--force: no install, sobrescreve arquivos sem dono; no remove,\n"
           "remove mesmo pacote essencial ou do qual outros dependem; no\n"
           "upgrade de um arquivo, aceita versao igual ou mais antiga.\n"
           "--interrupt-after N (testes): simula queda de energia no passo N.\n");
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

static void print_notice(const char* message, void* ctx)
{
    printf("pkg: %s\n", message);
}

/* Arquitetura e ABI: no PeachOS, pergunta ao kernel que está rodando
 * (decisão D10); no Linux, montando a imagem, vale a deste código-fonte. */
static struct pkg_options system_options(void)
{
    struct pkg_options opts = { .force = force, .notice = print_notice };
#ifdef PEACHOS_HOST
    opts.arch = "i686";
    opts.abi = PEACHOS_ABI_VERSION;
#else
    static struct peachos_uname u;
    if (uname(&u) == 0)
    {
        opts.arch = u.machine;
        opts.abi = (int)u.abi_version;
    }
    else
    {
        opts.arch = "i686";
        opts.abi = PEACHOS_ABI_VERSION;
    }
#endif
    return opts;
}

/* Abre o banco e termina qualquer operação que uma queda interrompeu. */
static int open_db(struct pkg_db* db, bool create)
{
    int res = pkg_db_open(db, root, create);
    if (res == PKG_OK)
    {
        struct pkg_options opts = system_options();
        int recovered = pkg_recover(db, &opts);
        res = recovered < 0 ? recovered : PKG_OK;
    }
    return res;
}

static void print_list(const char* label, const struct pkg_list* list)
{
    for (int i = 0; i < list->count; i++)
    {
        printf("%-13s %s\n", i == 0 ? label : "", list->items[i]);
    }
}

static void print_manifest(const struct pkg_manifest* m)
{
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
    if (m->url[0])
    {
        printf("URL           %s\n", m->url);
    }
    if (m->essential)
    {
        printf("Essencial     sim\n");
    }
    print_list("Depende de", &m->depends);
    print_list("Conflita com", &m->conflicts);
    print_list("Fornece", &m->provides);
    print_list("Configuracao", &m->backups);
}

/* "hello" é um pacote instalado; "0:/VAR/CACHE/PKG/hello.pkg", um arquivo. */
static bool looks_like_file(const char* arg)
{
    return !pkg_name_valid(arg) || strchr(arg, '/') || strchr(arg, ':');
}

/* info de um pacote que não está instalado: o que o repositório diz. */
static int info_available(struct pkg_db* db, const char* name)
{
    struct pkg_sync sync;
    int res = pkg_sync_load(db, &sync);
    const struct pkg_sync_entry* e = res == PKG_OK ? pkg_sync_find(&sync, name) : NULL;
    if (!e)
    {
        if (res == PKG_OK)
        {
            pkg_sync_free(&sync);
        }
        return report(pkg_fail(PKG_ENOENT, "'%s' nao esta instalado nem em nenhum repositorio", name));
    }
    print_manifest(&e->m);
    printf("Repositorio   %s (%s, %u bytes)\n", sync.repos.items[e->repo].name, e->file, (unsigned)e->size);
    printf("Instalado     nao (pkg install %s)\n", name);
    pkg_sync_free(&sync);
    return 0;
}

static int info_installed(const char* name)
{
    struct pkg_db db;
    struct pkg_manifest m;
    struct pkg_filelist files;
    int res = open_db(&db, false);
    if (res == PKG_OK)
    {
        res = pkg_db_get(&db, name, &m);
        if (res == PKG_ENOENT)
        {
            return info_available(&db, name);
        }
    }
    if (res != PKG_OK)
    {
        return report(res);
    }
    print_manifest(&m);
    if (pkg_db_files(&db, name, &files) == PKG_OK)
    {
        uint32_t total = 0;
        for (int i = 0; i < files.count; i++)
        {
            total += files.items[i].size;
        }
        printf("Instalado     %d itens, %u bytes (pkg files %s)\n", files.count, (unsigned)total, name);
        pkg_filelist_free(&files);
    }
    pkg_manifest_free(&m);
    return 0;
}

static int cmd_info(int argc, char** argv)
{
    if (argc != 1)
    {
        return usage();
    }
    if (!looks_like_file(argv[0]))
    {
        return info_installed(argv[0]);
    }

    struct pkg_package pkg;
    int res = pkg_package_open(argv[0], &pkg);
    if (res != PKG_OK)
    {
        return report(res);
    }
    print_manifest(&pkg.manifest);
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

static int collect_visit(const char* name, void* ctx)
{
    return pkg_list_add(ctx, name) == PKG_OK ? 0 : 1;
}

/* Nomes dos instalados em ordem alfabética (o FAT devolve na ordem em que
 * foram criados; poucos itens, então inserção basta). */
static int installed_names(struct pkg_db* db, struct pkg_list* names)
{
    memset(names, 0, sizeof(*names));
    int res = pkg_db_list(db, collect_visit, names);
    if (res != 0)
    {
        pkg_list_free(names);
        return res < 0 ? res : pkg_fail(PKG_ENOMEM, "sem memoria");
    }
    for (int i = 1; i < names->count; i++)
    {
        char* item = names->items[i];
        int j = i;
        for (; j > 0 && strcmp(names->items[j - 1], item) > 0; j--)
        {
            names->items[j] = names->items[j - 1];
        }
        names->items[j] = item;
    }
    return PKG_OK;
}

static int cmd_list(int argc, char** argv)
{
    if (argc != 0)
    {
        return usage();
    }
    struct pkg_db db;
    int res = open_db(&db, false);
    if (res == PKG_ENOENT)
    {
        printf("nenhum pacote instalado (sem banco em %sVAR/LIB/PKG)\n", root);
        return 0;
    }
    struct pkg_list names;
    if (res == PKG_OK) res = installed_names(&db, &names);
    if (res != PKG_OK)
    {
        return report(res);
    }
    for (int i = 0; i < names.count; i++)
    {
        struct pkg_manifest m;
        if (pkg_db_get(&db, names.items[i], &m) == PKG_OK)
        {
            printf("%-20s %-12s %s\n", m.name, m.version, m.description);
            pkg_manifest_free(&m);
        }
        else
        {
            printf("%-20s (registro ilegivel: %s)\n", names.items[i], pkg_error_detail());
        }
    }
    pkg_list_free(&names);
    return 0;
}

static int install_file(struct pkg_db* db, const char* path, const struct pkg_options* opts)
{
    int res = pkg_install(db, path, opts);
    if (res != PKG_OK)
    {
        return res;
    }
    struct pkg_package pkg;
    if (pkg_package_open(path, &pkg) == PKG_OK)
    {
        printf("%s %s instalado\n", pkg.manifest.name, pkg.manifest.version);
        pkg_package_close(&pkg);
    }
    return PKG_OK;
}

/* pkg install frase 0:/TMP/meu.pkg: nomes vêm dos repositórios (com as
 * dependências), caminhos são arquivos. Para no primeiro erro. */
static int cmd_install(int argc, char** argv)
{
    if (argc < 1)
    {
        return usage();
    }
    struct pkg_db db;
    struct pkg_options opts = system_options();
    opts.interrupt_after = interrupt_after;
    int res = pkg_db_open(&db, root, true);
    for (int i = 0; res == PKG_OK && i < argc; i++)
    {
        res = looks_like_file(argv[i]) ? install_file(&db, argv[i], &opts)
                                       : pkg_sync_install(&db, argv[i], &opts);
    }
    return res == PKG_OK ? 0 : report(res);
}

/* pkg upgrade: sem argumentos, tudo; nomes vêm dos repositórios (num plano
 * só); arquivos atualizam direto. */
static int cmd_upgrade(int argc, char** argv)
{
    struct pkg_db db;
    struct pkg_options opts = system_options();
    opts.interrupt_after = interrupt_after;
    int res = pkg_db_open(&db, root, false);

    char* names[16];
    int count = 0;
    for (int i = 0; res == PKG_OK && i < argc; i++)
    {
        if (!looks_like_file(argv[i]))
        {
            names[count++] = argv[i];
            continue;
        }
        res = pkg_upgrade(&db, argv[i], &opts);
        struct pkg_package pkg;
        if (res == PKG_OK && pkg_package_open(argv[i], &pkg) == PKG_OK)
        {
            printf("%s atualizado para %s\n", pkg.manifest.name, pkg.manifest.version);
            pkg_package_close(&pkg);
        }
    }
    if (res == PKG_OK && (count > 0 || argc == 0))
    {
        res = pkg_sync_upgrade(&db, names, count, &opts);
    }
    return res == PKG_OK ? 0 : report(res);
}

static int cmd_update(int argc, char** argv)
{
    if (argc != 0)
    {
        return usage();
    }
    struct pkg_db db;
    struct pkg_options opts = system_options();
    int res = pkg_db_open(&db, root, true);
    if (res == PKG_OK) res = pkg_update(&db, &opts);
    return res == PKG_OK ? 0 : report(res);
}

static bool contains_text(const char* haystack, const char* needle)
{
    size_t n = strlen(needle);
    for (; *haystack; haystack++)
    {
        if (strncasecmp(haystack, needle, n) == 0)
        {
            return true;
        }
    }
    return n == 0;
}

/* Pacotes dos repositórios cujo nome ou descrição contém o texto. */
static int cmd_search(int argc, char** argv)
{
    if (argc > 1)
    {
        return usage();
    }
    const char* text = argc ? argv[0] : "";
    struct pkg_db db;
    struct pkg_sync sync;
    int res = open_db(&db, true);
    if (res == PKG_OK) res = pkg_sync_load(&db, &sync);
    if (res != PKG_OK)
    {
        return report(res);
    }
    int found = 0;
    for (int i = 0; i < sync.count; i++)
    {
        const struct pkg_manifest* m = &sync.items[i].m;
        if (!contains_text(m->name, text) && !contains_text(m->description, text))
        {
            continue;
        }
        struct pkg_manifest local;
        const char* mark = "";
        char marker[PKG_VERSION_MAX + 24] = "";
        if (pkg_db_get(&db, m->name, &local) == PKG_OK)
        {
            if (strcmp(local.version, m->version) == 0)
            {
                mark = " [instalado]";
            }
            else
            {
                snprintf(marker, sizeof(marker), " [instalado: %s]", local.version);
                mark = marker;
            }
            pkg_manifest_free(&local);
        }
        printf("%s/%s %s%s\n    %s\n", sync.repos.items[sync.items[i].repo].name, m->name, m->version,
               mark, m->description);
        found++;
    }
    pkg_sync_free(&sync);
    if (!found)
    {
        printf("nada encontrado\n");
        return 1;
    }
    return 0;
}

static int cmd_remove(int argc, char** argv)
{
    if (argc != 1)
    {
        return usage();
    }
    struct pkg_db db;
    struct pkg_manifest m;
    struct pkg_options opts = system_options();
    int res = open_db(&db, false);
    if (res == PKG_OK) res = pkg_db_get(&db, argv[0], &m);
    if (res != PKG_OK)
    {
        return report(res);
    }
    char version[PKG_VERSION_MAX + 1];
    snprintf(version, sizeof(version), "%s", m.version);
    pkg_manifest_free(&m);

    opts.interrupt_after = interrupt_after;
    res = pkg_remove(&db, argv[0], &opts);
    if (res != PKG_OK)
    {
        return report(res);
    }
    printf("%s %s removido\n", argv[0], version);
    return 0;
}

static int cmd_files(int argc, char** argv)
{
    if (argc != 1)
    {
        return usage();
    }
    struct pkg_db db;
    struct pkg_manifest m;
    struct pkg_filelist files;
    int res = open_db(&db, false);
    if (res == PKG_OK) res = pkg_db_get(&db, argv[0], &m);   /* "nao esta instalado" */
    if (res != PKG_OK)
    {
        return report(res);
    }
    pkg_manifest_free(&m);
    res = pkg_db_files(&db, argv[0], &files);
    if (res != PKG_OK)
    {
        return report(res);
    }
    for (int i = 0; i < files.count; i++)
    {
        char path[PKG_PATH_MAX];
        pkg_path_join(path, sizeof(path), root, files.items[i].path);
        printf("%s%s\n", path, files.items[i].is_dir ? "/" : "");
    }
    pkg_filelist_free(&files);
    return 0;
}

static int cmd_owns(int argc, char** argv)
{
    if (argc != 1)
    {
        return usage();
    }
    /* Aceita "0:/BIN/x.elf", "/BIN/x.elf" ou "BIN/x.elf". */
    const char* path = argv[0];
    size_t root_len = strlen(root);
    if (strncasecmp(path, root, root_len) == 0)
    {
        path += root_len;
    }
    while (*path == '/')
    {
        path++;
    }

    struct pkg_db db;
    char owner[PKG_NAME_MAX + 1];
    int res = open_db(&db, false);
    if (res == PKG_OK) res = pkg_db_owner(&db, path, owner);
    if (res == PKG_ENOENT)
    {
        printf("nenhum pacote instalou %s\n", argv[0]);
        return 1;
    }
    if (res != PKG_OK)
    {
        return report(res);
    }
    printf("%s pertence a %s\n", argv[0], owner);
    return 0;
}

static void print_problem(const char* package, const char* path, enum pkg_check_problem problem, void* ctx)
{
    static const char* const text[] = {
        [PKG_CHECK_MISSING] = "faltando",
        [PKG_CHECK_TYPE] = "tipo errado (arquivo/diretorio)",
        [PKG_CHECK_MODIFIED] = "modificado",
        [PKG_CHECK_CONFIG] = "configuracao modificada (normal)",
    };
    char full[PKG_PATH_MAX];
    pkg_path_join(full, sizeof(full), root, path);
    printf("%s: %s %s\n", package, full, text[problem]);
}

struct check_ctx
{
    struct pkg_db* db;
    int problems;
    int failed;
};

static int check_visit(const char* name, void* ctx)
{
    struct check_ctx* c = ctx;
    int res = pkg_check(c->db, name, print_problem, NULL);
    if (res < 0)
    {
        report(res);
        c->failed++;
    }
    else
    {
        c->problems += res;
    }
    return 0;
}

static int cmd_check(int argc, char** argv)
{
    if (argc > 1)
    {
        return usage();
    }
    struct pkg_db db;
    int res = open_db(&db, false);
    if (res != PKG_OK)
    {
        return report(res);
    }
    struct check_ctx c = { .db = &db };
    if (argc == 1)
    {
        check_visit(argv[0], &c);
    }
    else
    {
        struct pkg_list names;
        res = installed_names(&db, &names);
        if (res != PKG_OK)
        {
            return report(res);
        }
        for (int i = 0; i < names.count; i++)
        {
            check_visit(names.items[i], &c);
        }
        pkg_list_free(&names);
    }
    if (c.failed)
    {
        return 1;
    }
    if (c.problems)
    {
        printf("%d problema(s)\n", c.problems);
        return 1;
    }
    printf("tudo certo\n");
    return 0;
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

struct command
{
    const char* name;
    int (*run)(int argc, char** argv);
};

static const struct command commands[] = {
    { "install", cmd_install }, { "remove", cmd_remove }, { "list", cmd_list },
    { "info", cmd_info },       { "files", cmd_files },   { "owns", cmd_owns },
    { "check", cmd_check },     { "verify", cmd_verify }, { "update", cmd_update },
    { "search", cmd_search },   { "upgrade", cmd_upgrade },
};

int main(int argc, char** argv)
{
    int i = 1;
    if (i + 1 < argc && strcmp(argv[i], "--root") == 0)
    {
        root = argv[i + 1];
        i += 2;
    }
    if (i >= argc || strcmp(argv[i], "help") == 0 || strcmp(argv[i], "--help") == 0)
    {
        return usage();
    }
    const char* command = argv[i++];

    /* As opções podem vir em qualquer posição depois do comando. */
    char* args[16];
    int count = 0;
    for (; i < argc; i++)
    {
        if (strcmp(argv[i], "--force") == 0)
        {
            force = true;
        }
        else if (strcmp(argv[i], "--interrupt-after") == 0 && i + 1 < argc)
        {
            interrupt_after = atoi(argv[++i]);
        }
        else if (count < (int)(sizeof(args) / sizeof(args[0])))
        {
            args[count++] = argv[i];
        }
        else
        {
            return usage();
        }
    }

    if (strcmp(command, "vercmp") == 0)
    {
        return cmd_vercmp(count, args);
    }
    if (!root)
    {
        printf("pkg: no Linux, informe a raiz com --root DIR\n");
        return 2;
    }
    for (size_t c = 0; c < sizeof(commands) / sizeof(commands[0]); c++)
    {
        if (strcmp(command, commands[c].name) == 0)
        {
            return commands[c].run(count, args);
        }
    }
    printf("pkg: comando desconhecido '%s'\n", command);
    return usage();
}
