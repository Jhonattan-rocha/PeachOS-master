# Desenho: gerenciador de pacotes

> Status: **aceito** (2026-11-28). Etapa 2 e o índice da etapa 3
> implementados (seção 6); as mudanças em relação ao plano estão marcadas
> com **Mudou na implementação**.

## 1. Como decidir: portas de mão única e de mão dupla

Dá para andar em passos pequenos sem se arrepender depois, desde que se
separe dois tipos de decisão:

- **Mão dupla** (fácil de desfazer): a interface do comando `pkg`, o
  algoritmo de resolução de dependências, a forma de baixar pacotes, a
  organização interna do código. Essas decisões são tomadas com o mínimo de
  informação e mudadas quando aparecer coisa melhor.
- **Mão única** (cara de desfazer): tudo que fica **gravado fora do código**
  e precisa continuar sendo lido no futuro. Isso inclui pacotes já
  distribuídos, o banco de instalados nos discos dos usuários, a ordem de
  versões já publicadas e programas compilados contra a ABI. Essas decisões
  são tomadas **agora**, mesmo que a versão 1 só implemente uma parte delas,
  e precisam ter espaço reservado para crescer.

Este documento fixa as de mão única (D1–D11). A seção 6 diz o que cada etapa
implementa.

## 2. Objetivos e não objetivos

**Objetivos:** instalar, remover, listar e verificar programas; atualizar
para versões novas; resolver dependências; funcionar a partir de arquivo
local, de um disco de repositório e, depois, pela rede; nunca deixar o
sistema num estado inconsistente se faltar energia no meio.

**Fora do escopo (por enquanto):** bibliotecas compartilhadas (os programas
são estáticos), compilar a partir do código-fonte dentro do PeachOS,
prioridades entre repositórios além de "vale o primeiro" (D11).

## 3. Pré-requisitos no sistema

### P1 — Nomes longos (VFAT) no FAT16

Hoje o driver só **cria** nomes 8.3. Nomes de pacote (`jogo-da-velha`),
arquivos de pacote (`jogo-da-velha-1.0.0-1.pkg`) e o banco de instalados (uma
pasta por pacote) não cabem nisso. Se o pacote for desenhado em volta do 8.3,
essa limitação fica gravada no formato e no banco para sempre. Por isso as
entradas de nome longo (LFN) do VFAT vêm **antes** do `pkg`: leitura (o driver
hoje só as ignora) e escrita, com o nome curto gerado (`JOGODA~1.PKG`) e o
*checksum* que liga as duas entradas. A validação usa `mtools` e `fsck.fat`,
como no resto do FAT16.

### P2 — Congelar a ABI na versão 1

A ABI (syscalls e structs em `include/peachos/`) ainda tem limites da era
8.3: `peachos_dirent.name[13]` e caminhos de 128 bytes. Enquanto nenhum
programa compilado circula fora deste repositório, é possível corrigir isso
**uma vez**:

- `PEACHOS_MAX_NAME` = 256 e `PEACHOS_MAX_PATH` = 256;
- `PEACHOS_ABI_VERSION 1` em `include/peachos/syscall.h`, consultável por uma
  syscall nova (`SYS_UNAME`);
- **a partir daí, só mudanças aditivas**: syscalls novas no fim da tabela,
  structs novas em vez de alterar as existentes. Mudar o significado de algo
  existente exige `PEACHOS_ABI_VERSION 2`, e o kernel passa a ter de
  oferecer as duas.

## 4. Decisões de mão única

### D1 — Contêiner: tar (ustar), com o manifesto primeiro

Um pacote é um arquivo **tar** no formato ustar:

```
.PKGINFO            ← sempre o primeiro membro
.FILES              ← lista de arquivos com SHA-256 (D7)
BIN/hello.elf       ← o conteúdo, com caminhos relativos à raiz "0:/"
SHARE/hello/LEIAME.txt
```

- **Por que tar:** é um padrão de 40 anos, ferramentas do mundo inteiro o
  leem e escrevem (o `mkpkg` usa o `tarfile` do Python), e o leitor em C
  cabe em ~150 linhas (cabeçalhos de 512 bytes, sem compressão).
- **Manifesto primeiro:** dá para ler nome, versão e dependências sem
  percorrer o pacote inteiro. Isso vai importar quando o pacote vier pela
  rede.
- **Membros que começam com `.` são metadados reservados.** Leitores ignoram
  os que não conhecem (`.SIGNATURE`, `.INSTALL`... no futuro). Arquivos do
  conteúdo nunca começam com `.` na raiz.
- **Compressão no futuro sem mudar a extensão:** o leitor identifica o tipo
  pelo conteúdo (a assinatura `ustar` fica no byte 257; formatos
  comprimidos têm assinaturas próprias), não pela extensão.

### D2 — Manifesto `.PKGINFO`: `chave = valor`

```
# Gerado por tools/mkpkg.py
format = 1
name = hello
version = 1.2.0-1
arch = i686
abi = 1
description = Mostra os argumentos recebidos
license = GPL-2.0
depend = libexemplo>=2.0
conflict = hello-antigo
provide = saudacao
backup = ETC/hello.conf
```

- Texto ASCII, uma chave por linha, `#` comenta. **Chave repetida = lista**
  (`depend` aparece uma vez por dependência).
- `format` é o primeiro campo. Um leitor **recusa** um `format` maior do que
  conhece e **ignora** chaves desconhecidas. Assim, acrescentar um campo
  novo nunca quebra versões antigas, e uma mudança incompatível sobe o
  `format`.
- **Obrigatórios desde a versão 1:** `format`, `name`, `version`, `arch`,
  `abi`. Os demais são lidos e guardados no banco desde já, mesmo que a
  versão 1 ainda não aja sobre eles (dependências só serão resolvidas na
  etapa 3, mas pacotes da etapa 2 já as declaram).
- **Por que não JSON:** o parser em C seria dez vezes maior, e o formato
  `chave = valor` já é o que o pacman (Arch Linux) usa no `.PKGINFO`.

### D3 — Nomes de pacote

`[a-z0-9][a-z0-9+._-]*`, até 64 caracteres, só minúsculas. Nome de pacote
**não** é nome de arquivo: o pacote `hello` instala `BIN/hello.elf`.

### D4 — Versões e comparação

Formato `[época:]versão-revisão`, como no pacman e no dpkg:

- **versão:** a do programa (`1.2.0`);
- **revisão:** a do empacotamento (`-1`, `-2`...), que sobe quando o pacote
  é refeito sem o programa mudar;
- **época:** opcional, só para corrigir esquemas de versão que mudaram
  (`1:0.9` > `2.5`).

A **comparação** é definida agora porque, depois de publicada uma versão,
mudar a ordem quebra atualizações. É o algoritmo `vercmp` do pacman: os
trechos numéricos comparam como números (`1.10 > 1.9`), os alfabéticos como
texto, e letras grudadas no fim indicam **pré-lançamento**:

```
1.0a < 1.0b < 1.0beta < 1.0rc < 1.0 < 1.0.a < 1.0.1
1 < 1.0 < 1.1 < 1.1.1 < 1.2 < 2.0 < 3.0.0
```

Essas duas linhas, mais os casos de borda (época, revisão, zeros à
esquerda), viram uma tabela de testes unitários escrita **antes** da
implementação. A tabela é a especificação.

### D5 — Hierarquia de diretórios

Inspirada no FHS do Linux, com nomes longos (P1):

| Caminho | Conteúdo |
|---|---|
| `0:/BIN/` | executáveis (o shell procura comandos aqui) |
| `0:/LIB/` | reservado (bibliotecas, no futuro) |
| `0:/SHARE/<pacote>/` | dados e documentação de cada pacote |
| `0:/ETC/` | configuração; arquivos listados em `backup` são preservados |
| `0:/VAR/LIB/PKG/` | banco de pacotes instalados (D6) |
| `0:/VAR/CACHE/PKG/` | pacotes baixados (etapas 3 e 4) |
| `0:/VAR/LIB/PKG/STAGE/` | diário das transações (D8) |
| `0:/TMP/` | temporários |

**O sistema base também é pacote.** `shell`, `pkg`, `hello`, `blank`,
`crash` e `selftest` viram pacotes, e o pacote `base` é dono dos diretórios
desta tabela (assim eles não somem quando o último programa sai). A imagem de
disco é montada **instalando-os** (D9). Desde o primeiro boot, o banco sabe a
quem pertence cada arquivo de `0:/BIN`, e o próprio shell pode ser atualizado
pelo `pkg`.

### D6 — Banco de pacotes instalados

```
0:/VAR/LIB/PKG/
  FORMAT                 "1": versão do formato do banco
  LOCAL/
    hello/
      PKGINFO            cópia do .PKGINFO
      FILES              cópia do .FILES: "sha256 tamanho caminho" por linha
    shell/
      ...
```

- **Uma pasta por pacote**, em texto puro: dá para inspecionar com `cat` e
  consertar à mão, e atualizar um pacote não exige reescrever um arquivo
  gigante.
- **`FORMAT`** permite migrações: um `pkg` novo que encontra `FORMAT = 1`
  converte para `2` uma vez só.
- **Ponto de confirmação:** a pasta do pacote é escrita com um nome
  temporário e depois **renomeada** para `LOCAL/<nome>`. Um pacote só existe
  para o sistema depois do `rename`, que já é atômico no nosso FAT16
  (cria-depois-apaga).

### D7 — Integridade

- O `.FILES` de todo pacote lista o **SHA-256** de cada arquivo. O `pkg`
  confere ao instalar e guarda no banco, e `pkg verify` detecta arquivos
  corrompidos ou alterados depois.
- Na etapa 3, o índice do repositório traz o SHA-256 de cada **pacote
  inteiro**.
- **Assinatura** (ed25519) fica reservada para o índice do repositório, num
  arquivo `.SIG` ao lado. O formato do pacote não precisa mudar para isso.

### D8 — Transações

Instalar segue uma ordem que torna seguro interromper em qualquer ponto:

1. **Validar** o pacote: `format`, `arch`, `abi`, nome, e caminhos sem `..`,
   sem caminho absoluto e sem membro `.` fora dos reservados.
2. **Conflitos:** nenhum arquivo do pacote pode pertencer a outro pacote
   instalado, nem existir sem dono (a não ser com `--force`).
3. **Preparar:** extrair para `0:/VAR/LIB/PKG/STAGE/.novo-<nome>/`,
   conferindo o SHA-256 de cada arquivo.
4. **Confirmar:** `rename` da preparação para `STAGE/instalar-<nome>/`.
5. **Instalar:** mover cada arquivo para o lugar com `rename`.
6. **Registrar** no banco (D6) e apagar o diário.

Antes do passo 4, uma queda não mudou nada fora do diário, e o próximo `pkg`
descarta a preparação. Depois dele, o próximo `pkg` **termina** a
instalação. Remover é simétrico: o ponto de confirmação é mover o registro do
banco para `STAGE/remover-<nome>/`, que passa a dizer o que falta apagar.
Atualizar é instalar com a cópia do registro antigo junto no diário
(`STAGE/atualizar-<nome>/`): depois da confirmação, a versão nova entra, o
que só a antiga tinha sai, e o registro é trocado.
Detalhes e a tabela de recuperação em [08-pacotes](../conceitos/08-pacotes.md#87-queda-de-energia-o-diário).

**Mudou na implementação.** O plano era a etapa 2 garantir só a ordem dos
passos e a etapa 3 trazer um diário num arquivo `JOURNAL`. Ao implementar,
ficou claro que a área de preparação **já tem tudo o que um diário precisa**
(a lista de arquivos e o conteúdo conferido): bastou guardá-la num lugar que
ninguém limpa (`VAR/LIB/PKG/STAGE`, e não `TMP/`) e fazer do `rename` dela o
ponto de confirmação. Com isso, o diário saiu quase de graça e foi adiantado.

### D9 — Uma implementação, dois alvos

A biblioteca do `pkg` (`libpkg`) é C que compila **para o PeachOS e para o
Linux**. As operações de arquivo passam por uma camada fina (`os.h`): no
PeachOS, a libpeach; no Linux, POSIX. Com isso:

- os testes unitários exercitam o código de verdade, com ASan, em diretórios
  temporários do Linux;
- **a imagem de disco é montada pelo próprio `pkg`**, compilado para o host e
  rodando com `--root build/root/` (`tools/mkroot.py`), como o
  `pacman --root` e o `dpkg --root`. O que o build grava é exatamente o que
  o PeachOS leria;
- o `mkpkg` (gerar pacotes) fica em Python, por usar o `tarfile` padrão, e os
  testes cruzam: o que o Python gera, o C lê.

### D10 — Compatibilidade com o kernel

`abi = N` no manifesto é o nível de ABI contra o qual o programa foi
compilado (P2). O `pkg` pergunta ao kernel (`SYS_UNAME`) e recusa pacotes que
precisem de uma ABI mais nova. `arch = i686` já está no manifesto para o dia
em que existir outra arquitetura.

### D11 — Repositórios: o `INDEX` e o `REPOS`

Decidido na etapa 3 (era a primeira pergunta em aberto da seção 7).

**Um repositório é um diretório** com o índice e os pacotes:

```
1:/REPO/
  INDEX                      o índice
  INDEX.SIG                  (reservado: assinatura ed25519, D7)
  frase-1.0.0-1.pkg          os pacotes, como nome-versão.pkg
  ...
```

**O `INDEX` é texto**, em blocos separados por linha em branco:

```
index = 1                        ← cabeçalho: formato do índice e nome
repo = base

format = 1                       ← o .PKGINFO de frase-1.0.0-1.pkg, inteiro
name = frase
version = 1.0.0-1
arch = i686
abi = 1
depend = frase-dados
repo_file = frase-1.0.0-1.pkg    ← o índice acrescenta 3 chaves
repo_size = 33792
repo_checksum = sha256:9f2c...
```

- **Cada bloco é um `.PKGINFO` de verdade**, copiado do pacote. O leitor é o
  mesmo, e um campo novo no manifesto aparece no índice sem mudar nada.
- As chaves `repo_*` são do índice: **nenhum `.PKGINFO` pode usá-las** (o
  `mkrepo.py` recusa). Como o leitor de manifesto ignora chaves
  desconhecidas, elas não atrapalham.
- O checksum leva o algoritmo no valor (`sha256:`). Trocar de algoritmo um
  dia não muda o formato; um `pkg` antigo recusa o que não conhece.
- `index` maior que o conhecido é recusado; chaves desconhecidas são
  ignoradas, no cabeçalho e nos blocos.
- **Por que texto e não um tar** (como o `repo.db` do pacman, que era a
  ideia da seção 7): pelo mesmo motivo do banco (D6). Dá para ler com `cat`
  no PeachOS, um bloco por vez cabe em pouca memória, e o tar só ajudaria
  se o índice carregasse outros arquivos por pacote (listas de arquivos).
  Se isso um dia fizer falta, vai num arquivo separado (`FILES`), sem
  mexer no `INDEX`.

**A configuração fica em `0:/ETC/PKG/REPOS`**, uma seção por repositório:

```
[base]
origin = 1:/REPO
```

- A ordem das seções é a prioridade: quando dois repositórios têm o mesmo
  pacote, vale o primeiro. Para uma dependência com versão (`libfoo>=3.0`),
  o primeiro que **satisfaz** vale.
- `origin` é onde o `source` busca (seção 5). Hoje, um diretório; depois,
  `tftp://` e `http://`. O formato não muda.
- O arquivo é configuração do pacote `pkg` (`backup`): editado pelo
  usuário, sobrevive a uma reinstalação (`.pkgsave`).

**O `pkg` só lê cópias locais.** `pkg update` baixa cada `INDEX`, valida o
arquivo inteiro e só então o guarda em `0:/VAR/LIB/PKG/SYNC/<repo>`. Um
índice quebrado nunca substitui um bom. Os pacotes baixados ficam em
`0:/VAR/CACHE/PKG/` e são conferidos contra o `repo_checksum` antes de
instalar.

## 5. Arquitetura do código

```
pkg (comando)              update · install · remove · list · search · info · files · owns · check · verify
 └─ libpkg
     ├─ manifest   .PKGINFO: ler, validar, escrever
     ├─ version    vercmp (D4)
     ├─ archive    leitor tar ustar em fluxo (próximo membro, ler dados)
     ├─ sha256     integridade (D7)
     ├─ db         banco de instalados (D6), com migração por FORMAT
     ├─ installed  os instalados carregados para as conferências
     ├─ repo       REPOS e INDEX (D11), o conjunto do que há nos repositórios
     ├─ transaction  instalar/remover/conferir com diário (D8)
     ├─ fs         mkdir -p, rm -r sobre os.h
     ├─ resolve    o plano: dependências primeiro, conflitos, arch/ABI
     ├─ sync       update e install NOME (plano → baixar → instalar)
     └─ source     de onde vêm os arquivos: interface com implementações
                   diretório local (outro disco) · TFTP · HTTP (etapa 4)
 └─ os.h  arquivos/diretórios: libpeach (PeachOS) ou POSIX (Linux)
```

A interface `source` é o equivalente da VFS do kernel: o resto do `pkg` não
sabe se o pacote veio de um arquivo, de outro disco ou da rede. Trocar ou
acrescentar uma origem não mexe na instalação.

## 6. O que cada etapa implementa

A ABI veio antes dos nomes longos: o `readdir` precisa de espaço para
devolver um nome longo, e a struct antiga tinha 13 bytes.

| Etapa | Entrega | Usa as decisões |
|---|---|---|
| **2a** | ABI v1 congelada: nomes e caminhos de 256, `SYS_UNAME` (P2) ✅ | D10 |
| **2b** | nomes longos no FAT16 (P1) ✅ | — |
| **2c** | `libpkg`: manifest, version, archive, sha256, db; testes no host ✅ | D1–D4, D6, D7 |
| **2d** | receitas `package.info`; `pkg` no host; imagem montada pelo `pkg --root` ✅ | D5, D9 |
| **2e** | `pkg` no PeachOS: `install ARQUIVO`, `remove`, `list`, `info`, `files`, `owns`, `check`, `verify` ✅ | D8 (com diário) |
| **3** | disco de repositório, índice, `update`, `install NOME`, `search`, dependências, `upgrade` ✅; assinatura ⬜ | D7, D8, D11 |
| **4** | origem TFTP pela rede | `source` |

## 7. Perguntas em aberto

- ~~**Formato do índice do repositório**~~: decidido em D11 (texto, não
  tar).
- **Instalar vários pacotes numa transação só**: hoje cada pacote do plano
  é uma transação. Se o terceiro de três falhar num conflito de arquivo (o
  único que não dá para conferir antes de baixar), os dois primeiros ficam.
  Eles são válidos sozinhos, mas o ideal é o plano inteiro ou nada, e isso
  exige um diário com vários pacotes.
- **Scripts de instalação** (`.INSTALL`): úteis, mas exigem pensar em
  segurança. O membro fica reservado e o comportamento fica para depois.
- **Atualizar o shell em uso:** trocar o arquivo é seguro (o executável já
  está na memória) e o `pkg` se atualiza enquanto roda (há teste de
  integração). Falta decidir se o `pkg` avisa para reiniciar o shell.
