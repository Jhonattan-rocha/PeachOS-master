; =============================================================================
; Troca de contexto para o ring 3
; -----------------------------------------------------------------------------
; Não existe instrução "pule para o ring 3". O truque é montar na pilha um
; frame igual ao que a CPU montaria ao ser interrompida em ring 3 e executar
; `iretd`, que desempilha EIP, CS, EFLAGS, ESP e SS — trocando o nível de
; privilégio porque o CS tem RPL 3.
;
; struct registers (task.h): edi=0 esi=4 ebp=8 ebx=12 edx=16 ecx=20 eax=24
;                            ip=28 cs=32 flags=36 esp=40 ss=44
; =============================================================================

[BITS 32]
section .text

global restore_general_purpose_registers
global task_return
global user_registers

; void task_return(struct registers* regs) — não retorna
task_return:
    mov ebx, [esp+4]            ; regs

    push dword [ebx+44]         ; SS do usuário
    push dword [ebx+40]         ; ESP do usuário
    mov eax, [ebx+36]
    or eax, 0x200               ; IF = 1: interrupções ligadas no programa
    push eax                    ; EFLAGS
    push dword [ebx+32]         ; CS do usuário
    push dword [ebx+28]         ; EIP

    mov ax, [ebx+44]            ; seletores de dados do usuário
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    push ebx
    call restore_general_purpose_registers
    add esp, 4

    iretd

; void restore_general_purpose_registers(struct registers* regs)
; EBX é restaurado por último porque é o ponteiro que estamos usando.
restore_general_purpose_registers:
    push ebp
    mov ebp, esp
    mov ebx, [ebp+8]
    mov edi, [ebx]
    mov esi, [ebx+4]
    mov ebp, [ebx+8]
    mov edx, [ebx+16]
    mov ecx, [ebx+20]
    mov eax, [ebx+24]
    mov ebx, [ebx+12]
    add esp, 4                  ; descarta o EBP salvo (já restauramos o do usuário)
    ret

; void user_registers(void) — seletores de dados do ring 3
user_registers:
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    ret
