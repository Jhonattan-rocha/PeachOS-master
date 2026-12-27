#include "cpu/fpu.h"
#include "cpu/cpu.h"
#include "lib/string.h"

/* Valores depois de FNINIT: todas as exceções mascaradas, precisão
 * estendida (64 bits de mantissa), arredondamento para o mais próximo. */
#define FCW_DEFAULT   0x037F
/* Exceções do SSE mascaradas, arredondamento para o mais próximo. */
#define MXCSR_DEFAULT 0x1F80

/* Deslocamentos na área do FXSAVE (Intel SDM, vol. 1, seção 10.5.1):
 *   0 FCW · 2 FSW · 4 FTW (abreviado: 0 = tudo vazio) · 24 MXCSR
 *   32..159 st0–st7 (16 bytes cada) · 160..287 xmm0–7 */
#define FXSAVE_FCW   0
#define FXSAVE_MXCSR 24

static bool available;
static struct fpu_state initial;
static struct fpu_state* owner;   /* de quem é o conteúdo atual da FPU */

static inline void fxsave(struct fpu_state* state)
{
    __asm__ volatile("fxsave %0" : "=m"(*state));
}

static inline void fxrstor(const struct fpu_state* state)
{
    __asm__ volatile("fxrstor %0" ::"m"(*state));
}

enum fpu_support fpu_init(void)
{
    uint32_t a, b, c, d;
    cpuid(1, &a, &b, &c, &d);
    uint32_t cr0 = read_cr0() & ~CR0_TS;

    if (!(d & CPUID_EDX_FPU) || !(d & CPUID_EDX_FXSR))
    {
        /* Sem FXSAVE não temos como trocar o estado entre processos com
         * segurança. Com EM=1, qualquer instrução de FPU vira #NM (exceção
         * 7) e só o programa que tentou é encerrado. */
        write_cr0(cr0 | CR0_EM);
        available = false;
        return FPU_NONE;
    }

    write_cr0((cr0 & ~CR0_EM) | CR0_MP | CR0_NE);
    bool sse = (d & CPUID_EDX_SSE) != 0;
    uint32_t cr4 = read_cr4() | CR4_OSFXSR;
    if (sse)
    {
        cr4 |= CR4_OSXMMEXCPT;
    }
    write_cr4(cr4);

    /* O estado limpo é montado à mão em vez de copiado da CPU: depois de
     * FNINIT os registradores st0–st7 continuam com o que tinham (só ficam
     * marcados como vazios), e um processo poderia ler esses restos. */
    memset(&initial, 0, sizeof(initial));
    uint16_t fcw = FCW_DEFAULT;
    memcpy(initial.data + FXSAVE_FCW, &fcw, sizeof(fcw));
    if (sse)
    {
        uint32_t mxcsr = MXCSR_DEFAULT;
        memcpy(initial.data + FXSAVE_MXCSR, &mxcsr, sizeof(mxcsr));
    }
    fxrstor(&initial);
    owner = NULL;
    available = true;
    return sse ? FPU_SSE : FPU_X87;
}

void fpu_state_init(struct fpu_state* state)
{
    memcpy(state, &initial, sizeof(*state));
}

void fpu_switch(struct fpu_state* next)
{
    if (!available || next == owner)
    {
        return;   /* a mesma tarefa volta: os registradores já são dela */
    }
    if (owner)
    {
        fxsave(owner);
    }
    fxrstor(next);
    owner = next;
}

void fpu_release(struct fpu_state* state)
{
    /* Sem isto, uma tarefa nova alocada no mesmo endereço seria tomada pela
     * dona e herdaria os registradores da que morreu. */
    if (owner == state)
    {
        owner = NULL;
    }
}
