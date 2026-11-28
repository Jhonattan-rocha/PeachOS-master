[BITS 32]
section .text

global paging_load_directory
global enable_paging

; void paging_load_directory(uint32_t* directory)
; Carregar CR3 também esvazia a TLB (exceto páginas globais, que não usamos).
paging_load_directory:
    mov eax, [esp+4]
    mov cr3, eax
    ret

; void enable_paging(void) — liga o bit PG do CR0
enable_paging:
    mov eax, cr0
    or eax, 0x80000000
    mov cr0, eax
    ret
