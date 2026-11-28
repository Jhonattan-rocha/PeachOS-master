# 1. Do botão de ligar até o `kernel_main`

## Visão geral

```mermaid
flowchart LR
    A[BIOS] -->|copia o setor 0<br/>para 0x7C00| B[bootloader<br/>modo real, 16 bits]
    B -->|GDT + CR0.PE| C[modo protegido<br/>32 bits]
    C -->|ATA PIO: setores<br/>1..R-1 → 1 MiB| D[_start<br/>kernel.asm]
    D -->|zera .bss,<br/>cria pilha| E[kernel_main<br/>kernel.c]
    E --> F[escalonador:<br/>carrega o shell]
```

## 1.1 O disco

O PeachOS ocupa **um único volume FAT16**, sem tabela de partições
(`tools/mkimage.py` monta a imagem):

```
setor:   0          1 ............ 1023   1024 ... 1149   1150 .. 1181   1182 ...
        ┌──────────┬──────────────────┬───────────────┬──────────────┬──────────┐
        │bootloader│ kernel.bin       │ FAT #1 + #2   │ diretório    │ arquivos │
        │ + BPB    │ (área reservada) │ (63 setores   │ raiz         │ (clusters│
        │          │                  │  cada)        │ (512 entr.)  │  de 2KiB)│
        └──────────┴──────────────────┴───────────────┴──────────────┴──────────┘
```

O FAT16 permite reservar setores no início do volume, e nenhum arquivo usa
essa área. Ela guarda o kernel: 1023 setores, até 511,5 KiB. O kernel atual
tem ~49 KiB (9% do espaço), e o build **falha** se ele não couber.

O setor 0 tem dois donos:

| Bytes | Conteúdo | Quem escreve |
|---|---|---|
| 0–2 | `jmp short start` + `nop` | nosso `boot.asm` |
| 3–61 | **BPB**: geometria do FAT16 | `mkfs.fat` (geometria real) |
| 62–509 | código do bootloader | nosso `boot.asm` |
| 510–511 | assinatura `0x55 0xAA` | nosso `boot.asm` |

> **Bug B02 (original):** o BPB era escrito à mão em `boot.asm` e dizia que o
> disco tinha ~3,7 GiB, numa imagem de 16 MiB. Agora o `mkfs.fat` grava a
> geometria verdadeira e o `mkimage.py` só enxerta o nosso código em volta.

## 1.2 Modo real → modo protegido (`src/boot/boot.asm`)

A BIOS entrega a CPU no **modo real**, compatível com o 8086 de 1978:
registradores de 16 bits, endereços `segmento*16 + deslocamento` (até ~1 MiB)
e nenhuma proteção. O bootloader:

1. **`jmp 0:step2`** — algumas BIOS saltam para `07C0:0000` em vez de
   `0000:7C00` (o mesmo endereço físico). O far jump fixa `CS = 0`.
2. **Segmentos e pilha** — `DS = ES = SS = 0`, `SP = 0x7C00` (a pilha cresce
   para baixo, para longe do código).
3. **`lgdt`** — carrega uma GDT mínima: dois segmentos planos (base 0,
   limite 4 GiB), código `0x08` e dados `0x10`.
4. **`CR0.PE = 1`** e **`jmp 0x08:load32`** — o far jump recarrega `CS` com um
   seletor da GDT e esvazia a fila de instruções já decodificadas como 16 bits.
5. **A20** — por compatibilidade com o 8086, o bit 20 dos endereços vem
   desligado (o endereço 1 MiB "dá a volta" para 0). A porta `0x92` o liga.

## 1.3 Lendo o kernel do disco: ATA PIO

Ainda sem drivers nem BIOS (que não funciona em modo protegido), o bootloader
fala direto com o controlador de disco IDE pelas portas `0x1F0–0x1F7`:

| Porta | Escrita | Leitura |
|---|---|---|
| `0x1F2` | quantos setores | — |
| `0x1F3–0x1F5` | bits 0–23 do LBA | — |
| `0x1F6` | `0xE0` \| bits 24–27 do LBA (modo LBA, disco mestre) | — |
| `0x1F7` | comando (`0x20` = READ SECTORS) | **status** |
| `0x1F0` | — | dados, 16 bits por vez |

Bits do status: **BSY** (0x80, ocupado), **DRQ** (0x08, há dados prontos),
**ERR** (0x01) e **DF** (0x20). Para cada setor: espere BSY=0 e DRQ=1, então
`rep insw` lê 256 words (512 bytes).

O registrador de contagem tem 8 bits, então o bootloader lê em blocos de
128 setores. O total vem do campo `ReservedSectors` **do próprio BPB**, lido
em tempo de execução.

> **Bug B01 (original):** `mov ecx, 100`, ou seja, 100 setores fixos. O
> `kernel.bin` já tinha 101, e os últimos 374 bytes (fim do `.data`) nunca
> eram carregados. Variáveis inicializadas viravam zero sem aviso, e cada
> função nova aumentava o estrago.

## 1.4 `_start` (`src/kernel.asm`)

O linker script (`src/linker.ld`) coloca a seção `.text.entry` em primeiro
lugar, então `_start` fica exatamente em `0x00100000`, para onde o bootloader
salta. Ele:

1. recarrega os seletores de dados (`0x10`);
2. **zera o `.bss`** entre os símbolos `__bss_start` e `__bss_end`, criados
   pelo linker. O C promete que globais sem inicializador começam em zero,
   e nada garante isso na RAM;
3. aponta `ESP` para uma pilha de 16 KiB reservada no próprio `.bss`;
4. chama `kernel_main`.

## 1.5 `kernel_main` (`src/kernel.c`)

A ordem importa: cada passo depende dos anteriores.

| # | Passo | Por que nesta ordem |
|---|---|---|
| 1 | `gdt_init` | GDT definitiva (com segmentos de usuário) e TSS |
| 2 | `console_init` | tela limpa para as mensagens |
| 3 | `kheap_init` | quase tudo depois aloca memória |
| 4 | `pic_init`, `idt_init` | tratadores prontos **antes** de liberar qualquer IRQ |
| 5 | `serial_init` | registra a IRQ 4; a partir daqui a saída vai também para a COM1 |
| 6 | `pit_init` | timer a 100 Hz (IRQ 0) |
| 7 | `fs_init`, `disk_search_and_init` | registra o FAT16 e monta o disco 0 |
| 8 | paginação | 4 GiB em identidade, só supervisor; `enable_paging` |
| 9 | syscalls e teclado | registra os tratadores e libera a IRQ 1 |
| 10 | `task_run_next()` | não existe processo ainda, então `process_ensure_init` carrega `0:/BIN/shell.elf` e salta para ele |

As interrupções só são ligadas de verdade quando o primeiro programa começa
a rodar (o `iretd` restaura um `EFLAGS` com `IF = 1`) ou quando o kernel fica
ocioso (`sti; hlt`).

## Para explorar

- `./peach debug` abre o GDB parado em `kernel_main`. Experimente
  `x/16xb 0x7c00` (o bootloader na memória) e `info registers cr0`.
- `xxd -l 64 build/os.img` (dentro de `./peach shell`): o `jmp`, o OEM
  `mkfs.fat` e o BPB.
