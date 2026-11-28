# 6. Sistema de arquivos: disco, FAT16 e VFS

## 6.1 Camadas

```
 programa:  open("DOCS/hello.txt", "r")
     │ int 0x80
 syscall:   isr80h_command_open      resolve o caminho relativo ao cwd do processo
     │                               "DOCS/hello.txt" → "0:/DOCS/hello.txt"
 VFS:       vfs_open                 escolhe o disco pelo "0:" e chama o driver dele
     │      (src/fs/file.c)
 driver:    fat16_open               entende a estrutura FAT16
     │      (src/fs/fat/fat16.c)
 disco:     disk_read_block          cache de setores → ATA PIO
            (src/disk/disk.c)
```

A VFS conversa com o driver só por uma tabela de ponteiros de função
(`struct filesystem`): `open`, `read`, `write`, `seek`, `stat`, `readdir`,
`close`, `mkdir`, `unlink`. Um driver de ext2 ou FAT32, por exemplo,
implementaria essas mesmas funções sem mudar nada acima dele. O Linux
organiza o VFS do mesmo jeito.

## 6.2 Caminhos (`src/fs/pparser.c`)

`path_normalize(cwd, caminho)` produz sempre a forma canônica `N:/a/b/c`:

| cwd | entrada | resultado |
|---|---|---|
| `0:/DOCS` | `hello.txt` | `0:/DOCS/hello.txt` |
| `0:/DOCS` | `../BIN/./x.elf` | `0:/BIN/x.elf` |
| `0:/DOCS` | `/BIN` | `0:/BIN` (`/` = raiz do drive atual) |
| qualquer | `0:/../..` | `0:/` (nunca sobe além da raiz) |

`pathparser_parse` quebra o resultado numa lista de partes (`BIN` → `x.elf`)
dentro de **uma única alocação**. A raiz é `first == NULL`.

> **Bugs F02/F03 (original):** a raiz era um nó escrito no **endereço 0**
> (`root->part = "/"` com `root == NULL`), compartilhado por todos os
> caminhos. O `pathparser_free` começava por esse NULL e nunca liberava nada.

## 6.3 Anatomia do FAT16 do PeachOS

Números reais de `build/os.img` (32 MiB). Para conferir:
`./peach shell` e depois `xxd -s 0x8fc00 -l 128 build/os.img`.

```
setor     conteúdo                                      offset em bytes
0         boot sector + BPB                             0x00000
1–1023    kernel (área reservada)                       0x00200
1024–1086 FAT #1  (63 setores = 16.128 entradas)        0x80000
1087–1149 FAT #2  (cópia idêntica)                      0x87e00
1150–1181 diretório raiz (512 entradas × 32 B)          0x8fc00
1182–...  área de dados: cluster 2, 3, 4...             0x93c00
          (16.088 clusters de 4 setores = 2 KiB)
```

O tipo de FAT (12, 16 ou 32) é definido **só pela quantidade de clusters**:
de 4.085 a 65.524 é FAT16. `fat16_resolve` confere isso.

### Entrada de diretório (32 bytes)

| Offset | Tam. | Campo | Exemplo (`hello.txt`) |
|---:|---:|---|---|
| 0 | 8 | nome, maiúsculo, completado com espaços | `HELLO   ` |
| 8 | 3 | extensão | `TXT` |
| 11 | 1 | atributos | `0x20` (arquivo) |
| 12 | 1 | flags do NT: `0x08` nome minúsculo, `0x10` extensão minúscula | `0x18` |
| 14–19 | 6 | data/hora de criação e acesso | |
| 20 | 2 | cluster inicial, parte alta (sempre 0 no FAT16) | `0` |
| 22 | 4 | hora e data de modificação | |
| 26 | 2 | **cluster inicial** | `3` |
| 28 | 4 | **tamanho em bytes** | `59` |

Atributos: `0x01` somente leitura, `0x02` oculto, `0x04` sistema, `0x08`
rótulo do volume, `0x10` diretório, `0x20` arquivo, e **`0x0F` = entrada de
nome longo (LFN)**.

O primeiro byte do nome tem significado especial: `0x00` = fim do diretório
(nenhuma entrada depois), `0xE5` = entrada apagada (pode ser reaproveitada).

As primeiras entradas da raiz da nossa imagem:

```
entrada 0: 'PEACHOS    ' attr=0x08            ← rótulo do volume (não é arquivo!)
entrada 1: 'DOCS       ' attr=0x10 cluster=2  ← diretório
entrada 2: 'BIN        ' attr=0x10 cluster=4
```

> **Bug F09 (original):** o rótulo do volume e as entradas LFN apareciam no
> `ls`. O `Ah` que aparecia dentro de `FILES` era a entrada LFN do
> `hello.txt` (`0x41` = 'A', depois o 'h' em UTF-16).

### A FAT: listas encadeadas de clusters

A FAT é um vetor de `uint16_t`, uma entrada por cluster. O valor é o
**próximo** cluster do arquivo:

```
FAT[0..15] da nossa imagem:
índice:  0    1    2    3    4    5    6    7    8    9   10   11   12   13 ...
valor: fff8 ffff ffff ffff ffff 0006 0007 0008 0009 000a 000b 000c ffff 000e ...
       └────┘   │    │    │    └──────── BLANK.ELF: 5→6→7→8→9→10→11→12→FIM ─┘
     reservadas │    │    BIN (1 cluster)
                │    hello.txt (1 cluster)
                DOCS (1 cluster)
```

`0x0000` = livre, `0xFFF7` = defeituoso, `0xFFF8–0xFFFF` = fim da cadeia.
O `BLANK.ELF` tem 14.636 bytes, que precisam de 8 clusters de 2 KiB: 5 a 12.

## 6.4 Operações (`src/fs/fat/fat16.c`)

### Ler um arquivo

```
pos = 5000, cluster de 2048 bytes
  índice do cluster na cadeia = 5000 / 2048 = 2   → anda 2 passos na FAT
  deslocamento no cluster     = 5000 % 2048 = 904
  lê no máximo 2048 − 904 = 1144 bytes deste cluster; o resto vem do próximo
```

A leitura nunca passa do tamanho do arquivo. A `struct fat_file` guarda um
**cursor** (último cluster visitado), então ler um arquivo do início ao fim
anda na FAT uma vez só, e não uma vez por pedaço.

> **Bug F06 (original):** lia `tamanho_do_cluster` bytes a partir do **meio**
> do cluster e invadia o cluster *fisicamente* vizinho, que pode ser de
> outro arquivo.

### Escrever

Se a posição cai além da cadeia, `fat_alloc_cluster` procura um cluster livre
(a partir de uma dica, `free_hint`), marca como fim de cadeia **nas duas
FATs**, **zera** o cluster e o encadeia no anterior. No fim, a entrada do
diretório é atualizada com o tamanho, o cluster inicial e a data.

Modos de `open`: `"r"` (precisa existir), `"w"` (cria ou **trunca**: libera a
cadeia), `"a"` (cria se não existir; posição no fim).

### `mkdir`

1. resolve o diretório pai e valida o nome 8.3;
2. recusa se o nome já existe (`-EEXIST`);
3. aloca um cluster **zerado**;
4. grava `.` (aponta para o próprio cluster) e `..` (aponta para o pai, ou
   **0** quando o pai é a raiz);
5. grava a entrada no pai: no primeiro espaço livre, ou ganhando um cluster
   novo, se for subdiretório e estiver cheio. A raiz tem tamanho fixo
   (`-ENOSPC`).

Se algo falha no meio, o cluster é devolvido.

> É aqui que estava o [bug do `mkdir`](../bugs/saga-do-mkdir.md). O driver
> novo segue uma regra: **quem aloca, libera**. Cada `open` cria uma
> `struct fat_file` própria e cada `close` a libera. Nenhuma função devolve
> ponteiro para dentro do estado global do volume.

### `unlink` (`rm`)

Recusa diretório não vazio (`-ENOTEMPTY`), libera a cadeia, marca a entrada
com `0xE5` e apaga também as entradas LFN logo antes dela (arquivos criados
no Linux com nomes longos).

### `rename` (`mv`)

1. resolve a origem e o diretório de destino; o destino não pode existir
   (`-EEXIST`), exceto quando é a **mesma** entrada com outra caixa
   (`nota.txt` → `NOTA.TXT`), que é atualizada no lugar;
2. grava uma entrada nova no destino com o mesmo cluster, tamanho e datas;
3. **só depois** apaga a entrada antiga (e as LFN dela). Se a energia cair
   entre os dois passos, o arquivo aparece em dois lugares (o `fsck`
   conserta), em vez de sumir;
4. se for um diretório que mudou de pai, reescreve o `..` dele (o cluster do
   novo pai, ou 0 se for a raiz). O `fsck.fat` acusa `..` errado, e os
   testes conferem isso.

A VFS recusa mover entre discos (`-EXDEV`), mover a raiz (`-EPERM`) e mover
um diretório para dentro de si mesmo (`mv A A/B/A`, `-EINVARG`), comparando
os caminhos normalizados.

### Arquivos abertos

O volume guarda a lista de `struct fat_file` abertas. Com ela:

- `unlink` de um arquivo ou diretório aberto devolve `-EBUSY`. Liberar os
  clusters enquanto outro processo lê faria ele ler dados de outro arquivo;
- `rename` atualiza a posição da entrada nos arquivos abertos, então quem
  continuar escrevendo grava o tamanho na entrada nova.

Ainda não há coordenação entre dois `open` do **mesmo** arquivo para escrita:
cada um tem a sua cópia do tamanho e do primeiro cluster.

## 6.5 Nomes: 8.3 e nomes longos (VFAT)

Todo arquivo tem uma entrada **8.3**. Quando o nome cabe nela, só ela é
gravada:

- `NOTA.TXT` vira `NOTA    TXT`;
- `nota.txt` vira `NOTA    TXT` com as flags NT `0x18` (minúsculas). É assim
  que o Windows e o Linux guardam nomes minúsculos sem nome longo.

Quando não cabe (mais de 8+3 caracteres, espaços, vários pontos, caixa
misturada como `Notas.txt`, acentos), o driver grava **entradas LFN** logo
antes da entrada 8.3, cada uma com 13 caracteres UTF-16:

```
índice  entrada                          conteúdo
  10    LFN ordem 2 | 0x40 (a última)    "o.txt" + 0x0000 + 0xFFFF...
  11    LFN ordem 1                      "Relatorio Fin"
  12    8.3  RELATO~1 TXT  cluster=9     o arquivo de verdade
```

- A entrada 8.3 recebe um **apelido** gerado no estilo do Windows: 6 letras
  do nome, `~N` e a extensão (`RELATO~1.TXT`). `N` sobe até não colidir no
  diretório (`DOCUME~1`, `DOCUME~2`...).
- Cada LFN guarda um **checksum** do nome 8.3. Na leitura, uma sequência só
  vale se as ordens descerem certinho até 1 e o checksum bater. Se um
  sistema antigo renomeou só a 8.3, o nome longo órfão é ignorado.
- As entradas precisam ficar **contíguas**: `fat_dir_add_run` procura um
  trecho livre do tamanho certo e, num subdiretório, aumenta o diretório se
  preciso. A raiz tem tamanho fixo.
- Apagar e renomear tratam o trecho inteiro (`first_index` até a 8.3).

A busca aceita o nome longo **ou** o apelido, sem diferenciar maiúsculas
(`cat "lista de compras.txt"` acha `Lista de Compras.txt`). Os nomes são
**UTF-8** dentro do PeachOS (ABI v1) e UTF-16 no disco. Regras de nome (as do
Windows): até 255 caracteres, sem `" * / : < > ? \ |` nem caracteres de
controle, sem terminar em ponto ou espaço. O caminho inteiro tem limite de
256 bytes.

A tela VGA usa a fonte CP437, não UTF-8: letras acentuadas aparecem trocadas
na tela, mas corretas no disco e na serial.

## 6.6 Disco e cache (`src/disk/disk.c`)

- **ATA PIO**: as mesmas portas do bootloader, agora com esperas corretas e
  verificação de erro (`ERR`/`DF`) em cada fase. Na escrita, espera DRQ
  **antes** de cada setor e BSY=0 **depois do último**, seguido de
  `CACHE FLUSH`.

  > **Bug F12 (original):** depois do último setor, a escrita esperava DRQ,
  > que nunca mais acende, e esgotava 100.000 leituras de porta. Veja a
  > [saga](../bugs/saga-do-mkdir.md#5-bug-3-disk_write_sector-e-o-drq-que-nunca-vem).

- **Cache**: os últimos 128 setores (64 KiB) ficam em memória, com descarte do
  menos usado (LRU). O FAT relê muito a FAT e o diretório atual, e a maior
  parte desses acessos para de ir ao disco. É **write-through**: toda escrita
  vai direto ao disco, então nunca há dados "sujos" para perder num
  desligamento.

## 6.7 Explorando a imagem

Dentro de `./peach shell`:

```sh
mdir -i build/os.img ::/            # lista a raiz (mtools)
mtype -i build/os.img ::/DOCS/hello.txt
fsck.fat -n build/os.img            # confere a consistência
xxd -s 0x8fc00 -l 96 build/os.img   # as 3 primeiras entradas da raiz
xxd -s 0x80000 -l 32 build/os.img   # o começo da FAT #1
```

Depois de usar o sistema (`./peach run`), o que você criou fica gravado em
`build/os.img`. O próximo `./peach build` recria a imagem do zero.
