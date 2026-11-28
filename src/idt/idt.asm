; =============================================================================
; Stubs de interrupção
; -----------------------------------------------------------------------------
; Cada vetor 0..255 tem um stub que deixa a pilha num formato único
; (struct interrupt_frame em idt.h) e chama interrupt_handler(frame).
;
; Algumas exceções (8, 10–14, 17, 21, 29, 30) recebem um código de erro
; empilhado pela própria CPU; as demais não. Para o frame ficar igual em
; todos os casos, os stubs das outras empilham um 0 no lugar. O código
; original usava um único stub para todas e ficava desalinhado (bug I02).
;
; Retorno de valores: o tratador em C escreve o resultado de uma syscall em
; frame->eax; o `popad` coloca esse valor em EAX antes do `iretd`. (O código
; original guardava o resultado numa variável global `tmp_res`.)
; =============================================================================

[BITS 32]
section .text

extern interrupt_handler

global idt_load
global enable_interrupts
global disable_interrupts
global interrupt_pointer_table

; void idt_load(struct idtr_desc* ptr)
idt_load:
    mov eax, [esp+4]
    lidt [eax]
    ret

enable_interrupts:
    sti
    ret

disable_interrupts:
    cli
    ret

%macro ISR_NOERR 1
isr%1:
    push dword 0                ; código de erro falso
    push dword %1               ; número do vetor
    jmp isr_common
%endmacro

%macro ISR_ERR 1
isr%1:
    push dword %1               ; a CPU já empilhou o código de erro
    jmp isr_common
%endmacro

isr_common:
    pushad
    cld                         ; o C assume a flag de direção zerada
    push esp                    ; argumento: struct interrupt_frame*
    call interrupt_handler
    add esp, 4
    popad
    add esp, 8                  ; descarta int_no e error_code
    iretd

%assign i 0
%rep 256
    %if i == 8 || (i >= 10 && i <= 14) || i == 17 || i == 21 || i == 29 || i == 30
        ISR_ERR i
    %else
        ISR_NOERR i
    %endif
%assign i i+1
%endrep

section .rodata
interrupt_pointer_table:
%assign i 0
%rep 256
    dd isr %+ i
%assign i i+1
%endrep
