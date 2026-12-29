; =============================================================================
; Stubs das chamadas de sistema
; -----------------------------------------------------------------------------
; Convenção (veja docs/conceitos/05-syscalls.md):
;   - a função C é chamada normalmente (cdecl): argumentos em [ebp+8], [ebp+12]...
;   - o stub os empilha DE NOVO, do último para o primeiro, de modo que no
;     momento do `int 0x80` o 1º argumento fica em [esp], o 2º em [esp+4]...
;   - EAX = número da syscall (include/peachos/syscall.h)
;   - o kernel devolve o resultado em EAX, que já é o retorno da função C.
; =============================================================================

[BITS 32]
section .text

; SYSCALL nome, número, quantidade_de_argumentos
%macro SYSCALL 3
global %1:function
%1:
    push ebp
    mov ebp, esp
%assign i %3
%rep %3
    push dword [ebp + 4 + 4 * i]
%assign i i - 1
%endrep
    mov eax, %2
    int 0x80
    add esp, 4 * %3
    pop ebp
    ret
%endmacro

SYSCALL peachos_sum,                    0, 2
SYSCALL print,                          1, 1
SYSCALL peachos_getkey_wait,            2, 1
SYSCALL peachos_putchar,                3, 1
SYSCALL peachos_malloc,                 4, 1
SYSCALL peachos_free,                   5, 1
SYSCALL peachos_process_load_start,     6, 1
SYSCALL peachos_system_flags,           7, 2
SYSCALL peachos_process_get_arguments,  8, 1
SYSCALL exit,                           9, 1
SYSCALL open,                          10, 2
SYSCALL read,                          11, 3
SYSCALL write,                         12, 3
SYSCALL close,                         13, 1
SYSCALL lseek,                         14, 3
SYSCALL fstat,                         15, 2
SYSCALL stat,                          16, 2
SYSCALL readdir,                       17, 2
SYSCALL mkdir,                         18, 1
SYSCALL unlink,                        19, 1
SYSCALL chdir,                         20, 1
SYSCALL getcwd,                        21, 2
SYSCALL clear,                         22, 0
SYSCALL msleep,                        23, 1
SYSCALL uptime_ms,                     24, 0
SYSCALL peachos_meminfo,               25, 1
SYSCALL peachos_procinfo,              26, 2
SYSCALL kill,                          27, 1
SYSCALL getpid,                        28, 0
SYSCALL poweroff,                      29, 0
SYSCALL reboot,                        30, 0
SYSCALL peachos_sbrk_raw,              31, 1
SYSCALL rename,                        32, 2
SYSCALL uname,                         33, 1
SYSCALL peachos_diskinfo,              34, 2
; Sockets (etapa 4b): include/peachos/socket.h e programs/stdlib/src/sys/socket.h
SYSCALL socket,                        35, 3
SYSCALL bind,                          36, 3
SYSCALL connect,                       37, 3
SYSCALL sendto,                        38, 6
SYSCALL recvfrom,                      39, 6
SYSCALL setsockopt,                    40, 5
SYSCALL getsockname,                   41, 3
SYSCALL peachos_netinfo,               42, 2
