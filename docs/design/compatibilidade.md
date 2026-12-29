# Análise: outras fontes e outros formatos de pacote

> Pergunta (2026-12-29): *"Quão difícil seria o sistema aceitar mais de uma
> fonte (oficial) e formato? Ou teríamos que criar o nosso próprio formato?
> O objetivo é fazer algum pacote complexo funcionar e depois dobrar a
> meta."*
>
> Status: **análise registrada**. Nada muda no formato agora. A decisão está
> na seção 5.

## 1. Mais de uma fonte: já existe

O `0:/ETC/PKG/REPOS` aceita vários repositórios, em ordem de prioridade
(decisão D11), como o `main`/`universe` do Ubuntu ou o `core`/`extra` do
Arch:

```
[base]
origin = http://repo.exemplo.org/peachos/base
key = peachos

[extra]
origin = http://repo.exemplo.org/peachos/extra
key = peachos
```

O que faz uma fonte ser **oficial** é a assinatura do índice
([rede, R3](rede.md#r3--repositório-remoto-só-com-índice-assinado)): cada
repositório diz qual chave o assina, e o `pkg` recusa um índice que não
confere. Mirrors (a mesma fonte em vários servidores) entram depois como
`mirror = ...`.

## 2. Formato × conteúdo

Ler outro formato é a parte fácil. Todos são variações de "um arquivo com
metadados + um arquivo com o conteúdo":

| Formato | Contêiner | Metadados | O que faltaria para ler |
|---|---|---|---|
| **PeachOS** `.pkg` | tar (ustar) | `.PKGINFO` (`chave = valor`), `.FILES` | — |
| **Arch** `.pkg.tar.zst` | tar + zstd | `.PKGINFO` (`chave = valor`!), `.MTREE` | descompressor zstd; os nomes das chaves (`pkgname` × `name`) |
| **Alpine** `.apk` | 3 tar.gz concatenados (assinatura, controle, dados) | `.PKGINFO` (`chave = valor`) | descompressor gzip (deflate) |
| **Debian** `.deb` | `ar` com `debian-binary`, `control.tar.*`, `data.tar.*` | `control` (formato RFC 822) | leitor de `ar`, gzip/xz/zstd, o formato `control` |
| **RPM** | cabeçalho binário + cpio comprimido | o próprio cabeçalho | o formato de cabeçalho do RPM, cpio |

O formato do PeachOS é parecido com o do Arch **de propósito** (decisões D1
e D2): tar com um `.PKGINFO` em texto primeiro. Converter um pacote do Arch
ou do Alpine é quase traduzir nomes de chaves.

## 3. O problema de verdade: os binários

Um `.deb` do Debian i386 desempacota sem problema. O que não funciona é
rodar o que vem dentro, porque cada programa espera **o Linux**:

| O programa do Linux espera | O PeachOS tem hoje |
|---|---|
| as syscalls do Linux (`int 0x80` com os números do Linux, `sysenter`) | as suas próprias (ABI v1) |
| carregador dinâmico (`PT_INTERP` → `ld-linux.so`) e bibliotecas `.so` | só executáveis estáticos |
| glibc ou musl em `/usr/lib` | a libpeach |
| `fork`, `execve`, `mmap`, sinais, pipes, `termios` | `system`/`exec` próprios, sem `mmap` nem sinais |
| links simbólicos, dono, permissões (`chmod +x`) | FAT16: nada disso existe no disco |
| `/proc`, `/dev`, `/etc/passwd`, `/tmp` | `0:/`, sem `/proc` nem `/dev` |

Por isso "aceitar o formato" sozinho não traz programas. É preciso
resolver o conteúdo, e há três caminhos.

## 4. Três caminhos

### a) Portar: compilar o código-fonte para o PeachOS

É o que toda distribuição faz: o Alpine e o Arch não "convertem" nada, eles
compilam o código-fonte original a partir de uma receita (`APKBUILD`,
`PKGBUILD`). Para o PeachOS:

- a **Etapa 5** do roadmap: `time`, `fork`/`exec`/`waitpid`, pipes, sinais,
  `termios`, `mmap` e uma **libc de verdade** (newlib ou musl) sobre as
  syscalls do PeachOS;
- receitas que baixam o código-fonte original e compilam com essa libc (o
  `package.info` ganharia chaves `source` e `build`);
- o primeiro alvo é o **Lua**, que é C puro sem dependências. Depois, um
  editor de texto.

O resultado são pacotes no formato do PeachOS. **É o caminho para o
primeiro "pacote complexo funcionando".**

### b) Converter: `.deb`/`.apk` → `.pkg`, só para o que não é binário

Uma ferramenta no host (`tools/importar.py`, no estilo do `alien`) que lê o
pacote de fora e gera um `.pkg`, mapeando os metadados (`Depends:` →
`depend`) e os caminhos (`/usr/share/...` → `0:/SHARE/...`).

Serve para conteúdo que não depende do sistema: dados, fontes, scripts de
um interpretador que já foi portado (módulos Lua, por exemplo). Custo
baixo. Fica para quando houver o que importar.

### c) "Dobrar a meta": uma camada de compatibilidade com o Linux

Outros sistemas já fizeram isto: o **Linuxulator** do FreeBSD, o **WSL1**
do Windows e as zonas **LX** do illumos rodam binários do Linux sem
recompilar. O kernel reconhece um ELF do Linux e atende as syscalls dele com
a tabela do Linux, traduzindo para as suas.

Pré-requisitos, do mais barato ao mais caro:

1. a tabela de syscalls do Linux i386 (um programa simples usa umas 40:
   `read`, `write`, `openat`, `brk`, `mmap2`, `exit_group`, `ioctl`,
   `getdents64`, `clock_gettime`...);
2. `mmap`, `fork`/`execve`, sinais (as mesmas da Etapa 5);
3. um sistema de arquivos com links simbólicos, dono e permissões (ext2,
   por exemplo). O FAT16 não guarda nada disso;
4. carregador dinâmico (`PT_INTERP`), para os binários que não são
   estáticos.

O marco natural é rodar o **`busybox` estático do Alpine (x86)** sem
modificação: um binário só, estático, com centenas de comandos Unix. Depois
dele, os pacotes do Alpine com musl dinâmica, e aí milhares de pacotes
prontos.

| Caminho | Custo | O que abre |
|---|---|---|
| a) portar | médio (a Etapa 5) | o que for recompilado, um a um |
| b) converter | baixo | dados e scripts |
| c) compatibilidade Linux | alto (é um subsistema inteiro) | o repositório do Alpine inteiro |

## 5. Decisão

- **O formato nativo continua o nosso** (D1, D2, D11). Ele é a porta de
  mão única que já está gravada nos discos, e serve bem a software feito
  para o PeachOS.
- **Formatos de fora entram por tradução**, nunca lidos direto pelo `pkg`
  do sistema: conversão no host (b) para conteúdo, e a camada Linux (c)
  para binários. Assim o `pkg` não precisa conhecer cinco formatos, e uma
  mudança no `.deb` não quebra nada aqui dentro.
- **A ordem é:** rede e repositório assinado (Etapa 4) → libc e o primeiro
  porte, o Lua (Etapa 5) → camada Linux com o `busybox` estático como marco
  (Etapa 7 no [roadmap](../ROADMAP.md)).
