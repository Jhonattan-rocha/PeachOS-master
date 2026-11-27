; =============================================================================
; PeachOS — bootloader (setor 0 do disco, também chamado de MBR)
; -----------------------------------------------------------------------------
; A BIOS copia este setor para 0x7C00 e salta para cá em modo real (16 bits).
; Este código:
;
;   1. zera os registradores de segmento e cria uma pilha logo abaixo de nós;
;   2. carrega uma GDT mínima e liga o modo protegido (CR0.PE = 1);
;   3. habilita a linha A20 (sem ela o bit 20 dos endereços fica preso em 0);
;   4. lê o kernel do disco para 0x00100000 (1 MiB) via ATA PIO, modo LBA28;
;   5. salta para o kernel.
;
; Onde está o kernel no disco?
;   O disco é um volume FAT16. Os setores *reservados* do FAT (do setor 0 até
;   ReservedSectors-1) não pertencem a nenhum arquivo: o setor 0 é este
;   bootloader e os demais guardam o kernel (gravado por tools/mkimage.py).
;
; O BPB (BIOS Parameter Block) abaixo é só um MOLDE. Ao gerar a imagem,
; o mkfs.fat escreve a geometria real e o mkimage.py enxerta este código em
; volta dela (bytes 0..2 e 62..511). Por isso lemos ReservedSectors do BPB
; em tempo de execução em vez de fixar uma constante: o código antigo usava
; `mov ecx, 100` e deixou de carregar o fim do kernel quando ele passou de
; 100 setores (bug B01 em docs/bugs/ANALISE.md).
; =============================================================================

ORG 0x7C00
BITS 16

CODE_SEG         equ gdt_code - gdt_start
DATA_SEG         equ gdt_data - gdt_start
KERNEL_LOAD_ADDR equ 0x00100000
SECTORS_PER_READ equ 128            ; o registrador de contagem do ATA tem 8 bits

; ATA — barramento primário, disco mestre
ATA_DATA         equ 0x1F0
ATA_SECTOR_COUNT equ 0x1F2
ATA_LBA_LOW      equ 0x1F3
ATA_LBA_MID      equ 0x1F4
ATA_LBA_HIGH     equ 0x1F5
ATA_DRIVE_HEAD   equ 0x1F6
ATA_STATUS       equ 0x1F7
ATA_COMMAND      equ 0x1F7
ATA_CMD_READ     equ 0x20
ATA_SR_BSY       equ 0x80
ATA_SR_DF        equ 0x20
ATA_SR_DRQ       equ 0x08
ATA_SR_ERR       equ 0x01

jmp short start
nop

; -----------------------------------------------------------------------------
; BPB FAT16 (molde; substituído pelo mkfs.fat na imagem final)
; -----------------------------------------------------------------------------
OEMIdentifier           db 'PEACHOS '
BytesPerSector          dw 512
SectorsPerCluster       db 4
ReservedSectors         dw 1024
FATCopies               db 2
RootDirEntries          dw 512
NumSectors              dw 0
MediaType               db 0xF8
SectorsPerFat           dw 64
SectorsPerTrack         dw 32
NumberOfHeads           dw 64
HiddenSectors           dd 0
SectorsBig              dd 65536

; BPB estendido (DOS 4.0)
DriveNumber             db 0x80
WinNTBit                db 0x00
Signature               db 0x29
VolumeID                dd 0xD1050000
VolumeIDString          db 'PEACHOS    '
SystemIDString          db 'FAT16   '

; -----------------------------------------------------------------------------
; Modo real
; -----------------------------------------------------------------------------
start:
    jmp 0:step2                     ; garante CS = 0 (algumas BIOS usam 07C0:0000)

step2:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov sp, 0x7C00                  ; a pilha cresce para baixo, longe do nosso código

    lgdt [gdt_descriptor]
    mov eax, cr0
    or eax, 0x1
    mov cr0, eax
    jmp CODE_SEG:load32             ; o far jump recarrega CS e esvazia o pipeline

; -----------------------------------------------------------------------------
; GDT mínima: segmentos de código e dados planos (base 0, limite 4 GiB).
; O kernel instala a GDT definitiva (com segmentos de usuário e TSS) depois.
; -----------------------------------------------------------------------------
gdt_start:
gdt_null:
    dq 0
gdt_code:                           ; seletor 0x08
    dw 0xFFFF                       ; limite 0..15
    dw 0                            ; base 0..15
    db 0                            ; base 16..23
    db 0x9A                         ; presente, ring 0, código, executável/legível
    db 11001111b                    ; granularidade 4 KiB, 32 bits, limite 16..19
    db 0                            ; base 24..31
gdt_data:                           ; seletor 0x10
    dw 0xFFFF
    dw 0
    db 0
    db 0x92                         ; presente, ring 0, dados, leitura/escrita
    db 11001111b
    db 0
gdt_end:

gdt_descriptor:
    dw gdt_end - gdt_start - 1
    dd gdt_start

; -----------------------------------------------------------------------------
; Modo protegido
; -----------------------------------------------------------------------------
BITS 32
load32:
    mov ax, DATA_SEG
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x7C00

    ; A20 "rápido" pelo controlador do sistema (porta 0x92)
    in al, 0x92
    or al, 2
    out 0x92, al

    ; Carrega os setores 1 .. ReservedSectors-1 em blocos de até 128 setores
    movzx ecx, word [ReservedSectors]
    dec ecx                         ; o setor 0 somos nós
    mov eax, 1                      ; LBA inicial
    mov edi, KERNEL_LOAD_ADDR
.next_chunk:
    test ecx, ecx
    jz .loaded
    mov ebx, ecx
    cmp ebx, SECTORS_PER_READ
    jbe .read
    mov ebx, SECTORS_PER_READ
.read:
    call ata_lba_read               ; EAX = LBA, EBX = setores, EDI = destino (avança)
    add eax, ebx
    sub ecx, ebx
    jmp .next_chunk

.loaded:
    jmp CODE_SEG:KERNEL_LOAD_ADDR

; -----------------------------------------------------------------------------
; ata_lba_read — lê EBX setores (1..255) a partir do LBA em EAX para [EDI].
; Preserva EAX, EBX, ECX; EDI termina logo após o último byte lido.
; Em caso de erro do disco, mostra uma mensagem e para a máquina.
; -----------------------------------------------------------------------------
ata_lba_read:
    push eax
    push ebx
    push ecx
    push edx
    mov ecx, eax                    ; guarda o LBA

    call ata_wait_not_busy

    shr eax, 24                     ; bits 24..27 do LBA + modo LBA + mestre
    and al, 0x0F
    or al, 0xE0
    mov dx, ATA_DRIVE_HEAD
    out dx, al

    mov al, bl
    mov dx, ATA_SECTOR_COUNT
    out dx, al

    mov eax, ecx
    mov dx, ATA_LBA_LOW
    out dx, al
    shr eax, 8
    mov dx, ATA_LBA_MID
    out dx, al
    shr eax, 8
    mov dx, ATA_LBA_HIGH
    out dx, al

    mov al, ATA_CMD_READ
    mov dx, ATA_COMMAND
    out dx, al

    movzx ecx, bl
.sector:
    mov dx, ATA_STATUS
.poll:
    in al, dx
    test al, ATA_SR_BSY
    jnz .poll
    test al, ATA_SR_ERR | ATA_SR_DF
    jnz disk_error
    test al, ATA_SR_DRQ
    jz .poll

    push ecx
    mov ecx, 256                    ; 256 words = 512 bytes
    mov dx, ATA_DATA
    rep insw
    pop ecx
    loop .sector

    pop edx
    pop ecx
    pop ebx
    pop eax
    ret

ata_wait_not_busy:
    push eax
    push edx
    mov dx, ATA_STATUS
.wait:
    in al, dx
    test al, ATA_SR_BSY
    jnz .wait
    pop edx
    pop eax
    ret

; Escreve a mensagem direto na memória de vídeo (texto, 0xB8000) e para.
disk_error:
    mov esi, disk_error_msg
    mov edi, 0xB8000
    mov ah, 0x4F                    ; branco sobre vermelho
.char:
    lodsb
    test al, al
    jz .halt
    stosw
    jmp .char
.halt:
    cli
    hlt
    jmp .halt

disk_error_msg: db 'PeachOS: erro ao ler o kernel do disco', 0

times 510-($ - $$) db 0
dw 0xAA55
