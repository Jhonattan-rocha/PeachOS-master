# Histórico do PeachOS

O que foi feito, quando e por quê, em ordem. Os detalhes de cada decisão
estão nos documentos de [desenho](README.md#desenhos-decisões-de-longo-prazo);
os de cada conceito, em [conceitos](README.md#conceitos--como-o-sistema-funciona).
Cada etapa nova ganha uma entrada aqui.

## 2024-12 a 2025-04 — O curso

O PeachOS começou acompanhando o curso *Developing a Multithreaded Kernel
From Scratch*: bootloader, modo protegido, paginação, FAT16 só de leitura,
processos e um shell mínimo. Por conta própria vieram os comandos `echo`,
`cat` e `mkdir`, e com o `mkdir` uma longa caçada a um bug que corrompia o
disco (os commits "Ainda tentando arrumar o problema do disk_write_sector" e
"será uma luz no fim do túnel?"). Ela está reconstruída em
[a saga do `mkdir`](bugs/saga-do-mkdir.md).

## 2026-11-27 — A revitalização

- **Ambiente reprodutível**: toda a toolchain (cross-compiler, QEMU,
  mtools) numa imagem Docker; o comando `./peach`. Nada instalado no host.
- **Análise do código original**: [47 problemas](bugs/ANALISE.md) com
  arquivo e linha, todos corrigidos. O do `mkdir` era a soma de três bugs.
- **Testes**: unitários no Linux sob ASan/UBSan (o código do kernel roda
  fora dele) e de integração no QEMU, operado pela serial.

## 2026-11-28 — Etapa 1 e o desenho do gerenciador de pacotes

- **Etapa 1, fundamentos da userland**: `sbrk` e um `malloc` de verdade;
  `FILE*` com buffer; `rename` no FAT16 (com `mv` e `cp`); edição de linha,
  histórico e terminal ANSI.
- **[Desenho do gerenciador de pacotes](design/gerenciador-de-pacotes.md)**:
  a pergunta foi como evoluir a longo prazo dando passos pequenos. A
  resposta foi separar portas de **mão única** (o que fica gravado: formato
  do pacote, versões, banco, ABI) das de **mão dupla**, e decidir as
  primeiras antes de escrever código (D1–D10).
- **2a, ABI v1 congelada** e **2b, nomes longos (VFAT)**, pré-requisitos do
  desenho.

## 2026-11-29 — 2c, a `libpkg`

Manifesto, versões (`vercmp` do pacman, com a tabela de testes escrita
antes), tar, SHA-256 e o banco de instalados. O mesmo código C compila para
o PeachOS e para o Linux.

## 2026-12-27 — Etapas 2d, 2e e 3; FPU; discos

- **2e, instalar e remover** com um **diário de transações**: uma queda de
  energia em qualquer ponto deixa o pacote inteiro ou ausente. O desenho
  previa o diário só na etapa 3, mas a própria área de preparação já era um
  diário ("Mudou na implementação", D8).
- **2d, a imagem montada pelo próprio `pkg`** (`--root`), com o sistema
  base também como pacotes.
- **FPU/SSE por processo** (`fxsave`/`fxrstor`), pedida porque o Rust usa
  SSE (veja a etapa 6 do [roadmap](ROADMAP.md)).
- **Discos ATA nas quatro posições IDE**. O cache de setores precisou
  passar a usar (disco, setor) como chave.
- **Etapa 3, repositório**: `INDEX` em texto (D11), `pkg update`,
  `pkg install NOME` com dependências.

## 2026-12-29 — Etapa 3 concluída; começa a rede

- **`pkg upgrade`**: atualização numa transação só, com a regra de
  configuração do pacman (`.pkgnew`) e a conferência do estado final do
  plano. O `pkg` se atualiza enquanto roda.
- **[Desenho da rede](design/rede.md)**: sockets estilo BSD (R1), origens
  remotas como URL (R2), **índice assinado obrigatório** para repositório
  remoto (R3), repositório na nuvem como arquivos estáticos (R4).
- **[Análise de outros formatos](design/compatibilidade.md)**: aceitar
  `.deb`/`.apk` é fácil; rodar o que vem dentro exige o Linux. Os caminhos
  são portar (Etapa 5), converter, ou uma camada de compatibilidade com o
  Linux (Etapa 7).
- **Etapa 4a**: PCI, driver e1000, Ethernet, ARP, IPv4, ICMP, UDP e DHCP.
  O PeachOS pega `10.0.2.15` no boot. Olhando o tráfego gravado, o primeiro
  `OFFER` só era atendido 1 s depois. A primeira hipótese (o link ainda
  subindo) estava errada. Prints de depuração mostraram que o e1000
  **emulado pelo QEMU** segura a recepção por ~1 s depois que o driver a
  liga. A espera pelo link ficou mesmo assim: é o certo numa placa de
  verdade. Veja [rede](conceitos/09-rede.md#97-vendo-os-pacotes).
- **Etapa 4b, sockets UDP**: as syscalls 35–42 com a interface do Unix. Os
  valores das constantes e o layout das structs são os do Linux, para a
  futura camada de compatibilidade não ter o que traduzir (R1). Entrou
  também o loopback (`127.0.0.1` e o próprio IP), que virou a decisão R6
  porque programas passam a contar com ele, e foi o que permitiu testar os
  sockets por dentro do sistema. Para o prazo do `recvfrom`, o escalonador
  ganhou esperas com prazo genéricas (o `sleep` virou um caso delas). Nos
  testes de mutação, um mutante que parecia inofensivo mostrou que um envio
  recusado prendia uma porta antes de falhar; o código já estava certo, e o
  teste passou a cobrar isso. Veja [sockets](conceitos/10-sockets.md).
