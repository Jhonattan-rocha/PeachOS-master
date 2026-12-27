#ifndef PEACHOS_FPU_H
#define PEACHOS_FPU_H

/**
 * @file fpu.h
 * @brief Registradores de ponto flutuante (x87) e SIMD (SSE) por processo.
 *
 * Além dos registradores gerais, um programa usa os da FPU: st0–st7, xmm0–7
 * e as palavras de controle (FCW, MXCSR). Se dois processos usam ponto
 * flutuante e o kernel não troca esses registradores junto com os outros,
 * um processo enxerga (e estraga) as contas do outro.
 *
 * Como o kernel troca:
 *
 *   - o kernel NUNCA usa esses registradores (compilado com
 *     -mgeneral-regs-only). Então, entre uma interrupção e a volta para o
 *     programa, eles continuam exatamente como o programa os deixou;
 *   - o kernel lembra de QUEM é o conteúdo atual (o "dono"). Só quando a CPU
 *     vai para uma tarefa diferente do dono é que ele faz FXSAVE no dono e
 *     FXRSTOR na tarefa nova. Uma syscall que volta para o mesmo programa
 *     não custa nada;
 *   - todo processo começa com um estado limpo (zeros e as palavras de
 *     controle padrão), nunca com o que o processo anterior deixou.
 *
 * Detalhes e alternativas (troca "preguiçosa" com CR0.TS, e por que não):
 * docs/conceitos/04-processos.md.
 */

#include <stdint.h>
#include <stdbool.h>

/** A área do FXSAVE: 512 bytes, alinhada em 16 (senão a CPU dá #GP). */
struct fpu_state
{
    uint8_t data[512];
} __attribute__((aligned(16)));

enum fpu_support
{
    FPU_NONE,   /* sem FXSAVE: ponto flutuante desligado (CR0.EM)        */
    FPU_X87,    /* x87 com FXSAVE, sem SSE                               */
    FPU_SSE,    /* x87 + SSE: o normal (qualquer CPU dos últimos 20 anos) */
};

/** Liga a FPU (CR0) e o SSE (CR4), se a CPU tiver; prepara o estado limpo. */
enum fpu_support fpu_init(void);

/** Estado inicial de uma tarefa nova. */
void fpu_state_init(struct fpu_state* state);

/** Antes de voltar para uma tarefa: os registradores passam a ser os dela. */
void fpu_switch(struct fpu_state* next);

/** A tarefa dona de @p state vai ser liberada: não há o que salvar nela. */
void fpu_release(struct fpu_state* state);

#endif
