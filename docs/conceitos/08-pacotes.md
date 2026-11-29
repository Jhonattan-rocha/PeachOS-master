# 8. Pacotes

> Por que cada coisa é assim (e o que ainda vem): veja o
> [desenho do gerenciador de pacotes](../design/gerenciador-de-pacotes.md).
> Este documento descreve os formatos **como estão implementados**.

## 8.1 O arquivo `.pkg`

Um pacote é um arquivo **tar** no formato ustar:

```
$ tar tvf build/pkgs/hello-1.0.0-1.pkg
-rw-r--r-- 0/0     125 1970-01-01 00:00 .PKGINFO
-rw-r--r-- 0/0      98 1970-01-01 00:00 .FILES
drwxr-xr-x 0/0       0 1970-01-01 00:00 BIN/
-rw-r--r-- 0/0   20084 1970-01-01 00:00 BIN/hello.elf
```

| Membro | Regra |
|---|---|
| `.PKGINFO` | o manifesto, **sempre o 1º** |
| `.FILES` | a lista de conteúdo com SHA-256, **sempre o 2º** |
| o resto | o conteúdo, com caminhos relativos à raiz `0:/` |

Membros que começam com `.` são reservados para metadados. Quem lê recusa
links, dispositivos e cabeçalhos estendidos (PAX/GNU) e qualquer caminho
absoluto, com `..`, `\` ou `:`. Isso impede um pacote de gravar fora de onde
deve (`../../BIN/shell.elf`).

Como é tar comum, dá para inspecionar no Linux com `tar tvf` e `tar xOf
pacote.pkg .PKGINFO`.

## 8.2 `.PKGINFO`

```
format = 1
name = hello
version = 1.0.0-1
arch = i686
abi = 1
description = Mostra os argumentos recebidos
license = GPL-2.0
```

| Chave | Obrigatória | Tipo |
|---|---|---|
| `format` | sim | número; versões que este `pkg` não conhece são recusadas |
| `name` | sim | `[a-z0-9][a-z0-9+._-]*`, até 64 |
| `version` | sim | `[época:]versão-revisão` |
| `arch` | sim | `i686` |
| `abi` | sim | `PEACHOS_ABI_VERSION` contra a qual foi compilado |
| `description`, `license`, `url` | não | texto |
| `depend`, `conflict`, `provide` | não, **repetível** | `nome`, `nome>=1.0`, `nome=1.0-2`... |
| `backup` | não, **repetível** | caminho de configuração a preservar |

**Regras de evolução:** chave desconhecida é ignorada (um campo novo não
quebra versões antigas do `pkg`); chave de valor único repetida é erro; e
todo erro diz a linha.

## 8.3 `.FILES`

```
d - 0 BIN/
f 475363a8d87a685687c2f23c92fd9136ed6c53656f8ef3a9c8dc75922e3aeed8 20084 BIN/hello.elf
```

Uma linha por item: tipo (`f` arquivo, `d` diretório), SHA-256 (`-` para
diretório), tamanho e caminho. O caminho fica por último porque pode ter
espaços (`SHARE/hello/Leia me.txt`).

Ao ler um pacote, **cada arquivo passa pelo SHA-256 enquanto é lido** e
precisa bater com esta lista, e cada item listado precisa aparecer exatamente
uma vez. Um arquivo a mais, a menos, duplicado ou alterado é recusado.

## 8.4 Versões

`1.2.0-1` é a versão `1.2.0` do programa, empacotada pela 1ª vez. Se o pacote
for refeito sem o programa mudar, a revisão sobe para `-2`. A época
(`1:0.9-1`) só serve para consertar esquemas de versão que mudaram.

A comparação é a do `vercmp` do pacman:

```
1.0a < 1.0b < 1.0beta < 1.0p < 1.0pre < 1.0rc < 1.0 < 1.0.a < 1.0.1
1 < 1.0 < 1.1 < 1.1.1 < 1.2 < 2.0 < 3.0.0
1.9 < 1.10        2.0-9 < 2.1-1        9.9-9 < 1:0.1-1
```

A especificação executável é `tests/unit/test_pkg_version.c`. Experimente
no PeachOS: `pkg vercmp 1.0rc1 1.0` imprime `-1`.

## 8.5 Banco de pacotes instalados

```
0:/VAR/LIB/PKG/
  FORMAT                  "1"
  LOCAL/
    hello/
      PKGINFO             o .PKGINFO, como veio
      FILES               o .FILES (base para remover e verificar)
```

Texto puro, uma pasta por pacote: dá para ler com `cat` e consertar à mão.

**Queda de energia.** Toda mudança passa por um nome temporário e um
`rename`, que é o ponto de confirmação:

| Operação | Passos | Se cair no meio |
|---|---|---|
| registrar | grava em `LOCAL/.novo-hello/`, depois `rename` para `LOCAL/hello` | a sobra `.novo-*` é apagada ao abrir o banco |
| tirar | `rename` de `LOCAL/hello` para `.removido-hello`, depois apaga | a sobra `.removido-*` é terminada ao abrir |

`FORMAT` maior que o conhecido é recusado. Quando existir o formato 2, a
migração entra em `pkg_db_open`.

## 8.6 A `libpkg`

```
programs/pkg/
  pkg.c              o comando (interface)
  lib/
    pkg.h common.c   erros, caminhos seguros
    version.c        vercmp, nomes, dependências
    sha256.c         SHA-256 (FIPS 180-4)
    manifest.c       .PKGINFO
    archive.c        leitor de tar em fluxo
    package.c        .FILES e o pacote verificado
    db.c             banco de instalados
    os.h             mkdir/remove/rename/stat/listdir
  os_peachos.c       os.h sobre as syscalls do PeachOS
  host/os_posix.c    os.h sobre POSIX (Linux)
```

O **mesmo código** compila para o PeachOS (com a libpeach) e para o Linux
(`PEACHOS_HOST`, com a libc). No Linux ele roda nos testes unitários, sob
ASan, contra pacotes gerados pelo `mkpkg.py`, e o Python que escreve e o C que
lê são conferidos um contra o outro. A camada `os.h` reproduz no Linux a
semântica do PeachOS onde elas diferem: `rename` nunca sobrescreve.

## 8.7 Ferramentas

**Criar um pacote** (no build, dentro do container):

```sh
python3 tools/mkpkg.py --name hello --version 1.0.0-1 \
    --description "Mostra os argumentos recebidos" \
    --depend libfoo>=2.0 \
    --file BIN/hello.elf=build/strip/hello.elf \
    -o build/pkgs/hello-1.0.0-1.pkg
```

A saída é reproduzível: datas fixas, dono 0 e ordem alfabética.

**No PeachOS** (por enquanto, só leitura):

```
0:/> pkg info 0:/PKGS/hello-1.0.0-1.pkg
0:/> pkg verify 0:/PKGS/hello-1.0.0-1.pkg
0:/> pkg list
0:/> pkg vercmp 1.0 1.0.1
```

`install` e `remove` chegam na etapa 2e do [roadmap](../ROADMAP.md).
