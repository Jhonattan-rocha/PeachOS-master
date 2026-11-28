# 2. Memória: segmentação, paginação e heap

## 2.1 Mapa da memória física

```
0x00000000 ┌───────────────────────────┐
           │ IVT/BDA da BIOS (sem uso) │
0x00007C00 │ bootloader                │
0x00007E00 │ tabela do heap (25 KiB)   │ 1 byte por bloco de 4 KiB do heap
0x0000E200 │                           │
0x000B8000 │ memória de vídeo (texto)  │
0x00100000 │ kernel: .text .rodata     │ ← carregado pelo bootloader
           │         .data .bss        │   (.bss inclui pilhas e cache de disco)
~0x0012x000│ __kernel_end              │
           │                           │
0x01000000 │ HEAP DO KERNEL (100 MiB)  │ kmalloc/kzalloc/kfree
0x07400000 │                           │
           │ (resto da RAM sem uso)    │ o QEMU roda com 128 MiB
0x08000000 └───────────────────────────┘
```

As constantes estão em `src/config.h`.

## 2.2 Segmentação: só para os níveis de privilégio

Em modo protegido, todo acesso passa por um **segmento** descrito na **GDT**
(`src/gdt/gdt.c`). O PeachOS usa o **modelo plano**: todos os segmentos têm
base 0 e limite 4 GiB, então endereço lógico = endereço linear. Mesmo assim os
segmentos existem, porque carregam o **nível de privilégio (DPL)**:

| Seletor | Descritor | Tipo (byte de acesso) | Uso |
|---|---|---|---|
| `0x00` | nulo | — | obrigatório |
| `0x08` | código, ring 0 | `0x9A` | kernel |
| `0x10` | dados, ring 0 | `0x92` | kernel |
| `0x1B` | código, ring 3 | `0xFA` | programas (índice 3, RPL 3) |
| `0x23` | dados, ring 3 | `0xF2` | programas (índice 4, RPL 3) |
| `0x28` | TSS | `0x89` | pilha do kernel para interrupções |

Decifrando `0xFA` = `1111 1010`: presente (1), DPL 3 (11), descritor de
código/dados (1), código executável e legível (1010).

O **CPL** (nível atual) é o RPL do `CS` em uso. Código em ring 3 não pode
executar instruções privilegiadas (`cli`, `hlt`, `out`, `mov cr3`...) e não
pode acessar páginas marcadas como de supervisor.

## 2.3 Paginação

A paginação traduz endereços **virtuais** em **físicos** por uma tabela em
dois níveis (`src/memory/paging/paging.c`):

```
endereço virtual 0x00403A10
  = 0000000001 0000000011 101000010000
    └ diretório ┘└ tabela ┘└ deslocamento ┘
        (1)          (3)        (0xA10)

CR3 ──► diretório[1] ──► tabela ──► entrada[3] ──► página física 0x01234000
                                                   + 0xA10 = 0x01234A10
```

Cada entrada (de diretório ou de tabela) tem o endereço físico de 4 KiB mais
**flags**:

| Flag | Bit | Significado |
|---|---|---|
| `PAGING_IS_PRESENT` | 0 | a tradução existe; senão, *page fault* |
| `PAGING_IS_WRITEABLE` | 1 | escrita permitida |
| `PAGING_ACCESS_FROM_ALL` | 2 | ring 3 pode acessar (U/S) |

Para o ring 3 acessar uma página, **as duas** entradas (diretório e tabela)
precisam permitir.

### O diretório do kernel

Mapeia os 4 GiB em **identidade** (virtual = físico) com
`PRESENTE | ESCRITA`, sem a flag de usuário. Por isso o kernel enxerga toda a
RAM pelo próprio endereço físico, e é isso que `copy_to_user` usa
([syscalls](05-syscalls.md#8-copiando-dados-com-segurança)).

### O diretório de cada processo

```
virtual                      → físico                 flags
0x003F0000 – 0x003FFFFF      → process->stack         P W U   pilha (64 KiB)
0x00400000 – ...             → segmentos do ELF       P U [W] código/dados
0x40000000 – fim do heap     → páginas do kernel      P W U   heap do usuário (sbrk)
SYS_MALLOC (API do curso)    → (identidade)           P W U   página do heap do kernel
todo o resto                 → identidade             P W     só o kernel
```

> **Bug M04 (original):** os processos recebiam os 4 GiB com a flag de
> usuário. Qualquer programa podia **ler** o kernel e a memória dos outros
> processos. O programa `crash kernel` agora leva *page fault* ao tentar.

### Tabelas compartilhadas (otimização)

Montar 1024 tabelas de páginas para cada processo custa **4 MiB** de RAM (era
o que o código original fazia). Mas quase tudo é igual ao kernel. Então:

- `paging_new_shared()` copia só o **diretório** do kernel (4 KiB). As
  entradas apontam para as **mesmas tabelas** do kernel;
- quando o processo mapeia algo (`paging_set`), a tabela daquela faixa de
  4 MiB é **copiada antes** de ser alterada, e o bit dela em
  `private_tables` passa a dizer "esta é minha";
- ao destruir o processo, só as tabelas privadas são liberadas.

Um processo típico usa 3 ou 4 tabelas próprias: ~16 KiB em vez de 4 MiB.

### TLB

A CPU guarda traduções recentes na TLB. Trocar o `CR3` a esvazia. Alterar
uma entrada do diretório **ativo** exige `invlpg` para aquela página, e
`paging_set` faz isso.

## 2.4 O heap do kernel

`src/memory/heap/heap.c` é um alocador de **blocos de 4 KiB**: simples de
entender e de verificar. A tabela tem 1 byte por bloco:

```
bit 7  HAS_NEXT   a alocação continua no próximo bloco
bit 6  IS_FIRST   primeiro bloco de uma alocação
bit 0  TAKEN      em uso

kzalloc(10000) → 3 blocos:   [C1][81][01]
                               │   │   └ TAKEN (último)
                               │   └ TAKEN | HAS_NEXT
                               └ TAKEN | IS_FIRST | HAS_NEXT
```

- **`kmalloc`** procura a primeira sequência livre com o tamanho pedido
  (*first fit*).
- **`kfree`** valida o ponteiro antes de liberar:

  | Ponteiro | Resultado |
  |---|---|
  | `NULL` | ignorado (como `free(NULL)`) |
  | fora do heap | `panic` |
  | não alinhado em 4 KiB | `panic` |
  | bloco livre | `panic` (double free) |
  | bloco sem `IS_FIRST` (meio de alocação) | `panic` |

> **Bug M01 (original):** `kfree` só dividia o endereço por 4096. O
> `kfree(&fat_private->root_directory)` do `mkdir` liberava silenciosamente o
> `fat_private` inteiro ([a saga](../bugs/saga-do-mkdir.md)). Hoje isso é um
> `panic` com a mensagem `aponta para o meio de uma alocacao`: falha alto e
> cedo, no lugar exato.

**Custo do modelo:** `kmalloc(1)` gasta 4 KiB. Para um kernel didático, a
clareza compensa. Um alocador de tamanhos variáveis (*slab*, *free list*) é
um bom próximo passo ([ROADMAP](../ROADMAP.md)).

## 2.5 Memória de um processo

`src/task/process.c`:

| Recurso | Origem | Liberado em |
|---|---|---|
| segmentos do ELF | `kzalloc` por segmento, `.bss` zerado | `elf_close` |
| pilha (64 KiB) | `kzalloc` | `process_free_resources` |
| heap do usuário (`sbrk`) | uma página zerada do heap do kernel por página da região `0x40000000+` (até 32 MiB) | `sbrk` negativo ou fim do processo |
| `peachos_malloc` (API do curso) | `kzalloc` + mapeamento em identidade com flag de usuário | `peachos_free` ou fim do processo |
| diretório de páginas | `paging_new_shared` | `task_free` |

### O `malloc` dos programas

O `malloc` da libpeach (`programs/stdlib/src/stdlib/malloc.c`) **não** faz
uma syscall por chamada. Ele pede pedaços grandes ao kernel com `sbrk` (pelo
menos 64 KiB por vez) e os reparte em blocos com um cabeçalho de 16 bytes:

```
heap do processo (0x40000000 → fim)
┌────────┬─────────┬────────┬───────────────┬────────┬────────────┐
│cab|dado│cab|dado │cab|    │ cab|  livre   │cab|dado│ cab| livre │
└────────┴─────────┴────────┴───────────────┴────────┴────────────┘
```

Os blocos livres formam uma lista **ordenada por endereço**. `malloc`
procura o primeiro que caiba e divide se sobrar; `free` devolve o bloco à
lista e o **junta com os vizinhos** livres, para o heap não virar pó. Cada
cabeçalho tem um número mágico (`USED`/`FREE`): `free` duplo ou de ponteiro
estranho encerra o programa com código 134 e uma mensagem, em vez de
corromper o heap em silêncio. `malloc_check()` percorre o heap inteiro e
confere essa estrutura, e os testes a usam o tempo todo.

Quando o processo termina, tudo é devolvido. O teste de integração
`sem_vazamento_de_memoria` executa dezenas de comandos e confere que o heap
do kernel volta ao mesmo tamanho.
