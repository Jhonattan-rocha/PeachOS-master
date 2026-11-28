# Análise do código original

Este documento cataloga os problemas encontrados no PeachOS no commit
**`ae9b0da`**, o último antes da revitalização. Cada item tem um ID estável
para ser citado em commits, testes e comentários de código (ex.: `F01`).

Para abrir o código original citado:

```sh
git show ae9b0da:caminho/do/arquivo.c | less -N
```

## Legenda

| Severidade | Significado |
|---|---|
| 🔴 **crítico** | corrompe memória, perde dados ou trava o sistema |
| 🟠 **alto** | comportamento errado visível ao usar o sistema |
| 🟡 **médio** | defeito latente, de segurança ou de desempenho |
| ⚪ **baixo** | qualidade de código, robustez ou organização |

| Status | Significado |
|---|---|
| ✅ | corrigido na revitalização (commits `fa92a02` e seguintes) |

A coluna **Coberto por** indica o teste que falharia se o bug voltasse
(`unit:` = `tests/unit`, `integração:` = `tests/integration/run.py`). Um `—`
significa que a correção foi por reescrita ou é de infraestrutura e não tem
teste dedicado.

A maior parte dos bugs veio do curso original. Os do `mkdir`, `cat`, `ls_v2`,
`copy_to_task` e da escrita em disco vieram da exploração posterior. Ter
bugs não diminui o trabalho: chegar ao ponto de escrever no disco a partir da
userland, num kernel feito do zero, é bastante coisa.

---

## Boot e build

| ID | Sev. | Onde | Problema | Correção | Status | Coberto por |
|---|---|---|---|---|---|---|
| B01 | 🔴 | `boot.asm:103` | O bootloader carrega **100 setores** fixos (`mov ecx, 100`), mas o `kernel.bin` já tinha **101 setores** (51.574 bytes). Os últimos 374 bytes do kernel **não eram carregados**: dados inicializados viravam zeros sem aviso. Cada função nova aumentava o estrago. | O bootloader lê o número de setores reservados do próprio BPB e carrega a área inteira em blocos; o build falha se o kernel não couber. | ✅ | integração: `boot_e_prompt`; build falha se o kernel não couber |
| B02 | 🔴 | `boot.asm:23` | O BPB declarava `SectorsBig = 0x773594` (≈ 3,7 GiB), mas a imagem tinha ≈ 16 MiB. O FAT16 só "funcionava" porque o Linux confia no BPB; qualquer cluster além de ~250 apontaria para fora do disco. | A imagem é formatada com `mkfs.fat` usando a geometria real, e o código de boot é enxertado preservando o BPB. | ✅ | `fsck.fat` no build e em `poweroff_e_disco_consistente` |
| B03 | 🟡 | `Makefile` | Exigia `sudo mount` (não funciona em container e deixava lixo em `mnt/d`); uma regra por arquivo; sem dependências de headers (alterar um `.h` não recompilava nada); `start.py` com caminho fixo `/usr/local/bin/python3.13`. | Makefile com regras genéricas, `-MMD` e imagem montada com `mtools`, sem root. Tudo roda em Docker via `./peach`. | ✅ | — |
| B04 | 🟡 | `linker.ld` | Só casava `*(.text)` e `*(.rodata)` exatos. Seções como `.rodata.str1.1`, `.text.unlikely` e `.eh_frame` ficavam "órfãs" e o `ld` as posicionava onde quisesse. O `.bss` nunca era zerado. | Script com curingas, `/DISCARD/`, símbolos de início/fim; `kernel.asm` zera o `.bss`. Saída em ELF (com símbolos para o GDB) + `objcopy` para binário. | ✅ | — |
| B05 | 🟠 | `kernel.h:5` | `VGA_HEIGHT` era **20** (a tela tem 25 linhas) e não havia rolagem: depois da linha 20 o texto era escrito fora da área visível e, com o tempo, além da memória de vídeo. | Terminal novo com rolagem, cursor de hardware e espelho na serial. | ✅ | — |
| B06 | 🟠 | `kernel.c:50` | `terminal_backspace` na coluna 0: volta para a linha anterior, escreve, a coluna "dá a volta" e, ao subtrair 1 de uma coluna `uint16_t` igual a 0, vira **65535**. O próximo caractere é escrito ~128 KiB depois da memória de vídeo. | Reescrito no terminal novo. | ✅ | — |

## Interrupções

| ID | Sev. | Onde | Problema | Correção | Status | Coberto por |
|---|---|---|---|---|---|---|
| I01 | 🔴 | `idt.c:81` | `idt_set(0, idt_zero)` aponta a exceção #0 (divisão por zero) **direto para uma função C**, que termina com `ret` e não `iret`. A CPU desempilha o EIP errado e trava ou entra em loop de exceções. | Todas as exceções passam pelos stubs em assembly. | ✅ | integração: `isolamento_de_falhas` (div) |
| I02 | 🟠 | `idt.asm:40` | As exceções 8, 10–14, 17, 21, 29 e 30 empilham um **código de erro** e as outras não. O stub único não compensava isso, e a `struct interrupt_frame` ficava deslocada (o `ip` lia o código de erro). | Stubs separados empilham um código de erro falso quando a CPU não empilha nenhum, e o frame inclui `int_no` e `error_code`. | ✅ | integração: `isolamento_de_falhas` (EIP/CR2 corretos) |
| I03 | 🟡 | `kernel.asm:21` | Só o PIC **mestre** era remapeado. O escravo ficava em 0x70–0x77 (padrão da BIOS) e nunca recebia EOI; a IRQ 14 do disco chegava como interrupção 0x76. | Remapeia os dois PICs (0x20–0x2F), mascara IRQs sem driver e desliga a IRQ do ATA (nIEN). | ✅ | — |
| I04 | 🟡 | `idt.c:38` | `interrupt_handler` mandava EOI ao PIC para **qualquer** vetor, inclusive exceções. | EOI só para IRQs, incluindo o escravo quando necessário. | ✅ | — |
| I05 | 🟠 | `idt.c:56` | Um processo que causava exceção **sumia sem mensagem**. Uma exceção **dentro do kernel** era tratada como culpa do processo atual, o que escondia bugs do kernel. | Mensagem com nome da exceção, EIP e CR2; exceção em ring 0 vira `panic` com o dump dos registradores. | ✅ | integração: `isolamento_de_falhas` |

## Memória

| ID | Sev. | Onde | Problema | Correção | Status | Coberto por |
|---|---|---|---|---|---|---|
| M01 | 🔴 | `heap.c:167,179` | `kfree` aceitava **qualquer ponteiro**. `kfree(NULL)` calcula o bloco `-4096` e escreve em `entries[-4096]` (abaixo da tabela). Um ponteiro do meio de uma alocação libera a alocação inteira (é o [bug do mkdir](saga-do-mkdir.md)). | `kfree(NULL)` não faz nada; ponteiros fora do heap, desalinhados ou que não sejam o início de uma alocação geram `panic`. | ✅ | unit: `heap/free_validates_pointer` |
| M02 | 🟠 | `heap.c:72-104` | `heap_get_start_block` devolvia o início de uma sequência livre **mesmo menor que o pedido**, quando ela chegava ao fim da tabela. A alocação passava do fim do heap. | Só devolve quando encontra a sequência completa. | ✅ | unit: `heap/no_partial_run_at_end` |
| M03 | 🟠 | `heap.c:172` | `heap_malloc(0)` devolvia um endereço **sem marcar nenhum bloco**, e a próxima alocação devolvia o mesmo endereço. | `malloc(0)` devolve `NULL`. | ✅ | unit: `heap/malloc_zero_returns_null` |
| M04 | 🟡 | `task.c:217`, `paging.c:19` | O diretório de páginas de cada processo mapeava os 4 GiB com `PAGING_ACCESS_FROM_ALL`: qualquer programa podia **ler** o kernel e os outros processos. | Memória do kernel fica só para supervisor; só as páginas do programa, da pilha e do `malloc` ficam visíveis ao usuário. | ✅ | integração: `isolamento_de_falhas` (kernel) |
| M05 | ⚪ | `memory.c` | `memcpy`/`memcmp` com assinatura fora do padrão (`int len`), sem `memmove`; o GCC pode gerar chamadas a essas funções por conta própria. | Assinaturas padrão, `memmove` e versões com `rep movsb/stosb`. | ✅ | unit: `string/memory` |

## Processos e tarefas

| ID | Sev. | Onde | Problema | Correção | Status | Coberto por |
|---|---|---|---|---|---|---|
| P01 | 🔴 | `task.c:260` | `copy_to_task` **remapeava a página do usuário** para um buffer temporário do kernel e depois o **liberava**: use-after-free compartilhado entre usuário e kernel ([detalhes](saga-do-mkdir.md#7-bônus-copy_to_task-e-o-ls-intermitente)). | `copy_to_user`/`copy_from_user` traduzem endereço por endereço, validam as permissões e nunca alteram o mapeamento. | ✅ | integração: `arquivos`, `sem_vazamento_de_memoria` |
| P02 | 🔴 | `task.c:74` | `task_list_remove` não atualizava `task->next->prev`, deixando um ponteiro pendurado para a tarefa liberada. | Corrigido, com teste da lista. | ✅ | integração: `multitarefa` (kill) |
| P03 | 🟠 | `process.c:502,536` | `_process` não era inicializado (o caminho de erro podia liberar lixo), e o erro de `task_new` era testado com `ERROR_I(x) == 0` em vez de `ISERR(x)`. | Corrigido. | ✅ | — |
| P04 | 🟠 | `isr80h/process/process.c:32,67` | As syscalls 6 e 7 trocam de tarefa sem definir o retorno. Quando o shell voltava a rodar, `EAX` continha **o número da syscall** (7). O shell também continuava rodando em paralelo, em *busy-wait* no teclado, enquanto o filho executava. | Escalonador com estados: o shell fica **bloqueado** até o filho terminar e recebe o código de saída em `EAX`. | ✅ | integração: `programas_e_argumentos` (código de saída) |
| P05 | 🟠 | `process.c:191` | Quando o último processo terminava (`exit` no shell), o kernel entrava em `panic("No processes to switch too")`. | O kernel reinicia o shell. | ✅ | integração: `exit_recria_o_shell` |
| P06 | 🟠 | `process.c:425` | Segmentos ELF com `p_memsz > p_filesz` (o `.bss`) eram mapeados sobre **o que vinha depois no arquivo** (tabelas de símbolos), não sobre zeros. Globais não inicializadas começavam com lixo. O ELF também não era validado (cabeçalhos fora do arquivo faziam o kernel ler fora do buffer). | Cada segmento ganha memória própria, o `.bss` é zerado e todos os limites são validados. | ✅ | unit: `elf/*`; integração: `boot_e_prompt` |
| P07 | 🟡 | `task.c:238`, `isr80h/process/process.c:40,75` | As syscalls usavam ponteiros do usuário **sem validação** (`task_get_stack_item`, `task_virtual_address_to_physical`, a lista encadeada de argumentos), então um programa conseguia fazer o kernel ler ou escrever onde quisesse. | Todo acesso à memória do usuário passa por `copy_from_user`/`copy_to_user`. | ✅ | — |
| P08 | 🟡 | `inter_commands.c:39` | `ls_v2`: `max_items` vinha do usuário sem limite, e o buffer `temp[64][108]` (6,9 KiB) ficava na **pilha do kernel**. Com `max_items > 64`, a pilha do kernel estourava. | Syscall substituída por `readdir`, que copia uma entrada por vez. | ✅ | — |
| P09 | 🟡 | `isr80h/process/process.c:51` | `strncpy(path+3, nome, sizeof(path))` podia escrever 3 bytes além de `path`. | Substituído por `strlcpy` com o tamanho certo. | ✅ | — |
| P10 | 🟡 | `kernel.c:168` | A pilha de interrupção (`tss.esp0 = 0x600000`) ficava **dentro da faixa virtual dos programas** (a partir de 0x400000). Um programa com mais de 2 MiB sobrescreveria a própria pilha de interrupção. | Pilha do kernel dentro do `.bss` do kernel, abaixo de 0x400000. | ✅ | — |
| P11 | ⚪ | `task.c:141` | O retorno de `copy_string_from_task` era ignorado em todas as syscalls; o remapeamento temporário era desnecessário. | Ver P01. | ✅ | — |

## Sistema de arquivos e disco

| ID | Sev. | Onde | Problema | Correção | Status | Coberto por |
|---|---|---|---|---|---|---|
| F01 | 🔴 | `fat16.c:761,1132` | **O bug do `mkdir`**: a raiz era devolvida "emprestada" e liberada em seguida, o que liberava o `fat_private` inteiro ([saga completa](saga-do-mkdir.md)). | Driver FAT16 reescrito com dono explícito de cada estrutura. | ✅ | unit: `fat16/mkdir_everywhere`; integração: `mkdir_nao_quebra_o_sistema` |
| F02 | 🔴 | `pparser.c:37,148` | O path parser **escrevia no endereço 0** (`root->part = "/"` com `root = NULL`). Todos os caminhos compartilhavam esse nó, e com `-O2` o GCC pode transformar isso em `ud2`. | Parser reescrito, com suporte a caminhos relativos, `.` e `..`. | ✅ | unit: `pparser/parse_parts` |
| F03 | 🟠 | `pparser.c:101`, `file.c:180` | `pathparser_free` começava em `first == NULL` e nunca liberava as partes; `fopen` nunca liberava o caminho quando dava certo. Vazavam 8 a 12 KiB por operação. | Corrigido; testes com AddressSanitizer detectam vazamentos. | ✅ | unit: `pparser/parse_uses_one_allocation`, `fat16/no_leaks` |
| F04 | 🟠 | `fat16.c:753` | `path->part` era usado **antes** do teste `path == NULL` (linha 756). | Reescrito. | ✅ | unit: `fat16/errors` |
| F05 | 🟠 | `fat16.c:669-710` | `fat16_load_fat_directory` devolvia ponteiro **já liberado** em caso de erro. Lia `total × 32` bytes contando só as entradas ativas, mas entradas apagadas no meio deslocavam a leitura e as últimas sumiam. | Diretórios são lidos seguindo a cadeia de clusters, e o iterador pula entradas apagadas. | ✅ | unit: `fat16/directory_grows` |
| F06 | 🟠 | `fat16.c:609` | A leitura pedia até `tamanho_do_cluster` bytes a partir de um offset **no meio** do cluster e invadia o cluster **fisicamente** seguinte, em vez de seguir a cadeia da FAT. | Limite de `cluster − offset`. | ✅ | unit: `fat16/reads_across_clusters` |
| F07 | 🟠 | `fat16.c:1038` | `fat16_read` ignorava o tamanho do arquivo. `fat16_cat` lia 512 itens de **1 byte** (512 leituras de setor) e fazia `buf[512] = 0`, estourando 1 byte da pilha. | `read` limitado ao tamanho do arquivo; `cat` passou para a userland. | ✅ | unit: `fat16/reads_across_clusters` |
| F08 | 🟠 | `fat16.c:1048,1126,458,1128,505` | `mkdir`: extensão com `NUL` em vez de espaços; `..` apontando para o cluster errado; só a FAT #1 atualizada; resto do cluster não zerado; subdiretórios sem suporte; nome duplicado aceito. | Reescrito; validado com `fsck.fat` nos testes. | ✅ | unit: `fat16/mkdir_everywhere` + `fsck.fat` |
| F09 | 🟠 | `fat16.c:732` | Entradas de nome longo (LFN, atributo `0x0F`), rótulo de volume e entradas apagadas apareciam no `ls` e entravam na busca. | O iterador ignora essas entradas e respeita as flags de minúsculas do Windows NT. | ✅ | unit: `fat16/readdir_skips_lfn_and_label` |
| F10 | 🟡 | `fat16.c:427` | A busca por cluster livre lia **um setor inteiro para cada entrada de 2 bytes**, com 3 `print` por iteração, e não respeitava o número real de clusters do disco. | Cache de setores e limite pelo número real de clusters. | ✅ | unit: `fat16/*` + `fsck.fat` |
| F11 | 🟡 | `streamer.c:31,67` | `>=` no lugar de `>`: toda leitura que terminava exatamente no fim de um setor lia um setor a mais. Era recursivo (uma chamada por setor). | Iterativo, com o limite certo. | ✅ | integração: `boot_e_prompt` (raiz de 16 KiB) |
| F12 | 🟡 | `disk.c:9,98,102` | A escrita esperava DRQ depois do último setor, o que esgotava 100.000 leituras de porta por setor ([detalhes](saga-do-mkdir.md#5-bug-3-disk_write_sector-e-o-drq-que-nunca-vem)). A leitura não checava BSY/ERR. `total > 255` era truncado. Copiava uma *word* por chamada de função. | Driver ATA PIO com as esperas certas, verificação de erro, `rep insw/outsw`, comandos em blocos e cache de setores. | ✅ | unit + integração: escrita verificada por `fsck.fat`/`mtype` |
| F13 | ⚪ | `file.c:207` | `fopen` devolvia 0 para **qualquer** erro, e o motivo se perdia. `file_new_descriptor` não verificava o `kzalloc`. | A VFS devolve códigos de erro negativos. | ✅ | unit: `fat16/errors` |

## Teclado

| ID | Sev. | Onde | Problema | Correção | Status | Coberto por |
|---|---|---|---|---|---|---|
| K01 | 🟠 | `classic.c:115` | A porta 0x60 era lida **duas vezes** por interrupção. Com dois scancodes na fila (digitação rápida, teclas estendidas `0xE0`), o segundo era descartado. | Uma leitura por IRQ. | ✅ | — |
| K02 | ⚪ | `keyboard.c:70` | Buffer circular sem verificação de cheio: depois de 1024 teclas não lidas, sobrescrevia as não lidas. | Descarta quando o buffer está cheio. | ✅ | — |

## Userland

| ID | Sev. | Onde | Problema | Correção | Status | Coberto por |
|---|---|---|---|---|---|---|
| U01 | 🔴 | `peachos.c:22` | O shell **vazava memória a cada comando**: cada palavra virava uma página (4 KiB) alocada por syscall e nunca liberada, e a linha era analisada **duas vezes**. Depois de ~500 comandos o limite de 1024 alocações do processo acabava. | Argumentos analisados na pilha, sem `malloc`. | ✅ | integração: `sem_vazamento_de_memoria` |
| U02 | 🟠 | `peachos.c:126` | Comandos reconhecidos por **prefixo**: `lsx` executava `ls`, `catalogo` executava `cat`. | Comparação exata da primeira palavra. | ✅ | integração: `comandos_internos` (`lsx`) |
| U03 | 🟡 | `string.c:160` | `strtok` ignorava a string nova se a análise anterior não tinha ido até o fim. | Padrão C: `str != NULL` sempre reinicia. | ✅ | integração: `boot_e_prompt` |
| U04 | 🟡 | `stdio.c` | `printf` só entendia `%i` e `%s`. | `%d %i %u %x %X %p %c %s %%` com largura e preenchimento. | ✅ | unit: `printf/*` |
| U05 | ⚪ | `inter_commands.c` | Lógica de usuário dentro do kernel (o kernel imprimia a saída de `ls`/`cat`/`echo`); syscalls 1 e 10 idênticas, 11 e 15 duplicadas. | Kernel com syscalls genéricas (`open`/`read`/`write`/`readdir`/`mkdir`…); `ls`, `cat` e companhia moram na userland. | ✅ | integração: `ls_e_cat`, `arquivos` |

---

## Números

| | Quantidade |
|---|---|
| Bugs catalogados | 47 (todos corrigidos) |
| 🔴 críticos | 9 |
| 🟠 altos | 19 |
| 🟡 médios | 14 |
| ⚪ baixos | 5 |

> Para entender **por que** cada coisa é como é, leia os documentos de
> conceitos em [`docs/conceitos/`](../conceitos/).
