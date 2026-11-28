# Próximos passos

Ideias organizadas por tamanho, com os arquivos onde cada uma mexeria. Todas
devem vir com testes (veja [DESENVOLVIMENTO.md](DESENVOLVIMENTO.md)).

## Pequenas (uma tarde)

- **Histórico no shell** com as setas ↑/↓. O teclado já recebe o prefixo
  `0xE0` das setas (`src/keyboard/classic.c`); falta traduzir para códigos e
  tratar em `peachos_terminal_readline`.
- **`cp` e `mv`** como comandos do shell, usando `open`/`read`/`write`/`unlink`.
- **`more`**: paginar a saída de `cat` em telas de 25 linhas.
- **Cores no shell**: diretórios em azul no `ls` (sequências ANSI na serial,
  atributo de cor na VGA).
- **`uname`/`sysinfo`**: o exemplo da receita em
  [syscalls](conceitos/05-syscalls.md#11-receita-criando-uma-syscall-nova).

## Médias (alguns dias)

- **Rolagem para trás** (Shift+PgUp) no terminal VGA, guardando as linhas que
  saem do topo. Havia um esboço disso no `vga_virtual.c` original.
- **Redirecionamento para programas externos** (`hello > saida.txt`): herdar
  descritores do pai em `SYS_SYSTEM` (`src/isr80h/process.c`).
- **`waitpid`** para o shell recolher o código de saída de processos em
  segundo plano.
- **Nomes longos (VFAT/LFN)** na escrita, além da leitura
  (`src/fs/fat/fat16.c`).
- **Alocador de tamanhos variáveis** para `kmalloc` pequenos (hoje cada
  alocação gasta pelo menos 4 KiB).
- **Editor de texto** simples em modo linha, como programa de usuário.

## Grandes (projetos)

- **Threads** (várias tarefas por processo) e primitivas de sincronização.
- **`fork`/`exec`** no estilo Unix, com *copy-on-write* de páginas.
- **Drivers**: ATA com DMA e IRQ, mouse PS/2, modo gráfico VESA.
- **Mais sistemas de arquivos** pela VFS (um ramdisk/tmpfs é o mais simples).
- **Rede**: driver da placa e1000 do QEMU e uma pilha UDP mínima.
