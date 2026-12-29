#ifndef PEACHOS_ABI_SYSCALL_H
#define PEACHOS_ABI_SYSCALL_H

/**
 * @file syscall.h
 * @brief Números das chamadas de sistema (ABI compartilhada).
 *
 * Como uma syscall acontece (detalhes em docs/conceitos/05-syscalls.md):
 *
 *   1. o programa chama uma função C da libpeach, ex.: `open(path, "r")`;
 *   2. o stub em assembly (programs/stdlib/src/peachos.asm) reempilha os
 *      argumentos — o primeiro fica no topo da pilha —, põe o número da
 *      syscall em EAX e executa `int 0x80`;
 *   3. o kernel lê os argumentos da pilha do usuário com copy_from_user,
 *      executa e devolve o resultado em EAX.
 *
 * Os números 0–9 são os do curso original; os demais foram reorganizados.
 * Nunca reutilize um número: acrescente no fim.
 */

/**
 * Versão da ABI. A v1 está CONGELADA: syscalls e structs existentes não
 * mudam de número, argumentos nem significado. Só se ACRESCENTA (syscalls
 * novas no fim, structs novas). Uma mudança incompatível exigiria a v2 e o
 * kernel passaria a atender as duas. Pacotes declaram `abi = N` e o
 * gerenciador de pacotes recusa os que precisam de uma ABI mais nova.
 */
#define PEACHOS_ABI_VERSION 1

enum peachos_syscall
{
    SYS_SUM = 0,         /**< (int a, int b) → a + b              [teste do curso] */
    SYS_PRINT,           /**< (const char* str)                                    */
    SYS_GETKEY,          /**< (int wait) → tecla ou 0                              */
    SYS_PUTCHAR,         /**< (int c)                                              */
    SYS_MALLOC,          /**< (size_t size) → ptr ou NULL                          */
    SYS_FREE,            /**< (void* ptr)                                          */
    SYS_EXEC,            /**< (const char* path) → pid; roda em segundo plano      */
    SYS_SYSTEM,          /**< (const struct command_argument* args, int flags)
                              → código de saída (primeiro plano) ou pid (fundo)    */
    SYS_GET_ARGS,        /**< (struct process_arguments* out)                      */
    SYS_EXIT,            /**< (int code) — não retorna                             */
    SYS_OPEN,            /**< (const char* path, const char* mode) → fd            */
    SYS_READ,            /**< (int fd, void* buf, size_t n) → bytes lidos          */
    SYS_WRITE,           /**< (int fd, const void* buf, size_t n) → bytes escritos */
    SYS_CLOSE,           /**< (int fd)                                             */
    SYS_SEEK,            /**< (int fd, int offset, int whence) → nova posição      */
    SYS_FSTAT,           /**< (int fd, struct peachos_stat* out)                   */
    SYS_STAT,            /**< (const char* path, struct peachos_stat* out)         */
    SYS_READDIR,         /**< (int fd, struct peachos_dirent* out) → 1, 0 (fim)    */
    SYS_MKDIR,           /**< (const char* path)                                   */
    SYS_UNLINK,          /**< (const char* path) — arquivo ou diretório vazio      */
    SYS_CHDIR,           /**< (const char* path)                                   */
    SYS_GETCWD,          /**< (char* buf, size_t size)                             */
    SYS_CLEAR,           /**< () — limpa a tela                                    */
    SYS_SLEEP,           /**< (unsigned ms)                                        */
    SYS_UPTIME,          /**< () → milissegundos desde o boot                      */
    SYS_MEMINFO,         /**< (struct peachos_meminfo* out)                        */
    SYS_PROCINFO,        /**< (int index, struct peachos_procinfo* out) → 1 ou 0   */
    SYS_KILL,            /**< (int pid)                                            */
    SYS_GETPID,          /**< () → pid                                             */
    SYS_POWEROFF,        /**< () — desliga a máquina                               */
    SYS_REBOOT,          /**< () — reinicia a máquina                              */
    SYS_SBRK,            /**< (int increment) → break anterior; cresce/encolhe o heap */
    SYS_RENAME,          /**< (const char* from, const char* to) — renomeia ou move */
    SYS_UNAME,           /**< (struct peachos_uname* out) — sistema, versão, ABI */
    /* --- acrescentadas depois de congelar a v1 (só se acrescenta) --- */
    SYS_DISKINFO,        /**< (int index, struct peachos_diskinfo* out) → 0, ou -ENODEV */
    /* Sockets (etapa 4b; structs e constantes em peachos/socket.h) */
    SYS_SOCKET,          /**< (int family, int type, int protocol) → fd            */
    SYS_BIND,            /**< (int fd, const struct peachos_sockaddr_in* addr, uint32_t len) */
    SYS_CONNECT,         /**< (int fd, const struct peachos_sockaddr_in* addr, uint32_t len) */
    SYS_SENDTO,          /**< (int fd, const void* buf, size_t n, int flags,
                              const struct peachos_sockaddr_in* to, uint32_t len)
                              → bytes enviados                                      */
    SYS_RECVFROM,        /**< (int fd, void* buf, size_t n, int flags,
                              struct peachos_sockaddr_in* from, uint32_t* len)
                              → bytes recebidos                                     */
    SYS_SETSOCKOPT,      /**< (int fd, int level, int option, const void* value, uint32_t len) */
    SYS_GETSOCKNAME,     /**< (int fd, struct peachos_sockaddr_in* out, uint32_t* len) */
    SYS_NETINFO,         /**< (int index, struct peachos_netinfo* out) → 0, ou -ENODEV */
    SYS_COUNT
};

/** Flags de SYS_SYSTEM. */
#define PEACHOS_SYSTEM_BACKGROUND 0x1  /**< não espera o filho terminar */

#endif
