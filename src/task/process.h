#ifndef PEACHOS_PROCESS_H
#define PEACHOS_PROCESS_H

/**
 * @file process.h
 * @brief Processos: um programa carregado + seus recursos.
 *
 * Um processo é dono de: uma tarefa (registradores + diretório de páginas),
 * os segmentos do ELF, a pilha, as alocações feitas com malloc, a tabela de
 * arquivos abertos, o diretório atual e o buffer de teclado.
 *
 * Primeiro plano: o processo que recebe o teclado. Ao executar um programa
 * pelo shell, o filho vira o primeiro plano e o shell fica BLOQUEADO até
 * ele terminar; Ctrl+C encerra o processo em primeiro plano.
 */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "config.h"
#include "task/task.h"
#include "peachos/types.h"

struct process_allocation
{
    void* ptr;
    size_t size;
};

/* O que cada posição da tabela de arquivos do processo guarda:
 *
 *   0                    livre
 *   1 ... 128            um fd da VFS (PEACHOS_MAX_FILE_DESCRIPTORS)
 *   0x10000              o console
 *   0x20000 + i          o socket i (net/socket.h)
 *
 * Todos POSITIVOS, para não se confundirem com um código de erro. */
#define PROCESS_FD_FREE     0
#define PROCESS_FD_CONSOLE  0x10000
#define PROCESS_FD_SOCKET   0x20000

static inline bool process_fd_is_socket(int target)
{
    return (target & ~0xFFFF) == PROCESS_FD_SOCKET;
}

static inline int process_fd_socket_index(int target)
{
    return target - PROCESS_FD_SOCKET;
}

struct process
{
    uint16_t id;
    char filename[PEACHOS_MAX_PATH];
    struct task* task;

    struct elf_file* elf;
    void* stack;

    struct process_allocation allocations[PEACHOS_MAX_PROGRAM_ALLOCATIONS];

    /** fd do usuário → fd da VFS (ou PROCESS_FD_CONSOLE / PROCESS_FD_FREE) */
    int files[PEACHOS_MAX_PROCESS_FILES];

    char cwd[PEACHOS_MAX_PATH];

    struct keyboard_buffer
    {
        char buffer[PEACHOS_KEYBOARD_BUFFER_SIZE];
        uint32_t tail;
        uint32_t head;
    } keyboard;

    struct process_arguments arguments;

    /** Fim atual do heap de usuário (começa em PEACHOS_USER_HEAP_START). */
    uint32_t heap_break;

    struct process* parent;
    bool is_init;
};

/**
 * Carrega @p filename (caminho absoluto) num slot livre. A tarefa nasce
 * pronta para rodar, com stdin/stdout/stderr ligados ao console.
 */
int process_load(const char* filename, struct process* parent, struct process** out);

struct process* process_current(void);
struct process* process_get(int process_id);

/** Copia os argumentos (kernel) para a memória do processo. */
int process_inject_arguments(struct process* process, int argc, char argv[][PEACHOS_MAX_ARGUMENT]);
void process_get_arguments(struct process* process, int* argc, char*** argv);

void* process_malloc(struct process* process, size_t size);
void process_free(struct process* process, void* ptr);

/**
 * Encerra o processo com @p code: acorda o pai se ele estiver esperando,
 * devolve o teclado ao pai e libera todos os recursos. Pode ser chamado
 * para o próprio processo atual (exit, exceção, Ctrl+C).
 */
void process_exit(struct process* process, int code);

/** Encerra o processo @p pid (não pode ser o init). */
int process_kill(int pid);

struct process* process_foreground(void);
void process_set_foreground(struct process* process);

/** Ctrl+C: encerra o processo em primeiro plano (exceto o shell inicial). */
void process_interrupt_foreground(void);

/** Garante que o programa inicial (shell) existe; recria se preciso. */
void process_ensure_init(void);

/* Tabela de arquivos do processo */
int process_fd_install(struct process* process, int vfs_fd);
int process_fd_get(struct process* process, int fd);
int process_fd_close(struct process* process, int fd);

/**
 * Move o fim do heap de usuário em @p increment bytes (pode ser negativo).
 * Páginas novas chegam zeradas. Devolve o fim anterior em @p old_break.
 * @return 0, -ENOMEM (passaria do limite ou acabou a memória) ou -EINVARG
 */
int process_sbrk(struct process* process, int32_t increment, uint32_t* old_break);

/** Bytes de memória do kernel reservados para o processo. */
uint32_t process_memory_usage(struct process* process);
int process_count(void);

#endif
