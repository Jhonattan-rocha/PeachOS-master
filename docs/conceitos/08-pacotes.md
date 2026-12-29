# 8. Pacotes

> Por que cada coisa é assim (e o que ainda vem): veja o
> [desenho do gerenciador de pacotes](../design/gerenciador-de-pacotes.md).
> Este documento descreve os formatos e o comportamento **como estão
> implementados**.

```
0:/> pkg update
pkg: base: 9 pacote(s) em 1:/REPO
0:/> pkg install frase
pkg: plano: frase-dados 1.0.0-1, frase 1.0.0-1
pkg: baixando frase-dados-1.0.0-1.pkg de 1:/REPO
pkg: frase-dados 1.0.0-1 instalado
pkg: baixando frase-1.0.0-1.pkg de 1:/REPO
pkg: frase 1.0.0-1 instalado
0:/> frase
Devagar se vai ao longe.
0:/> pkg remove frase-dados
pkg: dependencia: 'frase-dados' e necessario para: frase
[pkg terminou com codigo 1]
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

## 8.6 Instalar, atualizar e remover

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

**`pkg upgrade ARQUIVO.pkg`** troca a versão instalada pela do arquivo,
numa transação só:

- recusa versão igual ou mais antiga (voltar de versão só com `--force`, e
  com aviso);
- confere tudo o que a instalação confere (8.6) contra os instalados, menos
  a própria versão que sai: os arquivos dela vão ser trocados, não são
  conflito. Um caminho que muda de arquivo para diretório entre as versões é
  recusado (remova e instale de novo);
- **ninguém pode quebrar**: se um instalado dependia da versão antiga e a
  nova não o satisfaz (`app` precisa de `libfoo<3.0`), a atualização é
  recusada, a não ser com `--force`;
- arquivos que a versão nova não tem mais são apagados (configuração
  modificada vira `.pkgsave`, como na remoção), e diretórios que ficaram sem
  dono e vazios também.

**Configuração (`backup`) numa atualização**, a regra do pacman:

| O usuário mudou o arquivo? | O pacote mudou o arquivo? | Resultado |
|---|---|---|
| não | — | troca pela versão nova, em silêncio |
| sim | não | fica a do usuário |
| sim | sim | fica a do usuário; a nova vai para `ARQUIVO.pkgnew`, com aviso |

"Mudou" é comparar o SHA-256 do arquivo no disco com o do `FILES` da versão
instalada, e o da versão nova com o da antiga. O `ETC/PKG/REPOS` é o exemplo
real: o teste de integração acrescenta um repositório nele e depois atualiza
o próprio `pkg`.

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

pkg upgrade cfg-3.pkg
  ├─ confere (versão, dependentes, arquivos) nada mudou ainda
  ├─ extrai para STAGE/.novo-cfg/           como na instalação, mais a cópia do
  │                                         registro atual (ANTIGO-PKGINFO/FILES)
  ├─ rename .novo-cfg → atualizar-cfg       ◄── PONTO DE CONFIRMAÇÃO
  ├─ põe cada arquivo novo (configuração: a regra de 8.6)
  ├─ apaga o que só a versão antiga tinha
  ├─ troca o registro em LOCAL/cfg
  └─ apaga STAGE/atualizar-cfg
```

Toda execução do `pkg` olha o `STAGE/` antes de qualquer coisa:

| Encontrou | Significa | Faz |
|---|---|---|
| `.novo-hello/` | caiu **antes** de confirmar | apaga: é como se nada tivesse acontecido |
| `instalar-hello/` | caiu **depois** de confirmar | termina: move o que ainda está lá e registra |
| `remover-hello/` | caiu **depois** de confirmar | termina: apaga o que ainda existe |
| `atualizar-cfg/` | caiu **depois** de confirmar | termina: põe o que ainda está lá, apaga o que saiu, troca o registro |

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

Nem todo pacote vem instalado. O `IMAGE_SET` do Makefile diz quais vão para
o disco 0 (`base shell pkg hello blank crash selftest`). **Todos** vão para o
repositório no disco 1 (8.9), e os outros (`frase`, `frase-dados`) se
instalam com `pkg install`. Pacotes sem código, como o `base` e o
`frase-dados`, ficam em `packages/NOME/` (receita + `files/`).

## 8.9 Repositórios

Formatos e motivos: [decisão D11](../design/gerenciador-de-pacotes.md#d11--repositórios-o-index-e-o-repos).

```
0:/ETC/PKG/REPOS             de onde vêm os pacotes          ┐
  [base]                                                     │ configuração
  origin = 1:/REPO                                           ┘ (do pacote pkg)

1:/REPO/INDEX                o que o repositório tem         ┐
1:/REPO/frase-1.0.0-1.pkg    os pacotes                      ┘ o disco 1

0:/VAR/LIB/PKG/SYNC/base     cópia validada do INDEX         ┐
0:/VAR/CACHE/PKG/*.pkg       pacotes baixados e conferidos   ┘ o pkg mantém
```

O `INDEX` é texto: um cabeçalho e, para cada pacote, o `.PKGINFO` dele
inteiro mais `repo_file`, `repo_size` e `repo_checksum`
(`cat 1:/REPO/INDEX` mostra). É gerado pelo `tools/mkrepo.py`.

**`pkg update`** baixa o `INDEX` de cada repositório, **valida o arquivo
inteiro** e só então troca a cópia em `SYNC/`. Um índice quebrado, ou de
outro repositório, é recusado e a cópia antiga continua valendo. Um
repositório fora do ar não impede os outros.

**`pkg install NOME`** e **`pkg upgrade`**:

1. **Plano.** O pacote e as dependências que faltam, dependências primeiro
   (busca em profundidade). Uma dependência já satisfeita por um instalado,
   ou por algo que já está no plano, não entra. Para cada uma, vale o
   primeiro repositório que a **satisfaz**: se o `base` tem `libfoo 2.0` e
   o `extra` tem a `3.0`, `libfoo>=3.0` pega a do `extra`. `pkg install sh`
   aceita um pacote que forneça `sh`. Se só uma versão **mais nova** de um
   instalado satisfaz, ela entra no plano como **atualização**
   (`plano: libfoo 2.0-1 -> 2.1-1, pede-novo 1.0-1`); se só uma mais
   **antiga** satisfaria, o plano é recusado (voltar de versão nunca é
   automático).

   `pkg upgrade` sem nomes põe no plano, em ordem alfabética, todo instalado
   que tem versão mais nova no primeiro repositório que o tem (com as
   dependências novas que ela trouxer); `pkg upgrade NOME...`, só esses.
2. **Conferência do estado final, sem baixar nada.** Com o plano aplicado:
   arquitetura e ABI de cada pacote dele; as dependências dele satisfeitas;
   nenhum conflito declarado (entre ele e os instalados, nos dois sentidos,
   e dentro do plano); e **nenhum instalado que estava satisfeito deixa de
   estar** (`o plano quebraria 'preso', que precisa de 'libfoo<2.1'`).
   Dependência que nenhum repositório tem e ciclos
   (`ciclo-a -> ciclo-b -> ciclo-a`) também param aqui.
3. **Baixar**: para `VAR/CACHE/PKG/`, com o SHA-256 e o tamanho conferidos
   contra o índice. Um pacote que já está no cache e confere não é baixado
   de novo; um que não confere é.
4. **Instalar ou atualizar**, um por vez, cada um com a sua transação
   (8.6, 8.7).

**`pkg search [TEXTO]`** procura no nome e na descrição e marca o que já
está instalado. **`pkg info NOME`** de um pacote não instalado mostra o que
o repositório diz.

O exemplo do repositório é o `frase` (um provérbio ao acaso), que depende
do `frase-dados` (os provérbios, em `0:/SHARE/frase/frases.txt`).

## 8.10 A `libpkg`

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
    installed.c      os instalados carregados para as conferências
    transaction.c    install, remove, check e a recuperação (8.6, 8.7)
    repo.c           REPOS, INDEX e o que os repositórios oferecem (8.9)
    resolve.c        o plano: dependências, conflitos, arch/ABI
    sync.c           update e install NOME
    source.c         de onde vêm os arquivos (hoje: diretório local)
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

## 8.11 Usando

| Comando | Faz |
|---|---|
| `pkg update` | atualiza os índices dos repositórios |
| `pkg install NOME...` | instala dos repositórios, com as dependências |
| `pkg install ARQUIVO.pkg [--force]` | instala um arquivo (`--force`: sobrescreve arquivo sem dono) |
| `pkg upgrade` | atualiza tudo o que os repositórios têm mais novo |
| `pkg upgrade NOME...` | atualiza esses pacotes (com o que a versão nova precisar) |
| `pkg upgrade ARQUIVO.pkg [--force]` | atualiza a partir de um arquivo (`--force`: versão igual ou mais antiga) |
| `pkg search [TEXTO]` | procura nos repositórios |
| `pkg remove NOME [--force]` | remove (`--force`: mesmo essencial ou com dependentes) |
| `pkg list` | os instalados, em ordem alfabética |
| `pkg info NOME` ou `pkg info ARQUIVO.pkg` | o manifesto de um pacote (instalado ou do repositório) ou de um arquivo |
| `pkg files NOME` | os arquivos de um instalado |
| `pkg owns CAMINHO` | qual pacote instalou o arquivo |
| `pkg check [NOME]` | confere os arquivos instalados (SHA-256) |
| `pkg verify ARQUIVO.pkg` | confere um pacote sem instalar |
| `pkg vercmp A B` | compara duas versões |

No Linux, o mesmo comando com `--root DIR`
(`build/host/pkg --root build/root list`).

**Criar um pacote e um repositório** fora do build:

```sh
python3 tools/mkpkg.py --name meu-jogo --version 0.1.0-1 \
    --description "Jogo da velha" --depend base \
    --file BIN/velha.elf=build/strip/velha.elf \
    -o build/pkgs/meu-jogo.pkg
python3 tools/mkrepo.py --name base --output build/repo build/pkgs/*.pkg
```

A saída é reproduzível: datas fixas, dono 0 e ordem alfabética.

## 8.12 Limitações conhecidas

- **Atualizar o `shell` em uso**: o arquivo é trocado, mas o shell que está
  rodando continua com a versão antiga na memória até sair (`exit`, e o
  kernel abre um novo). O próprio `pkg` se atualiza sem problema: o
  carregador de ELF lê o programa inteiro e fecha o arquivo antes de rodar.
- **Sem assinatura**: o índice garante que o pacote é o que o índice diz
  (SHA-256), mas nada garante quem escreveu o índice. O `INDEX.SIG`
  (ed25519) está reservado para quando os pacotes vierem pela rede.
- **O plano não é atômico**: cada pacote é uma transação. Tudo o que dá para
  conferir sem baixar é conferido antes, mas um conflito de **arquivo** no
  terceiro pacote deixa os dois primeiros instalados (são válidos sozinhos,
  e a mensagem diz quais foram).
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
