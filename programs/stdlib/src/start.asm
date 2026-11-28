; =============================================================================
; crt0 — o primeiro código de todo programa do PeachOS
; -----------------------------------------------------------------------------
; O kernel salta para _start (o e_entry do ELF) com a pilha vazia. Aqui
; chamamos c_start, que busca argc/argv e chama main; o valor devolvido por
; main vira o código de saída do processo.
; =============================================================================

[BITS 32]

global _start
extern c_start
extern exit

section .text.entry progbits alloc exec nowrite align=16

_start:
    call c_start
    push eax                    ; código de saída = retorno de main
    call exit                   ; não retorna
.hang:
    jmp .hang
