/*
 * selftest — testes que rodam DENTRO do PeachOS.
 *
 * Os testes unitários (tests/unit) rodam no Linux; estes exercitam o caminho
 * real: syscalls, páginas do kernel, sistema de arquivos no disco ATA.
 * Os testes de integração chamam `selftest <grupo>` e conferem o resumo.
 *
 *   selftest            todos os grupos
 *   selftest malloc     só um grupo
 *   selftest fpu-ruido  (uso interno do grupo fpu: suja a FPU até ser morto)
 *   selftest udp-ajudante PORTA
 *                       (uso interno do grupo sockets: da porta 7100, espera
 *                        300 ms, manda um datagrama para 127.0.0.1:PORTA e sai)
 */

#include "peachos.h"
#include "stdio/stdio.h"
#include "stdlib/stdlib.h"
#include "string/string.h"
#include "errno.h"
#include "sys/socket.h"
#include "arpa/inet.h"
#include <stddef.h>

static int checks = 0;
static int failures = 0;

#define CHECK(cond)                                                    \
    do                                                                 \
    {                                                                  \
        checks++;                                                      \
        if (!(cond))                                                   \
        {                                                              \
            failures++;                                                \
            printf("  FALHOU (linha %d): %s\n", __LINE__, #cond);     \
        }                                                              \
    } while (0)

/* ------------------------------------------------------------------------ */

static void test_malloc(void)
{
    /* Muitas alocações pequenas: o malloc antigo parava em 256. */
    enum { COUNT = 3000 };
    static unsigned char* ptrs[COUNT];
    int ok = 1;
    for (int i = 0; i < COUNT; i++)
    {
        size_t n = 1 + (size_t)(i * 37) % 300;
        ptrs[i] = malloc(n);
        if (!ptrs[i])
        {
            ok = 0;
            break;
        }
        memset(ptrs[i], i & 0xFF, n);
    }
    CHECK(ok);
    CHECK(malloc_check() == 0);

    int intact = 1;
    for (int i = 0; i < COUNT && ptrs[i]; i++)
    {
        size_t n = 1 + (size_t)(i * 37) % 300;
        for (size_t k = 0; k < n; k++)
        {
            intact &= ptrs[i][k] == (unsigned char)(i & 0xFF);
        }
    }
    CHECK(intact);

    for (int i = 0; i < COUNT; i += 2)
    {
        free(ptrs[i]);
    }
    for (int i = 1; i < COUNT; i += 2)
    {
        ptrs[i] = realloc(ptrs[i], 700);
        CHECK(ptrs[i] != NULL);
    }
    for (int i = 1; i < COUNT; i += 2)
    {
        free(ptrs[i]);
    }
    CHECK(malloc_check() == 0);

    /* Um bloco grande, escrito nas pontas (páginas reais do kernel). */
    size_t big = 4 * 1024 * 1024;
    unsigned char* p = malloc(big);
    CHECK(p != NULL);
    if (p)
    {
        p[0] = 0x11;
        p[big - 1] = 0x22;
        CHECK(p[0] == 0x11 && p[big - 1] == 0x22);
        free(p);
    }

    /* Esgotar o heap (32 MiB) devolve NULL em vez de travar. */
    void* chunks[64];
    int got = 0;
    while (got < 64 && (chunks[got] = malloc(1024 * 1024)) != NULL)
    {
        got++;
    }
    CHECK(got >= 20 && got < 64);
    for (int i = 0; i < got; i++)
    {
        free(chunks[i]);
    }
    CHECK(malloc_check() == 0);

    struct malloc_stats st;
    malloc_get_stats(&st);
    CHECK(st.free_blocks == 1);   /* tudo livre se juntou num bloco só */
}

/* ------------------------------------------------------------------------ */

#define TEXT_FILE "0:/STTEXT.TXT"
#define BIN_FILE  "0:/STBIN.DAT"

static void test_files(void)
{
    /* Texto com fprintf, atravessando várias vezes o buffer de 512 bytes. */
    FILE* f = fopen(TEXT_FILE, "w");
    CHECK(f != NULL);
    if (!f)
    {
        return;
    }
    for (int i = 0; i < 200; i++)
    {
        fprintf(f, "linha %d de teste\n", i);
    }
    CHECK(fclose(f) == 0);

    f = fopen(TEXT_FILE, "r");
    CHECK(f != NULL);
    char line[64];
    char expected[64];
    int lines = 0, mismatches = 0;
    while (fgets(line, sizeof(line), f))
    {
        snprintf(expected, sizeof(expected), "linha %d de teste\n", lines);
        mismatches += strcmp(line, expected) != 0;
        lines++;
    }
    CHECK(lines == 200);
    CHECK(mismatches == 0);
    CHECK(feof(f) && !ferror(f));
    fclose(f);

    /* Binário em pedaços desalinhados. */
    enum { SIZE = 10000 };
    static unsigned char data[SIZE], back[SIZE];
    for (int i = 0; i < SIZE; i++)
    {
        data[i] = (unsigned char)(i * 7 + 3);
    }
    f = fopen(BIN_FILE, "wb");
    for (int i = 0; i < SIZE; i += 7)
    {
        fwrite(data + i, 1, (size_t)(SIZE - i < 7 ? SIZE - i : 7), f);
    }
    fclose(f);

    f = fopen(BIN_FILE, "rb");
    size_t got = 0, n;
    while ((n = fread(back + got, 1, 13, f)) > 0)
    {
        got += n;
    }
    CHECK(got == SIZE);
    CHECK(memcmp(data, back, SIZE) == 0);

    /* fseek/ftell levam o buffer em conta. */
    CHECK(fseek(f, 5000, PEACHOS_SEEK_SET) == 0);
    CHECK(ftell(f) == 5000);
    CHECK(fgetc(f) == data[5000]);
    unsigned char ten[10];
    fread(ten, 1, 10, f);
    CHECK(ftell(f) == 5011);
    rewind(f);
    CHECK(fgetc(f) == data[0]);
    fclose(f);

    /* "a" acrescenta no fim. */
    f = fopen(TEXT_FILE, "a");
    fputs("ultima\n", f);
    fclose(f);
    struct peachos_stat st;
    CHECK(stat(TEXT_FILE, &st) == 0);
    f = fopen(TEXT_FILE, "r");
    fseek(f, -7, PEACHOS_SEEK_END);
    CHECK(fgets(line, sizeof(line), f) && strcmp(line, "ultima\n") == 0);
    fclose(f);

    /* Erros vêm em errno. */
    errno = 0;
    CHECK(fopen("0:/NAO/EXISTE.TXT", "r") == NULL && errno == ENOENT);
    CHECK(fopen(TEXT_FILE, "x") == NULL && errno == EINVARG);

    /* Funções de texto usadas para ler manifestos. */
    char* copy = strdup("nome=editor");
    CHECK(copy && strcmp(copy, "nome=editor") == 0);
    CHECK(strstr(copy, "=") == copy + 4);
    free(copy);
    char* end;
    CHECK(strtol("1.20", &end, 10) == 1 && *end == '.');

    unlink(TEXT_FILE);
    unlink(BIN_FILE);
    CHECK(stat(TEXT_FILE, &st) < 0);
}

/* ------------------------------------------------------------------------ */
/* FPU/SSE: cada processo tem os seus registradores de ponto flutuante      */
/* (src/cpu/fpu.h). Um processo "barulhento" suja a FPU sem parar enquanto   */
/* este confere que os seus registradores sobrevivem às trocas de tarefa.   */

#define FCW_DEFAULT   0x037F   /* depois de FNINIT */
#define MXCSR_DEFAULT 0x1F80

/* Tudo o que um programa guarda na FPU entre duas instruções. */
struct fpu_regs
{
    uint8_t xmm[128];   /* xmm0–7 */
    double st[8];       /* a pilha do x87 */
    uint16_t fcw;       /* palavra de controle do x87 */
    uint32_t mxcsr;     /* palavra de controle do SSE */
};
_Static_assert(offsetof(struct fpu_regs, st) == 128, "deslocamentos usados no assembly");
_Static_assert(offsetof(struct fpu_regs, fcw) == 192, "deslocamentos usados no assembly");
_Static_assert(offsetof(struct fpu_regs, mxcsr) == 196, "deslocamentos usados no assembly");

static uint8_t fx_area[512] __attribute__((aligned(16)));

/*
 * Carrega @p in na FPU, dorme (outro processo roda e usa a FPU), e guarda o
 * que ficou nos registradores em @p out. Tudo num bloco só de assembly,
 * syscall incluída (int 0x80 direto), para o compilador não se meter entre
 * carregar e conferir.
 */
static void fpu_hold_across_sleep(const struct fpu_regs* in, struct fpu_regs* out, unsigned ms)
{
    __asm__ volatile(
        "fldcw 192(%[in])\n\t"
        "ldmxcsr 196(%[in])\n\t"
        "movdqu   0(%[in]), %%xmm0\n\t"
        "movdqu  16(%[in]), %%xmm1\n\t"
        "movdqu  32(%[in]), %%xmm2\n\t"
        "movdqu  48(%[in]), %%xmm3\n\t"
        "movdqu  64(%[in]), %%xmm4\n\t"
        "movdqu  80(%[in]), %%xmm5\n\t"
        "movdqu  96(%[in]), %%xmm6\n\t"
        "movdqu 112(%[in]), %%xmm7\n\t"
        "fldl 128(%[in])\n\t"   /* no fim, st0 = st[7] ... st7 = st[0] */
        "fldl 136(%[in])\n\t"
        "fldl 144(%[in])\n\t"
        "fldl 152(%[in])\n\t"
        "fldl 160(%[in])\n\t"
        "fldl 168(%[in])\n\t"
        "fldl 176(%[in])\n\t"
        "fldl 184(%[in])\n\t"
        "pushl %[ms]\n\t"       /* msleep(ms): o argumento no topo da pilha */
        "movl %[nr], %%eax\n\t"
        "int $0x80\n\t"
        "addl $4, %%esp\n\t"
        "fnstcw 192(%[out])\n\t"
        "stmxcsr 196(%[out])\n\t"
        "movdqu %%xmm0,   0(%[out])\n\t"
        "movdqu %%xmm1,  16(%[out])\n\t"
        "movdqu %%xmm2,  32(%[out])\n\t"
        "movdqu %%xmm3,  48(%[out])\n\t"
        "movdqu %%xmm4,  64(%[out])\n\t"
        "movdqu %%xmm5,  80(%[out])\n\t"
        "movdqu %%xmm6,  96(%[out])\n\t"
        "movdqu %%xmm7, 112(%[out])\n\t"
        "fstpl 184(%[out])\n\t"
        "fstpl 176(%[out])\n\t"
        "fstpl 168(%[out])\n\t"
        "fstpl 160(%[out])\n\t"
        "fstpl 152(%[out])\n\t"
        "fstpl 144(%[out])\n\t"
        "fstpl 136(%[out])\n\t"
        "fstpl 128(%[out])\n\t"
        :
        : [in] "r"(in), [out] "r"(out), [ms] "r"(ms), [nr] "i"(SYS_SLEEP)
        : "eax", "memory", "cc");
}

static void fpu_default_control(void)
{
    static const uint16_t fcw = FCW_DEFAULT;
    static const uint32_t mxcsr = MXCSR_DEFAULT;
    __asm__ volatile("fldcw %0\n\tldmxcsr %1" ::"m"(fcw), "m"(mxcsr));
}

/* O processo barulhento: enche a FPU com outros valores e outras palavras
 * de controle, sem parar, até ser morto pelo teste. */
static void fpu_noise(void)
{
    static struct fpu_regs noise;
    memset(noise.xmm, 0xA5, sizeof(noise.xmm));
    for (int i = 0; i < 8; i++)
    {
        noise.st[i] = -1234.5 * (i + 1);
    }
    noise.fcw = 0x007F;     /* precisão simples */
    noise.mxcsr = 0x9F80;   /* flush-to-zero */
    for (;;)
    {
        __asm__ volatile(
            "fldcw 192(%0)\n\t"
            "ldmxcsr 196(%0)\n\t"
            "movdqu   0(%0), %%xmm0\n\t"
            "movdqu  16(%0), %%xmm1\n\t"
            "movdqu  32(%0), %%xmm2\n\t"
            "movdqu  48(%0), %%xmm3\n\t"
            "movdqu  64(%0), %%xmm4\n\t"
            "movdqu  80(%0), %%xmm5\n\t"
            "movdqu  96(%0), %%xmm6\n\t"
            "movdqu 112(%0), %%xmm7\n\t"
            "fldl 128(%0)\n\tfldl 136(%0)\n\tfldl 144(%0)\n\tfldl 152(%0)\n\t"
            "fldl 160(%0)\n\tfldl 168(%0)\n\tfldl 176(%0)\n\tfldl 184(%0)\n\t"
            "movl $200000, %%ecx\n"
            "1:\n\t"
            "decl %%ecx\n\t"
            "jnz 1b\n\t"
            "fstp %%st(0)\n\tfstp %%st(0)\n\tfstp %%st(0)\n\tfstp %%st(0)\n\t"
            "fstp %%st(0)\n\tfstp %%st(0)\n\tfstp %%st(0)\n\tfstp %%st(0)\n\t"
            :
            : "r"(&noise)
            : "ecx", "memory", "cc");
    }
}

static void test_fpu(void)
{
    /* 1. Estado inicial limpo: palavras de controle padrão e NADA do que o
     *    processo anterior deixou nos registradores. */
    __asm__ volatile("fxsave %0" : "=m"(fx_area));
    uint16_t fcw, fsw;
    uint32_t mxcsr;
    memcpy(&fcw, fx_area + 0, sizeof(fcw));
    memcpy(&fsw, fx_area + 2, sizeof(fsw));
    memcpy(&mxcsr, fx_area + 24, sizeof(mxcsr));
    CHECK(fcw == FCW_DEFAULT);
    CHECK(mxcsr == MXCSR_DEFAULT);
    CHECK(fx_area[4] == 0);          /* pilha do x87 vazia */
    CHECK((fsw & 0x3800) == 0);      /* topo da pilha na posição 0 */
    int dirty = 0;
    for (int i = 32; i < 288; i++)   /* st0–st7 e xmm0–7 */
    {
        dirty += fx_area[i] != 0;
    }
    CHECK(dirty == 0);

    /* 2. O barulho: outro processo usando a FPU o tempo todo. */
    struct command_argument noise_arg = { "fpu-ruido", NULL };
    struct command_argument program = { "selftest", &noise_arg };
    int noise = peachos_system_flags(&program, PEACHOS_SYSTEM_BACKGROUND);
    CHECK(noise > 0);

    /* 3. Registradores e palavras de controle atravessam as trocas. */
    static struct fpu_regs in, out;
    int lost = 0;
    for (int round = 0; round < 20; round++)
    {
        for (int i = 0; i < 128; i++)
        {
            in.xmm[i] = (uint8_t)(round * 7 + i);
        }
        for (int i = 0; i < 8; i++)
        {
            in.st[i] = round + i / 8.0 + 0.125;
        }
        in.fcw = 0x0F7F;     /* arredonda para zero */
        in.mxcsr = 0xFF80;   /* arredonda para zero + flush-to-zero */
        memset(&out, 0, sizeof(out));
        fpu_hold_across_sleep(&in, &out, 10);
        lost += memcmp(in.xmm, out.xmm, sizeof(in.xmm)) != 0 || memcmp(in.st, out.st, sizeof(in.st)) != 0 ||
                in.fcw != out.fcw || in.mxcsr != out.mxcsr;
    }
    fpu_default_control();
    CHECK(lost == 0);

    /* 4. Uma conta comum em C (o gcc usa o x87), longa o bastante para ser
     *    interrompida várias vezes pelo barulho: soma de 1/i² até 10⁶. */
    volatile int n = 1000000;
    double sum = 0.0;
    for (int i = 1; i <= n; i++)
    {
        double x = i;
        sum += 1.0 / (x * x);
    }
    double error = sum - 1.64493306684872653;   /* π²/6 − 1/n + 1/(2n²) */
    CHECK(error < 1e-9 && error > -1e-9);

    CHECK(noise <= 0 || kill(noise) == 0);
}

/* ------------------------------------------------------------------------ */
/* Sockets: tudo pelo loopback (127.0.0.1), que funciona com ou sem placa.   */

#define HELPER_PORT 7100

static struct sockaddr_in loopback(uint16_t port)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}

static int udp_bound(uint16_t port)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = loopback(port);
    if (fd >= 0 && bind(fd, (struct sockaddr*)&a, sizeof(a)) < 0)
    {
        close(fd);
        return -1;
    }
    return fd;
}

static int send_text(int fd, uint16_t port, const char* text)
{
    struct sockaddr_in to = loopback(port);
    return sendto(fd, text, strlen(text), 0, (struct sockaddr*)&to, sizeof(to));
}

/* Lê um datagrama como texto (sem esperar). */
static int recv_text(int fd, char* out, size_t size, int flags)
{
    int n = recvfrom(fd, out, size - 1, flags | MSG_DONTWAIT, NULL, NULL);
    out[n > 0 ? n : 0] = '\0';
    return n;
}

/* O processo ajudante: prova que recvfrom bloqueia e é acordado. */
static int udp_helper(uint16_t port)
{
    int fd = udp_bound(HELPER_PORT);
    msleep(300);
    int res = send_text(fd, port, "acordou");
    return res == 7 ? 0 : 1;   /* sai sem close: o kernel fecha o socket */
}

static void test_sockets(void)
{
    char buf[64];

    /* 1. Criar: só IPv4 e UDP por enquanto. */
    CHECK(socket(99, SOCK_DGRAM, 0) == -EAFNOSUPPORT);
    CHECK(socket(AF_INET, SOCK_STREAM, 0) == -EPROTONOSUPPORT);
    CHECK(socket(AF_INET, SOCK_DGRAM, IPPROTO_TCP) == -EPROTONOSUPPORT);

    /* 2. bind: porta única, endereço nosso, uma vez só. */
    int a = udp_bound(7001);
    CHECK(a >= 0);
    CHECK(udp_bound(7001) < 0);
    int b = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(b >= 0);
    struct sockaddr_in addr = loopback(7001);
    CHECK(bind(b, (struct sockaddr*)&addr, sizeof(addr)) == -EADDRINUSE);
    addr = loopback(7002);
    inet_pton(AF_INET, "10.9.9.9", &addr.sin_addr);
    CHECK(bind(b, (struct sockaddr*)&addr, sizeof(addr)) == -EADDRNOTAVAIL);
    CHECK(bind(b, (struct sockaddr*)&addr, 8) == -EINVARG);           /* tamanho curto */
    addr.sin_family = 99;
    CHECK(bind(b, (struct sockaddr*)&addr, sizeof(addr)) == -EAFNOSUPPORT);
    addr = loopback(7005);
    CHECK(bind(a, (struct sockaddr*)&addr, sizeof(addr)) == -EINVARG);  /* já tem porta */

    /* 3. Sem bind, o primeiro envio escolhe uma porta efêmera. */
    CHECK(send_text(b, 7001, "ola") == 3);
    struct sockaddr_in me;
    socklen_t len = sizeof(me);
    CHECK(getsockname(b, (struct sockaddr*)&me, &len) == 0);
    uint16_t b_port = ntohs(me.sin_port);
    CHECK(len == sizeof(me) && me.sin_family == AF_INET);
    CHECK(b_port >= 49152);
    CHECK(me.sin_addr.s_addr == INADDR_ANY);

    /* 4. Chega com o remetente certo; um datagrama por leitura. */
    struct sockaddr_in from;
    len = sizeof(from);
    int n = recvfrom(a, buf, sizeof(buf), MSG_DONTWAIT, (struct sockaddr*)&from, &len);
    CHECK(n == 3 && memcmp(buf, "ola", 3) == 0);
    CHECK(ntohs(from.sin_port) == b_port && from.sin_addr.s_addr == htonl(INADDR_LOOPBACK));
    CHECK(recv_text(a, buf, sizeof(buf), 0) == -EAGAIN);

    /* 5. PEEK não tira da fila; o resto de um datagrama grande se perde. */
    send_text(b, 7001, "abcdefghij");
    send_text(b, 7001, "segundo");
    CHECK(recv(a, buf, 4, MSG_PEEK | MSG_DONTWAIT) == 4);
    CHECK(recv(a, buf, 4, MSG_DONTWAIT) == 4 && memcmp(buf, "abcd", 4) == 0);
    CHECK(recv_text(a, buf, sizeof(buf), 0) == 7 && strcmp(buf, "segundo") == 0);

    /* 6. Ponteiro inválido: -EFAULT, e o datagrama continua na fila. */
    send_text(b, 7001, "fica");
    CHECK(recv(a, (void*)0x10, 8, MSG_DONTWAIT) == -EFAULT);
    CHECK(recv_text(a, buf, sizeof(buf), 0) == 4 && strcmp(buf, "fica") == 0);

    /* 7. Endereço truncado: copia o que cabe e diz o tamanho real. */
    memset(&me, 0xAA, sizeof(me));
    len = 4;
    CHECK(getsockname(a, (struct sockaddr*)&me, &len) == 0);
    CHECK(len == sizeof(me) && me.sin_family == AF_INET && me.sin_port == htons(7001));
    CHECK(me.sin_addr.s_addr == 0xAAAAAAAAu);

    /* 8. connect: destino padrão (send, write) e filtro do que chega. */
    int c = udp_bound(7003);
    addr = loopback(7001);
    CHECK(send(c, "x", 1, 0) == -EDESTADDRREQ);
    CHECK(connect(c, (struct sockaddr*)&addr, sizeof(addr)) == 0);
    CHECK(write(c, "por write", 9) == 9);
    CHECK(recv_text(a, buf, sizeof(buf), 0) == 9 && strcmp(buf, "por write") == 0);
    send_text(b, 7003, "estranho");                /* b não é o par de c */
    send_text(a, 7003, "do par");
    CHECK(read(c, buf, sizeof(buf)) == 6 && memcmp(buf, "do par", 6) == 0);
    CHECK(recv_text(c, buf, sizeof(buf), 0) == -EAGAIN);
    struct sockaddr unspec = { .sa_family = AF_UNSPEC };
    CHECK(connect(c, &unspec, sizeof(unspec)) == 0);
    send_text(b, 7003, "agora sim");
    CHECK(recv_text(c, buf, sizeof(buf), 0) == 9);

    /* 9. Erros de envio. */
    static char big[PEACHOS_UDP_PAYLOAD_MAX + 1];
    struct sockaddr_in to = loopback(7001);
    CHECK(sendto(b, big, sizeof(big), 0, (struct sockaddr*)&to, sizeof(to)) == -EMSGSIZE);
    CHECK(sendto(b, big, sizeof(big) - 1, 0, (struct sockaddr*)&to, sizeof(to)) == PEACHOS_UDP_PAYLOAD_MAX);
    CHECK(recv(a, big, sizeof(big), MSG_DONTWAIT) == PEACHOS_UDP_PAYLOAD_MAX);
    to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    CHECK(sendto(b, "x", 1, 0, (struct sockaddr*)&to, sizeof(to)) == -EACCES);
    int on = 1;
    CHECK(setsockopt(b, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) == 0);
    CHECK(sendto(b, "x", 1, 0, (struct sockaddr*)&to, sizeof(to)) != -EACCES);
    to = loopback(0);
    CHECK(sendto(b, "x", 1, 0, (struct sockaddr*)&to, sizeof(to)) == -EINVARG);   /* porta 0 */
    to = loopback(7001);
    inet_pton(AF_INET, "8.8.8.8", &to.sin_addr);
    CHECK(sendto(a, "x", 1, 0, (struct sockaddr*)&to, sizeof(to)) == -EINVARG);   /* a é só do 127.0.0.1 */
    CHECK(send(1, "x", 1, 0) == -ENOTSOCK);
    CHECK(send(15, "x", 1, 0) == -EBADF);
    CHECK(lseek(a, 0, PEACHOS_SEEK_SET) == -ESEEK);
    CHECK(recv(a, buf, sizeof(buf), 0x1000) == -EINVARG);                          /* flag desconhecida */
    CHECK(setsockopt(a, 99, SO_RCVTIMEO, &on, sizeof(on)) == -ENOPROTOOPT);
    CHECK(setsockopt(a, SOL_SOCKET, 999, &on, sizeof(on)) == -ENOPROTOOPT);
    struct timeval bad = { 0, 1000000 };
    CHECK(setsockopt(a, SOL_SOCKET, SO_RCVTIMEO, &bad, sizeof(bad)) == -EINVARG);

    /* 10. Prazo: SO_RCVTIMEO devolve -EAGAIN depois do tempo, nem antes. */
    struct timeval tv = { 0, 200000 };
    CHECK(setsockopt(a, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0);
    unsigned t0 = uptime_ms();
    CHECK(recv(a, buf, sizeof(buf), 0) == -EAGAIN);
    unsigned waited = uptime_ms() - t0;
    CHECK(waited >= 190 && waited < 1000);
    struct timeval tiny = { 0, 1 };   /* 1 µs ainda é um prazo, não "para sempre" */
    CHECK(setsockopt(a, SOL_SOCKET, SO_RCVTIMEO, &tiny, sizeof(tiny)) == 0);
    t0 = uptime_ms();
    CHECK(recv(a, buf, sizeof(buf), 0) == -EAGAIN);
    CHECK(uptime_ms() - t0 < 100);

    /* 11. Bloqueio de verdade: outro processo manda daqui a 300 ms. */
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(a, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct command_argument helper_port = { "7001", NULL };
    struct command_argument helper_arg = { "udp-ajudante", &helper_port };
    struct command_argument helper = { "selftest", &helper_arg };
    t0 = uptime_ms();
    CHECK(peachos_system_flags(&helper, PEACHOS_SYSTEM_BACKGROUND) > 0);
    len = sizeof(from);
    n = recvfrom(a, buf, sizeof(buf) - 1, 0, (struct sockaddr*)&from, &len);
    waited = uptime_ms() - t0;
    CHECK(n == 7 && memcmp(buf, "acordou", 7) == 0);
    CHECK(ntohs(from.sin_port) == HELPER_PORT);
    CHECK(waited >= 250 && waited < 4000);   /* esperou o ajudante, não o prazo */

    /* 12. O ajudante saiu sem close: o kernel fechou o socket dele e a
     *     porta voltou a ficar livre. */
    int again = -1;
    for (int i = 0; i < 40 && again < 0; i++)
    {
        again = udp_bound(HELPER_PORT);
        if (again < 0)
        {
            msleep(50);
        }
    }
    CHECK(again >= 0);

    /* 13. close solta a porta na hora. */
    CHECK(close(a) == 0);
    a = udp_bound(7001);
    CHECK(a >= 0);

    /* 14. A placa, se houver: eth0. */
    struct peachos_netinfo info;
    int res = peachos_netinfo(0, &info);
    CHECK(res == -ENODEV || (res == 0 && strcmp(info.name, "eth0") == 0));
    CHECK(peachos_netinfo(1, &info) == -ENODEV);

    close(again);
    close(a);
    close(b);
    close(c);
}

/* ------------------------------------------------------------------------ */

struct group
{
    const char* name;
    void (*run)(void);
};

static const struct group groups[] = {
    { "malloc", test_malloc },
    { "files",  test_files },
    { "fpu",    test_fpu },
    { "sockets", test_sockets },
};

int main(int argc, char** argv)
{
    const char* only = argc > 1 ? argv[1] : NULL;
    int ran = 0;
    if (only && strcmp(only, "fpu-ruido") == 0)
    {
        fpu_noise();
    }
    if (only && strcmp(only, "udp-ajudante") == 0 && argc > 2)
    {
        return udp_helper((uint16_t)atoi(argv[2]));
    }

    for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); i++)
    {
        if (only && strcmp(only, groups[i].name) != 0)
        {
            continue;
        }
        int before = failures;
        groups[i].run();
        printf("  %-8s %s\n", groups[i].name, failures == before ? "ok" : "FALHOU");
        ran++;
    }

    if (!ran)
    {
        printf("selftest: grupo desconhecido '%s'\n", only);
        return 2;
    }
    printf("selftest: %d verificacoes, %d falhas\n", checks, failures);
    return failures ? 1 : 0;
}
