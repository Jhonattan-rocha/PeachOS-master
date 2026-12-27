# 8. Pacotes

> Por que cada coisa é assim (e o que ainda vem): veja o
> [desenho do gerenciador de pacotes](../design/gerenciador-de-pacotes.md).
> Este documento descreve os formatos e o comportamento **como estão
> implementados**.

```
0:/> pkg remove hello
hello 2.0.0-1 removido
0:/> hello
hello: comando nao encontrado (digite 'help')
0:/> pkg install 0:/VAR/CACHE/PKG/hello-2.0.0-1.pkg
hello 2.0.0-1 instalado
0:/> pkg owns 0:/BIN/hello.elf
0:/BIN/hello.elf pertence a hello
0:/> pkg remove pkg
pkg: operacao recusada: 'pkg' e essencial para o sistema (use --force se tiver certeza)
[pkg terminou com codigo 1]
0:/> pkg check
tudo certo
```

## 8.1 O arquivo `.pkg`

Um pacote é um arquivo **tar** no formato ustar:

```
$ tar tvf build/pkgs/hello.pkg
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
version = 2.0.0-1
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
| `essential` | não | `yes`: o sistema não funciona sem ele (`shell`, `pkg`, `base`) |
| `depend`, `conflict`, `provide` | não, **repetível** | `nome`, `nome>=1.0`, `nome=1.0-2`... |
| `backup` | não, **repetível** | caminho de configuração a preservar |

**Regras de evolução:** chave desconhecida é ignorada (um campo novo não
quebra versões antigas do `pkg`); chave de valor único repetida é erro; e
todo erro diz a linha.

`essential` é o primeiro exemplo dessa regra na prática: entrou depois do
formato 1 sem mudar o `format`, porque um `pkg` antigo que não o conhece
simplesmente o ignora.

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
      FILES               o .FILES (base para remover e conferir)
    shell/ ...
  STAGE/                  diário das transações (8.7); vazio quando nada está em andamento
```

Texto puro, uma pasta por pacote: dá para ler com `cat` e consertar à mão.

Toda mudança no banco passa por um nome temporário e um `rename`, que é o
ponto de confirmação:

| Operação | Passos | Se cair no meio |
|---|---|---|
| registrar | grava em `LOCAL/.novo-hello/`, depois `rename` para `LOCAL/hello` | a sobra `.novo-*` é apagada ao abrir o banco |
| tirar | `rename` de `LOCAL/hello` para `.removido-hello`, depois apaga | a sobra `.removido-*` é terminada ao abrir |

`FORMAT` maior que o conhecido é recusado. Quando existir o formato 2, a
migração entra em `pkg_db_open`.

## 8.6 Instalar e remover

**`pkg install ARQUIVO.pkg`** confere tudo **antes** de tocar no disco,
nesta ordem:

1. **Arquitetura e ABI**: o `pkg` pergunta ao kernel (`SYS_UNAME`) e recusa
   pacote de outra arquitetura ou que precise de uma ABI mais nova. A ABI só
   cresce, então um programa feito para a ABI 1 roda num kernel com a 2.
2. **Já instalado?** Recusado (trocar de versão é o `upgrade` da etapa 3;
   por enquanto, `remove` e depois `install`).
3. **Dependências**: cada `depend` precisa ser satisfeito por um instalado,
   pelo nome ou por um `provide`. `provide = foo=2.0` satisfaz
   `depend = foo>=2.0`; `provide = foo`, sem versão, só satisfaz
   `depend = foo` (a regra do pacman).
4. **Conflitos declarados, nos dois sentidos**: o novo não pode conflitar
   com um instalado, nem um instalado com o novo.
5. **Conflitos de arquivo**: nenhum arquivo do pacote pode ser de outro
   pacote (diretório compartilhado, como `BIN/`, pode). Um arquivo que existe
   mas não é de pacote nenhum é recusado, a não ser com `--force`. Um
   arquivo no lugar de um diretório também é recusado.

Depois extrai, conferindo o SHA-256 de cada arquivo, e só então põe os
arquivos no lugar e registra no banco (8.7).

**`pkg remove NOME`**:

- recusa um pacote **essencial** e um pacote do qual outro instalado
  **depende** (e que nenhum outro fornece). `--force` passa por cima dos
  dois, com aviso;
- apaga os arquivos do pacote. Um arquivo de **configuração** (`backup`)
  que foi modificado **não é perdido**: vira `CAMINHO.pkgsave`;
- apaga os diretórios do pacote, dos mais fundos para os mais rasos, só se
  nenhum outro pacote os listar e se ficarem vazios. Por isso o `base` é
  dono de `BIN/`, `ETC/`, `TMP/`...: eles nunca somem quando o último
  programa sai.

**`pkg check [NOME]`** confere cada arquivo instalado contra o SHA-256 do
banco e diz o que está **faltando**, **modificado** ou com o **tipo errado**.
Configuração modificada aparece, mas não conta como problema.

## 8.7 Queda de energia: o diário

Instalar mexe em vários arquivos. Se a energia cair no meio, o que fica? A
regra é que **o pacote fica inteiro ou ausente, nunca pela metade**. Toda
operação tem **um** ponto de confirmação, que é um `rename`:

```
pkg install hello.pkg
  ├─ confere (8.6)                          nada mudou ainda
  ├─ extrai para STAGE/.novo-hello/         arquivos numerados (0, 1...) + PKGINFO + FILES,
  │                                         cada um conferido pelo SHA-256
  ├─ rename .novo-hello → instalar-hello    ◄── PONTO DE CONFIRMAÇÃO
  ├─ move cada arquivo para o lugar
  ├─ registra em LOCAL/hello
  └─ apaga STAGE/instalar-hello

pkg remove hello
  ├─ confere (essencial? dependentes?)      nada mudou ainda
  ├─ rename LOCAL/hello → STAGE/remover-hello  ◄── PONTO DE CONFIRMAÇÃO
  ├─ apaga cada arquivo (configuração modificada → .pkgsave)
  ├─ apaga os diretórios que ficaram vazios
  └─ apaga STAGE/remover-hello
```

Toda execução do `pkg` olha o `STAGE/` antes de qualquer coisa:

| Encontrou | Significa | Faz |
|---|---|---|
| `.novo-hello/` | caiu **antes** de confirmar | apaga: é como se nada tivesse acontecido |
| `instalar-hello/` | caiu **depois** de confirmar | termina: move o que ainda está lá e registra |
| `remover-hello/` | caiu **depois** de confirmar | termina: apaga o que ainda existe |

Terminar funciona porque cada passo pode ser repetido sem estragar nada: um
arquivo que já saiu do diário foi movido antes da queda e é pulado; um
arquivo que já foi apagado também; um registro que já existe é aceito.

```
0:/> pkg install 0:/VAR/CACHE/PKG/hello-2.0.0-1.pkg --interrupt-after 4
pkg: erro de leitura/escrita: interrompido no passo 4 (queda simulada)
[pkg terminou com codigo 1]
0:/> pkg list
pkg: concluindo a instalacao interrompida de 'hello'
base                 2.0.0-1      Hierarquia de diretorios e documentos do sistema
...
hello                2.0.0-1      Mostra os argumentos recebidos
```

`--interrupt-after N` existe só para testes: simula a queda depois do passo
N. O teste unitário `test_pkg_install.c` derruba a instalação e a remoção em
**cada** passo possível e confere que, depois da recuperação, o pacote está
inteiro (`pkg check` sem problemas) ou ausente (nenhum arquivo dele), e que o
diário ficou vazio. O teste de integração faz o mesmo no FAT16 do PeachOS.

Por que tudo o que pode falhar é conferido antes do ponto de confirmação?
Porque depois dele não há como desistir: se mover um arquivo falhasse por um
conflito descoberto tarde, a transação ficaria presa. Por isso as conferências
de 8.6 incluem até "um diretório acima do arquivo existe como arquivo".

## 8.8 Como o disco é montado

O sistema base **também é pacote**. Cada programa tem uma receita, no mesmo
formato `chave = valor` do `.PKGINFO`:

```
# programs/shell/package.info
name = shell
version = 2.0.0-1
description = Interpretador de comandos do PeachOS
license = GPL-2.0
essential = yes
```

O build acrescenta o executável (`BIN/shell.elf`), `arch` e `abi`. O pacote
`base` (`packages/base/package.info`) usa duas chaves que só existem na
receita: `dir`, para os diretórios do sistema, e `tree`, para incluir uma
pasta inteira (`packages/base/files/`, que vira `0:/DOCS`...).

Depois, o `pkg` compilado **para o Linux** instala tudo numa raiz de
preparação, como o `pacman --root`:

```sh
tools/mkroot.py --pkg build/host/pkg --root build/root build/pkgs/*.pkg
```

O `mkroot.py` ordena os pacotes pelas dependências, roda
`pkg --root build/root install` em cada um, guarda uma cópia em
`VAR/CACHE/PKG/<nome>-<versão>.pkg` (para reinstalar dentro do PeachOS) e
termina com `pkg check`. O `mkimage.py` copia essa raiz para a imagem. O
caminho inteiro está em [DESENVOLVIMENTO](../DESENVOLVIMENTO.md#como-a-imagem-é-montada).

Assim, desde o primeiro boot o banco sabe de quem é cada arquivo, e o que o
build grava é exatamente o que o `pkg` do PeachOS gravaria: **é o mesmo
código C**.

## 8.9 A `libpkg`

```
programs/pkg/
  pkg.c              o comando (interface)
  package.info       a receita do próprio pkg
  lib/
    pkg.h common.c   erros, caminhos seguros
    version.c        vercmp, nomes, dependências
    sha256.c         SHA-256 (FIPS 180-4)
    manifest.c       .PKGINFO
    archive.c        leitor de tar em fluxo
    package.c        .FILES e o pacote verificado
    db.c             banco de instalados
    transaction.c    install, remove, check e a recuperação (8.6, 8.7)
    fs.c             mkdir -p, rm -r, ler/gravar arquivo inteiro
    os.h             mkdir/remove/rename/stat/listdir
  os_peachos.c       os.h sobre as syscalls do PeachOS
  host/os_posix.c    os.h sobre POSIX (Linux)
```

O **mesmo código** compila para o PeachOS (com a libpeach) e para o Linux
(`PEACHOS_HOST`, com a libc). No Linux ele roda nos testes unitários, sob
ASan, contra pacotes gerados pelo `mkpkg.py`, e é ele que monta a imagem. A
camada `os.h` reproduz no Linux a semântica do PeachOS onde elas diferem:
`rename` nunca sobrescreve, e apagar diretório não vazio dá o mesmo erro.

## 8.10 Usando

| Comando | Faz |
|---|---|
| `pkg install ARQUIVO.pkg [--force]` | instala (`--force`: sobrescreve arquivo sem dono) |
| `pkg remove NOME [--force]` | remove (`--force`: mesmo essencial ou com dependentes) |
| `pkg list` | os instalados, em ordem alfabética |
| `pkg info NOME` ou `pkg info ARQUIVO.pkg` | o manifesto de um instalado ou de um arquivo |
| `pkg files NOME` | os arquivos de um instalado |
| `pkg owns CAMINHO` | qual pacote instalou o arquivo |
| `pkg check [NOME]` | confere os arquivos instalados (SHA-256) |
| `pkg verify ARQUIVO.pkg` | confere um pacote sem instalar |
| `pkg vercmp A B` | compara duas versões |

No Linux, o mesmo comando com `--root DIR`
(`build/host/pkg --root build/root list`).

**Criar um pacote** fora do build:

```sh
python3 tools/mkpkg.py --name meu-jogo --version 0.1.0-1 \
    --description "Jogo da velha" --depend base \
    --file BIN/velha.elf=build/strip/velha.elf \
    -o build/pkgs/meu-jogo.pkg
```

A saída é reproduzível: datas fixas, dono 0 e ordem alfabética.

## 8.11 Limitações conhecidas

- **Sem `upgrade`**: instalar outra versão de um pacote instalado é recusado;
  hoje é `remove` e depois `install`. Vem na etapa 3, junto do repositório.
- **Sem scripts de instalação** (`.INSTALL`): o nome está reservado.
- **O `rename` do FAT16 não é atômico no nível do disco**: ele grava a
  entrada nova e depois apaga a antiga (para o arquivo nunca sumir). Uma
  queda **exatamente** entre as duas gravações deixa o arquivo em dois
  lugares, e é o `fsck` que conserta. O diário garante a consistência na
  granularidade das operações do sistema de arquivos, não abaixo delas. Um
  diário do próprio sistema de arquivos é outro projeto.
- O banco inteiro é carregado na memória a cada operação (manifestos e
  listas de arquivos). Para dezenas de pacotes, sobra; para milhares, um
  índice faria falta.
