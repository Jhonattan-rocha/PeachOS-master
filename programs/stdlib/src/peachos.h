#ifndef PEACHOS_H
#define PEACHOS_H

/**
 * @file peachos.h
 * @brief API do PeachOS para programas de usuário (libpeach).
 *
 * Funções que retornam int seguem a convenção do kernel: >= 0 sucesso,
 * < 0 é -código de erro (use peachos_strerror para o texto).
 */

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include "peachos/types.h"
#include "peachos/syscall.h"
#include "peachos/errno.h"
#include "peachos/socket.h"
#include "lib/strerror.h"

/* ---- Console ---------------------------------------------------------- */
void print(const char* str);
void peachos_putchar(char c);
/** Tecla do buffer, ou 0 se não houver (não bloqueia). */
int peachos_getkey(void);
/** Espera uma tecla. */
int peachos_getkeyblock(void);
/** Lê uma linha com eco e Backspace; devolve o tamanho. (API do curso) */
int peachos_terminal_readline(char* out, int max, bool output_while_typing);

#define PEACHOS_HISTORY_SIZE 16
#define PEACHOS_LINE_MAX     256

struct peachos_history
{
    char lines[PEACHOS_HISTORY_SIZE][PEACHOS_LINE_MAX];
    int count;
};

/**
 * Lê uma linha com edição (← → Home End Delete Ctrl+A/E/U/K) e histórico
 * (↑ ↓). @p history pode ser NULL. A linha é acrescentada ao histórico.
 * Devolve o tamanho; não imprime o '\n' final.
 */
int peachos_readline(char* out, int max, struct peachos_history* history);
void clear(void);

/* ---- Memória ---------------------------------------------------------- */
/** Página inteira do kernel por chamada (API do curso). Prefira malloc. */
void* peachos_malloc(size_t size);
void peachos_free(void* ptr);
/**
 * Move o fim do heap do processo (região a partir de 0x40000000). Devolve o
 * fim ANTERIOR, ou (void*)-1 se não houver memória. É o que o malloc usa.
 */
void* sbrk(int increment);

/* ---- Processos -------------------------------------------------------- */
void exit(int code) __attribute__((noreturn));
void peachos_exit(void) __attribute__((noreturn));
int getpid(void);
int kill(int pid);
/** Inicia um programa em segundo plano; devolve o pid. */
int peachos_process_load_start(const char* filename);
void peachos_process_get_arguments(struct process_arguments* arguments);
/** Executa e espera (código de saída). Formato do curso. */
int peachos_system(struct command_argument* arguments);
/** Como peachos_system, com flags (PEACHOS_SYSTEM_BACKGROUND). */
int peachos_system_flags(struct command_argument* arguments, int flags);
/** Divide a linha em argumentos e executa (espera terminar). */
int peachos_system_run(const char* command);
int peachos_procinfo(int slot, struct peachos_procinfo* out);

/* ---- Arquivos --------------------------------------------------------- */
int open(const char* path, const char* mode);
int read(int fd, void* buf, size_t size);
int write(int fd, const void* buf, size_t size);
int close(int fd);
int lseek(int fd, int offset, int whence);
int fstat(int fd, struct peachos_stat* out);
int stat(const char* path, struct peachos_stat* out);
/** Próxima entrada de um diretório aberto com open(path, "r"): 1, 0 (fim) ou erro. */
int readdir(int fd, struct peachos_dirent* out);
int mkdir(const char* path);
int unlink(const char* path);
/** Renomeia ou move (mesmo disco). O destino não pode existir. */
int rename(const char* from, const char* to);
int chdir(const char* path);
int getcwd(char* buf, size_t size);

/* ---- Sistema ---------------------------------------------------------- */
/** Nome, versão do kernel, arquitetura e versão da ABI. */
int uname(struct peachos_uname* out);
/** Disco "index:/": 0 e preenche @p out, ou -ENODEV se não existe. */
int peachos_diskinfo(int index, struct peachos_diskinfo* out);
/** Placa de rede @p index (0 = eth0): 0 e preenche @p out, ou -ENODEV. */
int peachos_netinfo(int index, struct peachos_netinfo* out);
int msleep(unsigned ms);
unsigned uptime_ms(void);
int peachos_meminfo(struct peachos_meminfo* out);
void poweroff(void) __attribute__((noreturn));
void reboot(void) __attribute__((noreturn));
int peachos_sum(int a, int b);

/* Uso interno (stubs) */
int peachos_getkey_wait(int wait);
int peachos_sbrk_raw(int increment);

#endif
