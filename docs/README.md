# Documentação do PeachOS

## Conceitos — como o sistema funciona

Leia na ordem; cada um assume os anteriores.

| # | Documento | Assunto |
|---|---|---|
| 1 | [Boot](conceitos/01-boot.md) | BIOS, bootloader, modo protegido, ATA PIO, `kernel_main` |
| 2 | [Memória](conceitos/02-memoria.md) | GDT e privilégios, paginação, tabelas compartilhadas, heap |
| 3 | [Interrupções](conceitos/03-interrupcoes.md) | IDT, stubs, exceções, PIC, timer, teclado, serial |
| 4 | [Processos](conceitos/04-processos.md) | carga, ida ao ring 3, escalonador, bloqueio, primeiro plano |
| 5 | [**Syscalls**](conceitos/05-syscalls.md) | uma chamada `open` seguida byte a byte, `copy_to_user`, como criar uma syscall |
| 6 | [Sistema de arquivos](conceitos/06-sistema-de-arquivos.md) | VFS, caminhos, FAT16 por dentro, cache de disco |
| 7 | [Programas](conceitos/07-programas.md) | ELF, `crt0`, libpeach, como escrever um programa novo |
| 8 | [Pacotes](conceitos/08-pacotes.md) | formato `.pkg`, versões, banco de instalados, instalar/atualizar/remover, o diário contra queda de energia, repositórios, como o disco é montado |
| 9 | [Rede](conceitos/09-rede.md) | PCI, o driver do e1000 (anéis, DMA), Ethernet, ARP, IPv4, UDP, DHCP, loopback, como ver os pacotes |
| 10 | [Sockets](conceitos/10-sockets.md) | a rede para os programas: um `sendto` do programa ao cabo, o socket como fd, a semântica do UDP, esperar com prazo, loopback, conversar com o computador no QEMU |

## Bugs

- [**A saga do `mkdir`**](bugs/saga-do-mkdir.md) — por que criar uma pasta
  quebrava o sistema de arquivos, reconstruído passo a passo e reproduzido no
  binário original.
- [Análise do código original](bugs/ANALISE.md) — os 47 problemas
  encontrados, com arquivo:linha, correção e o teste que cobre cada um.

## Desenhos (decisões de longo prazo)

- [Gerenciador de pacotes](design/gerenciador-de-pacotes.md) — o que precisa
  ser decidido agora para não travar a evolução: formato do pacote, versões,
  banco de instalados, hierarquia de diretórios, ABI, repositórios (D1–D11).
- [Rede e repositórios remotos](design/rede.md) — sockets (números e
  structs fixados), origens remotas, índice assinado, repositório na nuvem,
  loopback (R1–R6).
- [Outras fontes e formatos](design/compatibilidade.md) — dá para usar
  pacotes do Debian ou do Alpine? Portar, converter ou compatibilidade com o
  Linux.

## História

- [Histórico](HISTORICO.md) — o que foi feito, quando e por quê, etapa por
  etapa.

## Desenvolvimento

- [Guia de desenvolvimento](DESENVOLVIMENTO.md) — ambiente Docker, testes,
  depuração com GDB, padrões de código, commits.
- [Próximos passos](ROADMAP.md) — ideias organizadas por tamanho.
