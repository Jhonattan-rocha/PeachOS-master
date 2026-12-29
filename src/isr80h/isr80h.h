#ifndef PEACHOS_ISR80H_H
#define PEACHOS_ISR80H_H

/**
 * @file isr80h.h
 * @brief Despacho das chamadas de sistema (int 0x80).
 *
 * O número da syscall chega em EAX; os argumentos estão na pilha do
 * usuário (veja include/peachos/syscall.h). Cada tratador devolve um int
 * que vira o EAX do programa: >= 0 é sucesso, < 0 é -código de erro.
 */

#include <stdint.h>
#include "peachos/syscall.h"

struct interrupt_frame;
struct task;

typedef int (*ISR80H_COMMAND)(struct task* task);

void isr80h_register_commands(void);
void isr80h_register_command(int command_id, ISR80H_COMMAND command);

/** Chamado por interrupt_handler; o retorno vai para frame->eax. */
int isr80h_handle_command(int command, struct interrupt_frame* frame);

/**
 * Bloqueia a tarefa e faz a MESMA syscall ser executada de novo quando ela
 * acordar (o EIP volta 2 bytes, o tamanho de `int 0x80`). Não retorna.
 */
void isr80h_block_and_restart(struct task* task, int wait_reason) __attribute__((noreturn));

/** Como isr80h_block_and_restart, mas o timer também acorda a tarefa em
 *  @p deadline_tick (a syscall, reexecutada, vê que o prazo venceu). */
void isr80h_block_and_restart_until(struct task* task, int wait_reason, uint32_t deadline_tick)
    __attribute__((noreturn));

/** Lê um caminho do usuário e o torna absoluto em relação ao cwd. */
int isr80h_user_path(struct task* task, uint32_t user_ptr, char* out);

/** Lê o argumento @p index da syscall para @p var, ou retorna o erro. */
#define SYSCALL_ARG(task, index, var)                               \
    do                                                              \
    {                                                               \
        uint32_t _value;                                            \
        int _res = task_get_syscall_arg((task), (index), &_value);  \
        if (_res < 0)                                               \
        {                                                           \
            return _res;                                            \
        }                                                           \
        (var) = (__typeof__(var))_value;                            \
    } while (0)

/* Tratadores, agrupados por arquivo */
int isr80h_command_sum(struct task* task);
int isr80h_command_uptime(struct task* task);
int isr80h_command_meminfo(struct task* task);
int isr80h_command_sleep(struct task* task);
int isr80h_command_poweroff(struct task* task);
int isr80h_command_reboot(struct task* task);
int isr80h_command_uname(struct task* task);
int isr80h_command_diskinfo(struct task* task);

int isr80h_command_print(struct task* task);
int isr80h_command_getkey(struct task* task);
int isr80h_command_putchar(struct task* task);
int isr80h_command_clear(struct task* task);

int isr80h_command_malloc(struct task* task);
int isr80h_command_free(struct task* task);
int isr80h_command_sbrk(struct task* task);

int isr80h_command_exec(struct task* task);
int isr80h_command_system(struct task* task);
int isr80h_command_get_args(struct task* task);
int isr80h_command_exit(struct task* task);
int isr80h_command_procinfo(struct task* task);
int isr80h_command_kill(struct task* task);
int isr80h_command_getpid(struct task* task);

int isr80h_command_open(struct task* task);
int isr80h_command_read(struct task* task);
int isr80h_command_write(struct task* task);
int isr80h_command_close(struct task* task);
int isr80h_command_seek(struct task* task);
int isr80h_command_fstat(struct task* task);
int isr80h_command_stat(struct task* task);
int isr80h_command_readdir(struct task* task);
int isr80h_command_mkdir(struct task* task);
int isr80h_command_unlink(struct task* task);
int isr80h_command_rename(struct task* task);
int isr80h_command_chdir(struct task* task);
int isr80h_command_getcwd(struct task* task);

int isr80h_command_socket(struct task* task);
int isr80h_command_bind(struct task* task);
int isr80h_command_connect(struct task* task);
int isr80h_command_sendto(struct task* task);
int isr80h_command_recvfrom(struct task* task);
int isr80h_command_setsockopt(struct task* task);
int isr80h_command_getsockname(struct task* task);
int isr80h_command_netinfo(struct task* task);

/* read/write num socket (o fd foi aberto por SYS_SOCKET) */
int isr80h_socket_read(struct task* task, int socket, uint32_t buf_ptr, uint32_t size);
int isr80h_socket_write(struct task* task, int socket, uint32_t buf_ptr, uint32_t size);

#endif
