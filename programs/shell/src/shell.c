/*
 * PeachOS — shell
 *
 * Lê uma linha, separa em argumentos e executa:
 *   - comandos internos (builtins) rodam aqui mesmo, no processo do shell;
 *   - qualquer outro nome é procurado em 0:/BIN/<nome>.elf e executado pelo
 *     kernel (SYS_SYSTEM). O shell fica bloqueado até o programa terminar,
 *     a não ser que a linha termine com '&'.
 *
 * Redirecionamento (só para comandos internos):  cmd > arquivo  |  cmd >> arquivo
 */

#include "peachos.h"
#include "stdio/stdio.h"
#include "stdlib/stdlib.h"
#include "string/string.h"
#include "arpa/inet.h"

#define LINE_MAX 256
#define MAX_ARGS PEACHOS_MAX_ARGUMENTS

struct command
{
    int argc;
    char* argv[MAX_ARGS + 1];
    int out;              /* onde os builtins escrevem: 1 (tela) ou um arquivo */
    bool background;
};

typedef int (*builtin_fn)(struct command* cmd);

struct builtin
{
    const char* name;
    builtin_fn fn;
    const char* usage;
    const char* help;
};

static int last_status = 0;

/* -------------------------------------------------------------------------
 * Auxiliares
 * ---------------------------------------------------------------------- */

static int fail(const char* what, const char* target, int error)
{
    if (target)
    {
        printf("%s: %s: %s\n", what, target, peachos_strerror(error));
    }
    else
    {
        printf("%s: %s\n", what, peachos_strerror(error));
    }
    return 1;
}

static void print_fat_datetime(int out, uint16_t date, uint16_t time)
{
    dprintf(out, "%04d-%02d-%02d %02d:%02d  ",
            1980 + (date >> 9), (date >> 5) & 0x0F, date & 0x1F,
            time >> 11, (time >> 5) & 0x3F);
}

/* -------------------------------------------------------------------------
 * Comandos internos
 * ---------------------------------------------------------------------- */

static int cmd_help(struct command* cmd);

static int cmd_cd(struct command* cmd)
{
    const char* target = cmd->argc > 1 ? cmd->argv[1] : "0:/";
    int res = chdir(target);
    return res < 0 ? fail("cd", target, res) : 0;
}

static int cmd_pwd(struct command* cmd)
{
    char cwd[PEACHOS_MAX_PATH];
    int res = getcwd(cwd, sizeof(cwd));
    if (res < 0)
    {
        return fail("pwd", NULL, res);
    }
    dprintf(cmd->out, "%s\n", cwd);
    return 0;
}

static void ls_print(int out, const struct peachos_dirent* e, bool long_format)
{
    if (long_format)
    {
        print_fat_datetime(out, e->mdate, e->mtime);
    }
    if (e->flags & PEACHOS_STAT_DIRECTORY)
    {
        /* Diretórios em azul claro (ANSI vale na tela e na serial), mas só na
         * tela: `ls > arquivo` não deve gravar códigos de cor. */
        if (out == PEACHOS_STDOUT)
        {
            dprintf(out, "  <DIR>     \x1b[1;34m%s\x1b[0m\n", e->name);
        }
        else
        {
            dprintf(out, "  <DIR>     %s\n", e->name);
        }
    }
    else
    {
        dprintf(out, "%10u  %s\n", (unsigned)e->size, e->name);
    }
}

static int cmd_ls(struct command* cmd)
{
    bool all = false;
    bool long_format = false;
    const char* path = ".";

    for (int i = 1; i < cmd->argc; i++)
    {
        if (cmd->argv[i][0] == '-')
        {
            all |= strchr(cmd->argv[i], 'a') != NULL;
            long_format |= strchr(cmd->argv[i], 'l') != NULL;
        }
        else
        {
            path = cmd->argv[i];
        }
    }

    int fd = open(path, "r");
    if (fd < 0)
    {
        return fail("ls", path, fd);
    }

    struct peachos_stat st;
    fstat(fd, &st);
    if (!(st.flags & PEACHOS_STAT_DIRECTORY))
    {
        /* ls de um arquivo: mostra só ele */
        struct peachos_dirent e = { .size = st.size, .flags = (uint8_t)st.flags,
                                    .mdate = st.mdate, .mtime = st.mtime };
        strlcpy(e.name, path, sizeof(e.name));
        ls_print(cmd->out, &e, long_format);
        close(fd);
        return 0;
    }

    struct peachos_dirent e;
    int res;
    while ((res = readdir(fd, &e)) > 0)
    {
        if (!all && e.name[0] == '.')
        {
            continue;
        }
        ls_print(cmd->out, &e, long_format);
    }
    close(fd);
    return res < 0 ? fail("ls", path, res) : 0;
}

static int cmd_cat(struct command* cmd)
{
    int status = 0;
    if (cmd->argc < 2)
    {
        printf("uso: cat arquivo...\n");
        return 1;
    }

    for (int i = 1; i < cmd->argc; i++)
    {
        int fd = open(cmd->argv[i], "r");
        if (fd < 0)
        {
            status = fail("cat", cmd->argv[i], fd);
            continue;
        }

        char buf[512];
        int n;
        while ((n = read(fd, buf, sizeof(buf))) > 0)
        {
            write(cmd->out, buf, (size_t)n);
        }
        if (n < 0)
        {
            status = fail("cat", cmd->argv[i], n);
        }
        close(fd);
    }
    return status;
}

static int cmd_echo(struct command* cmd)
{
    for (int i = 1; i < cmd->argc; i++)
    {
        dprintf(cmd->out, i > 1 ? " %s" : "%s", cmd->argv[i]);
    }
    dprintf(cmd->out, "\n");
    return 0;
}

static int for_each_arg(struct command* cmd, const char* name, int (*op)(const char*))
{
    if (cmd->argc < 2)
    {
        printf("uso: %s caminho...\n", name);
        return 1;
    }
    int status = 0;
    for (int i = 1; i < cmd->argc; i++)
    {
        int res = op(cmd->argv[i]);
        if (res < 0)
        {
            status = fail(name, cmd->argv[i], res);
        }
    }
    return status;
}

static int cmd_mkdir(struct command* cmd)
{
    return for_each_arg(cmd, "mkdir", mkdir);
}

static int cmd_rm(struct command* cmd)
{
    return for_each_arg(cmd, "rm", unlink);
}

static int touch_one(const char* path)
{
    int fd = open(path, "a");
    if (fd < 0)
    {
        return fd;
    }
    close(fd);
    return 0;
}

static int cmd_touch(struct command* cmd)
{
    return for_each_arg(cmd, "touch", touch_one);
}

/* "0:/A/b.txt" → "b.txt" */
static const char* base_name(const char* path)
{
    const char* slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static bool is_directory(const char* path)
{
    struct peachos_stat st;
    return stat(path, &st) == 0 && (st.flags & PEACHOS_STAT_DIRECTORY);
}

/* Se `dest` é um diretório existente, o alvo é dest/<nome de src>. */
static void target_path(const char* src, const char* dest, char* out, size_t size)
{
    if (is_directory(dest))
    {
        snprintf(out, size, "%s/%s", dest, base_name(src));
    }
    else
    {
        strlcpy(out, dest, size);
    }
}

static int cmd_mv(struct command* cmd)
{
    if (cmd->argc < 3)
    {
        printf("uso: mv origem... destino\n");
        return 1;
    }
    const char* dest = cmd->argv[cmd->argc - 1];
    if (cmd->argc > 3 && !is_directory(dest))
    {
        printf("mv: %s: nao e um diretorio\n", dest);
        return 1;
    }

    int status = 0;
    for (int i = 1; i < cmd->argc - 1; i++)
    {
        char target[PEACHOS_MAX_PATH];
        target_path(cmd->argv[i], dest, target, sizeof(target));
        int res = rename(cmd->argv[i], target);
        if (res < 0)
        {
            status = fail("mv", cmd->argv[i], res);
        }
    }
    return status;
}

static int copy_file(const char* src, const char* dest)
{
    int in = open(src, "r");
    if (in < 0)
    {
        return in;
    }
    struct peachos_stat st;
    fstat(in, &st);
    if (st.flags & PEACHOS_STAT_DIRECTORY)
    {
        close(in);
        return -EISDIR;
    }

    int out = open(dest, "w");
    if (out < 0)
    {
        close(in);
        return out;
    }

    char buf[2048];
    int n, res = 0;
    while ((n = read(in, buf, sizeof(buf))) > 0)
    {
        int written = write(out, buf, (size_t)n);
        if (written != n)
        {
            res = written < 0 ? written : -ENOSPC;
            break;
        }
    }
    if (n < 0)
    {
        res = n;
    }
    close(in);
    close(out);
    return res;
}

static int cmd_cp(struct command* cmd)
{
    if (cmd->argc < 3)
    {
        printf("uso: cp arquivo... destino\n");
        return 1;
    }
    const char* dest = cmd->argv[cmd->argc - 1];
    if (cmd->argc > 3 && !is_directory(dest))
    {
        printf("cp: %s: nao e um diretorio\n", dest);
        return 1;
    }

    int status = 0;
    for (int i = 1; i < cmd->argc - 1; i++)
    {
        char target[PEACHOS_MAX_PATH];
        target_path(cmd->argv[i], dest, target, sizeof(target));
        int res = copy_file(cmd->argv[i], target);
        if (res < 0)
        {
            status = fail("cp", cmd->argv[i], res);
        }
    }
    return status;
}

static int cmd_clear(struct command* cmd)
{
    clear();
    return 0;
}

static int cmd_mem(struct command* cmd)
{
    struct peachos_meminfo info;
    int res = peachos_meminfo(&info);
    if (res < 0)
    {
        return fail("mem", NULL, res);
    }
    unsigned used_kib = (unsigned)(info.heap_used / 1024);
    unsigned total_kib = (unsigned)(info.heap_total / 1024);
    dprintf(cmd->out, "heap do kernel: %u KiB usados de %u KiB (%u%%)\n",
            used_kib, total_kib, (unsigned)((uint64_t)info.heap_used * 100 / info.heap_total));
    dprintf(cmd->out, "processos: %u   blocos de %u bytes   uptime: %u s\n",
            (unsigned)info.process_count, (unsigned)info.block_size, uptime_ms() / 1000);
    return 0;
}

static int cmd_ps(struct command* cmd)
{
    dprintf(cmd->out, "PID  PAI  ESTADO      MEMORIA  NOME\n");
    struct peachos_procinfo info;
    for (int slot = 0;; slot++)
    {
        int res = peachos_procinfo(slot, &info);
        if (res < 0)
        {
            break;
        }
        if (res == 0)
        {
            continue;
        }
        char parent[8];
        snprintf(parent, sizeof(parent), info.parent < 0 ? "-" : "%d", (int)info.parent);
        dprintf(cmd->out, "%3d  %3s  %-10s %6u K  %s\n", (int)info.pid, parent,
                info.state == PEACHOS_PROC_READY ? "pronto" : "bloqueado",
                (unsigned)(info.memory / 1024), info.name);
    }
    return 0;
}

static int cmd_kill(struct command* cmd)
{
    if (cmd->argc < 2)
    {
        printf("uso: kill pid\n");
        return 1;
    }
    int res = kill(atoi(cmd->argv[1]));
    return res < 0 ? fail("kill", cmd->argv[1], res) : 0;
}

static int cmd_sleep(struct command* cmd)
{
    if (cmd->argc < 2)
    {
        printf("uso: sleep milissegundos\n");
        return 1;
    }
    msleep((unsigned)atoi(cmd->argv[1]));
    return 0;
}

static int cmd_exit(struct command* cmd)
{
    print("O kernel vai iniciar um shell novo.\n");
    exit(cmd->argc > 1 ? atoi(cmd->argv[1]) : 0);
}

static int cmd_poweroff(struct command* cmd)
{
    print("Desligando...\n");
    poweroff();
}

static int cmd_reboot(struct command* cmd)
{
    print("Reiniciando...\n");
    reboot();
}

static int cmd_uname(struct command* cmd)
{
    struct peachos_uname info;
    int res = uname(&info);
    if (res < 0)
    {
        return fail("uname", NULL, res);
    }
    dprintf(cmd->out, "%s %s %s (ABI %u, %u syscalls)\n", info.sysname, info.release,
            info.machine, (unsigned)info.abi_version, (unsigned)info.syscall_count);
    return 0;
}

static int cmd_disks(struct command* cmd)
{
    static const char* const where[] = {
        "primario, mestre", "primario, escravo", "secundario, mestre", "secundario, escravo",
    };
    dprintf(cmd->out, "DISCO  TAMANHO  SISTEMA  ROTULO      POSICAO              MODELO\n");
    struct peachos_diskinfo info;
    for (int i = 0; peachos_diskinfo(i, &info) == 0; i++)
    {
        unsigned mib = (unsigned)(info.sectors / (1024 * 1024 / info.sector_size));
        dprintf(cmd->out, "%d:/  %5u MiB  %-7s  %-10s  %-19s  %.18s\n", i, mib,
                info.filesystem[0] ? info.filesystem : "-", info.label[0] ? info.label : "-",
                info.location < 4 ? where[info.location] : "?", info.model);
    }
    return 0;
}

/* 255.255.255.0 → 24 */
static int prefix_length(uint32_t netmask)
{
    int bits = 0;
    for (uint32_t m = ntohl(netmask); m & 0x80000000u; m <<= 1)
    {
        bits++;
    }
    return bits;
}

static int cmd_ifconfig(struct command* cmd)
{
    struct peachos_netinfo n;
    for (int i = 0; peachos_netinfo(i, &n) == 0; i++)
    {
        char ip[INET_ADDRSTRLEN], gw[INET_ADDRSTRLEN], dns[INET_ADDRSTRLEN], server[INET_ADDRSTRLEN];
        dprintf(cmd->out, "%-5s %s  MAC %02x:%02x:%02x:%02x:%02x:%02x  link %s\n", n.name, n.driver,
                n.mac[0], n.mac[1], n.mac[2], n.mac[3], n.mac[4], n.mac[5], n.link_up ? "ok" : "desligado");
        if (n.configured)
        {
            inet_ntop(AF_INET, &n.ip, ip, sizeof(ip));
            inet_ntop(AF_INET, &n.gateway, gw, sizeof(gw));
            inet_ntop(AF_INET, &n.dns, dns, sizeof(dns));
            inet_ntop(AF_INET, &n.dhcp_server, server, sizeof(server));
            dprintf(cmd->out, "      inet %s/%d  gateway %s  dns %s\n", ip, prefix_length(n.netmask), gw, dns);
            dprintf(cmd->out, "      DHCP: servidor %s, emprestimo de %u s\n", server, (unsigned)n.lease_seconds);
        }
        else
        {
            dprintf(cmd->out, "      sem endereco (DHCP em andamento)\n");
        }
        dprintf(cmd->out, "      rx %u pacotes (%u bytes)  tx %u pacotes (%u bytes)\n", (unsigned)n.rx_packets,
                (unsigned)n.rx_bytes, (unsigned)n.tx_packets, (unsigned)n.tx_bytes);
    }
    dprintf(cmd->out, "lo    inet 127.0.0.1/8 (loopback)\n");
    return 0;
}

static int cmd_status(struct command* cmd)
{
    dprintf(cmd->out, "%d\n", last_status);
    return 0;
}

static const struct builtin builtins[] = {
    { "help",     cmd_help,     "",              "mostra esta ajuda" },
    { "ls",       cmd_ls,       "[-a] [-l] [dir]", "lista um diretorio" },
    { "cd",       cmd_cd,       "[dir]",         "muda o diretorio atual" },
    { "pwd",      cmd_pwd,      "",              "mostra o diretorio atual" },
    { "cat",      cmd_cat,      "arquivo...",    "mostra o conteudo de arquivos" },
    { "echo",     cmd_echo,     "texto...",      "escreve o texto (use > ou >> para gravar)" },
    { "touch",    cmd_touch,    "arquivo...",    "cria arquivos vazios" },
    { "mkdir",    cmd_mkdir,    "dir...",        "cria diretorios" },
    { "rm",       cmd_rm,       "caminho...",    "apaga arquivos ou diretorios vazios" },
    { "mv",       cmd_mv,       "origem destino", "renomeia ou move (tambem diretorios)" },
    { "cp",       cmd_cp,       "arquivo destino", "copia arquivos" },
    { "ps",       cmd_ps,       "",              "lista os processos" },
    { "kill",     cmd_kill,     "pid",           "encerra um processo" },
    { "mem",      cmd_mem,      "",              "uso de memoria do kernel" },
    { "disks",    cmd_disks,    "",              "discos encontrados (0:/, 1:/...)" },
    { "ifconfig", cmd_ifconfig, "",              "placa de rede e endereco (DHCP)" },
    { "sleep",    cmd_sleep,    "ms",            "espera alguns milissegundos" },
    { "status",   cmd_status,   "",              "codigo de saida do ultimo comando" },
    { "uname",    cmd_uname,    "",              "versao do sistema e da ABI" },
    { "clear",    cmd_clear,    "",              "limpa a tela" },
    { "exit",     cmd_exit,     "[codigo]",      "encerra o shell" },
    { "poweroff", cmd_poweroff, "",              "desliga a maquina" },
    { "reboot",   cmd_reboot,   "",              "reinicia a maquina" },
};

#define BUILTIN_COUNT (sizeof(builtins) / sizeof(builtins[0]))

static int cmd_help(struct command* cmd)
{
    dprintf(cmd->out, "Comandos internos:\n");
    for (size_t i = 0; i < BUILTIN_COUNT; i++)
    {
        char usage[40];
        snprintf(usage, sizeof(usage), "%s %s", builtins[i].name, builtins[i].usage);
        dprintf(cmd->out, "  %-22s %s\n", usage, builtins[i].help);
    }
    dprintf(cmd->out, "\nEdicao: setas, Home, End, Delete; historico com cima/baixo.\n");
    dprintf(cmd->out, "Programas: qualquer outro nome roda 0:/BIN/<nome>.elf (ls 0:/BIN).\n");
    dprintf(cmd->out, "Termine a linha com & para rodar em segundo plano.\n");
    dprintf(cmd->out, "Ctrl+C encerra o programa em primeiro plano.\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Análise e execução
 * ---------------------------------------------------------------------- */

/* Divide a linha (alterando-a) em argumentos. Aspas duplas agrupam. */
static int tokenize(char* line, char** argv, int max)
{
    int argc = 0;
    char* p = line;
    while (*p && argc < max)
    {
        while (*p == ' ')
        {
            p++;
        }
        if (!*p)
        {
            break;
        }

        if (*p == '"')
        {
            argv[argc++] = ++p;
            while (*p && *p != '"')
            {
                p++;
            }
        }
        else
        {
            argv[argc++] = p;
            while (*p && *p != ' ')
            {
                p++;
            }
        }
        if (*p)
        {
            *p++ = '\0';
        }
    }
    argv[argc] = NULL;
    return argc;
}

/* Remove "> arq", ">> arq" e "&" dos argumentos. Devolve -1 em erro. */
static int parse_redirection(struct command* cmd, const char** file, const char** mode)
{
    *file = NULL;
    int out_argc = 0;
    for (int i = 0; i < cmd->argc; i++)
    {
        char* arg = cmd->argv[i];
        bool append = strncmp(arg, ">>", 2) == 0;
        if (arg[0] == '>')
        {
            const char* target = arg + (append ? 2 : 1);
            if (!*target)
            {
                if (i + 1 >= cmd->argc)
                {
                    print("shell: falta o arquivo depois de >\n");
                    return -1;
                }
                target = cmd->argv[++i];
            }
            *file = target;
            *mode = append ? "a" : "w";
            continue;
        }
        cmd->argv[out_argc++] = arg;
    }
    cmd->argc = out_argc;
    cmd->argv[out_argc] = NULL;

    if (cmd->argc > 0 && strcmp(cmd->argv[cmd->argc - 1], "&") == 0)
    {
        cmd->background = true;
        cmd->argv[--cmd->argc] = NULL;
    }
    return 0;
}

static int run_program(struct command* cmd)
{
    struct command_argument nodes[MAX_ARGS];
    for (int i = 0; i < cmd->argc; i++)
    {
        strlcpy(nodes[i].argument, cmd->argv[i], sizeof(nodes[i].argument));
        nodes[i].next = (i + 1 < cmd->argc) ? &nodes[i + 1] : NULL;
    }

    int res = peachos_system_flags(&nodes[0], cmd->background ? PEACHOS_SYSTEM_BACKGROUND : 0);
    if (res < 0)
    {
        if (res == -ENOENT)
        {
            printf("%s: comando nao encontrado (digite 'help')\n", cmd->argv[0]);
            return 127;
        }
        return fail(cmd->argv[0], NULL, res);
    }

    if (cmd->background)
    {
        printf("[%d] %s em segundo plano\n", res, cmd->argv[0]);
        return 0;
    }
    if (res != 0)
    {
        printf("[%s terminou com codigo %d]\n", cmd->argv[0], res);
    }
    return res;
}

static int execute(char* line)
{
    struct command cmd = { .out = PEACHOS_STDOUT };
    cmd.argc = tokenize(line, cmd.argv, MAX_ARGS);

    const char* file;
    const char* mode = "w";
    if (parse_redirection(&cmd, &file, &mode) < 0)
    {
        return 1;
    }
    if (cmd.argc == 0)
    {
        return 0;
    }

    for (size_t i = 0; i < BUILTIN_COUNT; i++)
    {
        if (strcmp(cmd.argv[0], builtins[i].name) != 0)
        {
            continue;
        }

        if (file)
        {
            cmd.out = open(file, mode);
            if (cmd.out < 0)
            {
                return fail("shell", file, cmd.out);
            }
        }
        int status = builtins[i].fn(&cmd);
        if (file)
        {
            close(cmd.out);
        }
        return status;
    }

    if (file)
    {
        print("shell: redirecionamento so funciona com comandos internos\n");
        return 1;
    }
    return run_program(&cmd);
}

static struct peachos_history history;

int main(int argc, char** argv)
{
    print("Bem-vindo ao PeachOS! Digite 'help' para ver os comandos.\n\n");

    char line[LINE_MAX];
    char cwd[PEACHOS_MAX_PATH];
    for (;;)
    {
        if (getcwd(cwd, sizeof(cwd)) < 0)
        {
            strlcpy(cwd, "?", sizeof(cwd));
        }
        printf("\x1b[1;32m%s\x1b[0m> ", cwd);   /* cwd em verde claro */

        peachos_readline(line, sizeof(line), &history);
        print("\n");
        last_status = execute(line);
    }
}
