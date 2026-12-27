/*
 * Testes do driver FAT16 + VFS sobre imagens criadas pelo mkfs.fat.
 *
 * Depois das operações, a imagem é salva e verificada por ferramentas
 * independentes: fsck.fat (consistência das estruturas) e mtools (o que o
 * nosso driver gravou é lido corretamente por outra implementação).
 * O kernel roda sobre o heap real (heap.c) sob AddressSanitizer.
 */

#include "tests/unit/test.h"
#include "tests/unit/stubs.h"
#include "fs/file.h"
#include "disk/disk.h"
#include "status.h"
#include "lib/string.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static char workdir[] = "/tmp/peachos-fat-XXXXXX";
static char image_path[256];

static int sh(const char* fmt, const char* arg)
{
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), fmt, arg, arg);
    return system(cmd);
}

/* Imagem nova: FAT16, 32 MiB, clusters de 2 KiB, raiz com 64 entradas. */
static void make_image(void)
{
    snprintf(image_path, sizeof(image_path), "%s/disk.img", workdir);
    unlink(image_path);
    if (sh("mkfs.fat -C -F 16 -s 4 -r 64 -n TESTE -i 12345678 %s 32768 >/dev/null", image_path) != 0)
    {
        fprintf(stderr, "mkfs.fat falhou\n");
        exit(1);
    }

    /* Conteúdo criado por OUTRA implementação (mtools), incluindo um nome
     * longo (gera entradas LFN) e um arquivo que atravessa vários clusters. */
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
             "cd %s && printf 'Ola do PeachOS!\\n' > hello.txt && "
             "awk 'BEGIN{for(i=0;i<10000;i++) printf \"%%c\", 65 + i %% 26}' > big.bin && "
             "printf 'longo' > 'Nome Comprido.txt' && "
             "export MTOOLS_SKIP_CHECK=1 && mmd -i disk.img ::/DOCS && "
             "mcopy -i disk.img hello.txt ::/hello.txt && mcopy -i disk.img big.bin ::/DOCS/BIG.BIN && "
             "mcopy -i disk.img 'Nome Comprido.txt' ::/", workdir);
    if (system(cmd) != 0)
    {
        fprintf(stderr, "mtools falhou\n");
        exit(1);
    }

    test_heap_reset();
    if (disk_mock_load(image_path) != 0 || disk_mock_mount() != 0)
    {
        fprintf(stderr, "não montou a imagem\n");
        exit(1);
    }
}

/* Apaga só o que este teste criou e depois o diretório (vazio). */
static void cleanup(void)
{
    const char* files[] = { "disk.img", "hello.txt", "big.bin", "Nome Comprido.txt" };
    char path[512];
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++)
    {
        snprintf(path, sizeof(path), "%s/%s", workdir, files[i]);
        unlink(path);
    }
    rmdir(workdir);
}

static int fsck_ok(void)
{
    disk_mock_save(image_path);
    return sh("fsck.fat -n %s >/dev/null 2>&1", image_path) == 0;
}

static int read_all(const char* path, char* buf, int max)
{
    int fd = vfs_open(path, "r");
    if (fd < 0)
    {
        return fd;
    }
    int n = vfs_read(fd, buf, (uint32_t)max);
    vfs_close(fd);
    return n;
}

static int write_all(const char* path, const char* mode, const void* data, uint32_t size)
{
    int fd = vfs_open(path, mode);
    if (fd < 0)
    {
        return fd;
    }
    int n = vfs_write(fd, data, size);
    vfs_close(fd);
    return n;
}

TEST(reads_file_from_mtools)
{
    char buf[64] = { 0 };
    CHECK_EQ(read_all("0:/hello.txt", buf, sizeof(buf)), 16);
    CHECK_STR(buf, "Ola do PeachOS!\n");
    CHECK_EQ(read_all("0:/HELLO.TXT", buf, sizeof(buf)), 16);   /* sem diferenciar caixa */
}

/* F06/F07: leitura atravessando clusters, em pedaços desalinhados. */
TEST(reads_across_clusters)
{
    static char expected[10000];
    for (int i = 0; i < 10000; i++)
    {
        expected[i] = (char)('A' + i % 26);
    }

    const int chunks[] = { 1, 7, 512, 2047, 2048, 4096, 10000 };
    for (size_t c = 0; c < sizeof(chunks) / sizeof(chunks[0]); c++)
    {
        int fd = vfs_open("0:/DOCS/BIG.BIN", "r");
        CHECK(fd > 0);
        static char got[10000];
        int total = 0, n;
        while ((n = vfs_read(fd, got + total, (uint32_t)chunks[c])) > 0)
        {
            total += n;
        }
        CHECK_EQ(n, 0);                     /* fim do arquivo, sem erro */
        CHECK_EQ(total, 10000);
        CHECK(memcmp(got, expected, 10000) == 0);
        vfs_close(fd);
    }
}

TEST(seek_and_stat)
{
    int fd = vfs_open("0:/DOCS/BIG.BIN", "r");
    struct peachos_stat st;
    CHECK_EQ(vfs_stat(fd, &st), 0);
    CHECK_EQ(st.size, 10000);
    CHECK(!(st.flags & PEACHOS_STAT_DIRECTORY));

    char c;
    CHECK_EQ(vfs_seek(fd, 2049, SEEK_SET), 2049);
    CHECK_EQ(vfs_read(fd, &c, 1), 1);
    CHECK_EQ(c, 'A' + 2049 % 26);
    CHECK_EQ(vfs_seek(fd, -1, SEEK_END), 9999);
    CHECK_EQ(vfs_read(fd, &c, 1), 1);
    CHECK_EQ(c, 'A' + 9999 % 26);
    CHECK_EQ(vfs_seek(fd, 1, SEEK_CUR), -ESEEK);
    vfs_close(fd);

    CHECK_EQ(vfs_stat_path("0:/DOCS", &st), 0);
    CHECK(st.flags & PEACHOS_STAT_DIRECTORY);
}

/* F09: LFN e rótulo de volume não aparecem; nomes curtos sim. */
TEST(readdir_skips_lfn_and_label)
{
    int fd = vfs_open("0:/", "r");
    CHECK(fd > 0);
    struct peachos_dirent e;
    char names[256] = "";
    while (vfs_readdir(fd, &e) == 1)
    {
        strcat(names, e.name);
        strcat(names, "|");
    }
    vfs_close(fd);
    CHECK(strstr(names, "DOCS|") != NULL);
    CHECK(strstr(names, "hello.txt|") != NULL);   /* minúsculas via flags NT */
    CHECK(strstr(names, "Nome Comprido.txt|") != NULL); /* nome longo gravado pelo mtools */
    char buf[8] = { 0 };
    CHECK_EQ(read_all("0:/NOMECO~1.TXT", buf, sizeof(buf)), 5);   /* o apelido 8.3 também abre */
    CHECK_EQ(read_all("0:/nome comprido.TXT", buf, sizeof(buf)), 5); /* sem diferenciar caixa */
    CHECK(strstr(names, "TESTE") == NULL);        /* rótulo do volume */
}

TEST(errors)
{
    char buf[4];
    CHECK_EQ(vfs_open("0:/nao/existe", "r"), -ENOENT);
    CHECK_EQ(vfs_open("0:/hello.txt/x", "r"), -ENOTDIR);
    CHECK_EQ(vfs_open("0:/DOCS", "w"), -EISDIR);
    CHECK_EQ(vfs_open("0:/x", "rw"), -EINVARG);
    CHECK_EQ(vfs_open("9:/x", "r"), -ENODEV);
    CHECK_EQ(vfs_open("0:/dois:pontos.txt", "w"), -EBADPATH);   /* caractere proibido */
    CHECK_EQ(vfs_open("0:/termina-em-ponto.", "w"), -EBADPATH);
    CHECK_EQ(vfs_open("0:/termina-em-espaco ", "w"), -EBADPATH);
    CHECK_EQ(vfs_read(9999, buf, 1), -EBADF);
    int fd = vfs_open("0:/DOCS", "r");
    CHECK_EQ(vfs_read(fd, buf, 1), -EISDIR);
    vfs_close(fd);
    CHECK_EQ(vfs_mkdir("0:/"), -EEXIST);
    CHECK_EQ(vfs_unlink("0:/"), -EPERM);
}

/* F01/F08: o mkdir original corrompia o fat_private e gravava "." e ".."
 * errados. Aqui: raiz e subpastas, duplicados, e o fsck no final. */
TEST(mkdir_everywhere)
{
    CHECK_EQ(vfs_mkdir("0:/NOVA"), 0);
    CHECK_EQ(vfs_mkdir("0:/NOVA"), -EEXIST);
    CHECK_EQ(vfs_mkdir("0:/nova"), -EEXIST);
    CHECK_EQ(vfs_mkdir("0:/NOVA/sub"), 0);
    CHECK_EQ(vfs_mkdir("0:/NOVA/sub/mais"), 0);
    CHECK_EQ(vfs_mkdir("0:/naoexiste/x"), -ENOENT);
    CHECK_EQ(vfs_mkdir("0:/hello.txt/x"), -ENOTDIR);

    /* O sistema continua funcionando depois do mkdir (o original não). */
    char buf[64] = { 0 };
    CHECK_EQ(read_all("0:/hello.txt", buf, sizeof(buf)), 16);

    struct peachos_stat st;
    CHECK_EQ(vfs_stat_path("0:/NOVA/sub/mais", &st), 0);
    CHECK(st.flags & PEACHOS_STAT_DIRECTORY);
    CHECK(fsck_ok());
}

TEST(write_append_truncate)
{
    static char data[5000];
    for (int i = 0; i < 5000; i++)
    {
        data[i] = (char)('a' + i % 23);
    }

    CHECK_EQ(write_all("0:/NOVA/a.txt", "w", data, 5000), 5000);   /* 3 clusters */
    static char got[6000];
    CHECK_EQ(read_all("0:/NOVA/a.txt", got, sizeof(got)), 5000);
    CHECK(memcmp(got, data, 5000) == 0);

    CHECK_EQ(write_all("0:/NOVA/a.txt", "a", "FIM", 3), 3);
    CHECK_EQ(read_all("0:/NOVA/a.txt", got, sizeof(got)), 5003);
    CHECK(memcmp(got + 5000, "FIM", 3) == 0);

    CHECK_EQ(write_all("0:/NOVA/a.txt", "w", "curto", 5), 5);       /* trunca */
    CHECK_EQ(read_all("0:/NOVA/a.txt", got, sizeof(got)), 5);

    /* escrita no meio, sobrescrevendo */
    int fd = vfs_open("0:/NOVA/a.txt", "a");
    CHECK_EQ(vfs_seek(fd, 1, SEEK_SET), 1);
    CHECK_EQ(vfs_write(fd, "UR", 2), 2);
    vfs_close(fd);
    CHECK_EQ(read_all("0:/NOVA/a.txt", got, sizeof(got)), 5);
    CHECK(memcmp(got, "cURto", 5) == 0);

    CHECK_EQ(write_all("0:/vazio.txt", "w", "", 0), 0);
    CHECK_EQ(read_all("0:/vazio.txt", got, sizeof(got)), 0);
    CHECK(fsck_ok());
}

/* Um subdiretório cresce além de um cluster (64 entradas de 32 bytes). */
TEST(directory_grows)
{
    CHECK_EQ(vfs_mkdir("0:/MUITOS"), 0);
    char path[64];
    for (int i = 0; i < 100; i++)
    {
        snprintf(path, sizeof(path), "0:/MUITOS/F%d.TXT", i);
        CHECK_EQ(write_all(path, "w", path, (uint32_t)strlen(path)), (int)strlen(path));
    }

    int fd = vfs_open("0:/MUITOS", "r");
    struct peachos_dirent e;
    int count = 0;
    while (vfs_readdir(fd, &e) == 1)
    {
        count++;
    }
    vfs_close(fd);
    CHECK_EQ(count, 102);   /* 100 arquivos + "." e ".." */

    char buf[64] = { 0 };
    CHECK_EQ(read_all("0:/MUITOS/F99.TXT", buf, sizeof(buf)), 17);
    CHECK_STR(buf, "0:/MUITOS/F99.TXT");
    CHECK(fsck_ok());
}

/* rename: mesmo diretório, só caixa, outro diretório, diretório com
 * conteúdo (o fsck confere o ".."), para a raiz, erros e arquivo aberto. */
TEST(rename_files_and_dirs)
{
    char buf[32] = { 0 };
    CHECK_EQ(vfs_mkdir("0:/MV"), 0);
    CHECK_EQ(vfs_mkdir("0:/MV/DEST"), 0);
    CHECK_EQ(vfs_mkdir("0:/MV/PASTA"), 0);
    CHECK_EQ(write_all("0:/MV/PASTA/dentro.txt", "w", "conteudo", 8), 8);
    CHECK_EQ(write_all("0:/MV/a.txt", "w", "abc", 3), 3);

    CHECK_EQ(vfs_rename("0:/MV/a.txt", "0:/MV/b.txt"), 0);
    CHECK_EQ(vfs_open("0:/MV/a.txt", "r"), -ENOENT);
    CHECK_EQ(read_all("0:/MV/b.txt", buf, sizeof(buf)), 3);
    CHECK_EQ(vfs_rename("0:/MV/b.txt", "0:/MV/B.TXT"), 0);          /* só a caixa */
    CHECK_EQ(vfs_rename("0:/MV/B.TXT", "0:/MV/DEST/c.txt"), 0);     /* outro diretório */
    CHECK_EQ(vfs_open("0:/MV/B.TXT", "r"), -ENOENT);
    CHECK_EQ(read_all("0:/MV/DEST/c.txt", buf, sizeof(buf)), 3);

    CHECK_EQ(vfs_rename("0:/MV/PASTA", "0:/MV/DEST/PASTA2"), 0);    /* diretório com conteúdo */
    CHECK_EQ(read_all("0:/MV/DEST/PASTA2/dentro.txt", buf, sizeof(buf)), 8);
    CHECK(fsck_ok());                                                /* ".." aponta para DEST */
    CHECK_EQ(vfs_rename("0:/MV/DEST/PASTA2", "0:/PASTA3"), 0);      /* para a raiz: ".." = 0 */
    CHECK(fsck_ok());

    CHECK_EQ(vfs_rename("0:/PASTA3", "0:/PASTA3/X"), -EINVARG);     /* dentro de si mesmo */
    CHECK_EQ(vfs_rename("0:/nada", "0:/x"), -ENOENT);
    CHECK_EQ(vfs_rename("0:/MV/DEST/c.txt", "0:/MV/DEST"), -EEXIST);
    CHECK_EQ(vfs_rename("0:/", "0:/x"), -EPERM);
    CHECK_EQ(vfs_rename("0:/MV/DEST/c.txt", "1:/x"), -ENODEV);
    CHECK_EQ(vfs_rename("0:/MV/DEST/c.txt", "0:/MV/a*b.txt"), -EBADPATH);

    /* Arquivo aberto: rm recusa; rename mantém a escrita no lugar certo. */
    int fd = vfs_open("0:/MV/DEST/c.txt", "a");
    CHECK(fd > 0);
    CHECK_EQ(vfs_unlink("0:/MV/DEST/c.txt"), -EBUSY);
    CHECK_EQ(vfs_rename("0:/MV/DEST/c.txt", "0:/MV/d.txt"), 0);
    CHECK_EQ(vfs_write(fd, "def", 3), 3);
    vfs_close(fd);
    memset(buf, 0, sizeof(buf));
    CHECK_EQ(read_all("0:/MV/d.txt", buf, sizeof(buf)), 6);
    CHECK_STR(buf, "abcdef");
    CHECK_EQ(vfs_unlink("0:/MV/d.txt"), 0);                         /* fechado: pode */

    disk_mock_save(image_path);
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "MTOOLS_SKIP_CHECK=1 mtype -i %s ::/PASTA3/dentro.txt | grep -qx conteudo", image_path);
    CHECK(system(cmd) == 0);
    CHECK(fsck_ok());
}

/* Nomes longos (VFAT): criar, ler, procurar, renomear e apagar. */
TEST(long_names)
{
    char buf[64];
    CHECK_EQ(vfs_mkdir("0:/Pasta Com Nome Longo"), 0);
    CHECK_EQ(vfs_mkdir("0:/pasta com nome longo"), -EEXIST);         /* sem diferenciar caixa */

    const char* names[] = {
        "Relatorio Final.txt",          /* espaço e caixa mista            */
        "dados.json",                   /* extensão de 4 letras            */
        "Notas.txt",                    /* caixa mista que cabia em 8.3    */
        "exatamente13c",                /* 13 caracteres: 1 LFN cheia      */
        "catorze-chars",                /* 13 também, com hífen            */
        "quatorze chars",               /* 14: 2 entradas LFN              */
        "Relatório ção.txt",            /* UTF-8 (2 bytes por acento)      */
        "pacote-1.0.0-1.pkg",           /* vários pontos                   */
    };
    char path[PEACHOS_MAX_PATH];
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        snprintf(path, sizeof(path), "0:/Pasta Com Nome Longo/%s", names[i]);
        CHECK_EQ(write_all(path, "w", names[i], (uint32_t)strlen(names[i])), (int)strlen(names[i]));
    }

    /* readdir devolve exatamente os nomes gravados */
    int fd = vfs_open("0:/PASTA COM NOME LONGO", "r");
    CHECK(fd > 0);
    struct peachos_dirent e;
    int found = 0;
    while (vfs_readdir(fd, &e) == 1)
    {
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        {
            found += strcmp(e.name, names[i]) == 0;
        }
    }
    vfs_close(fd);
    CHECK_EQ(found, (int)(sizeof(names) / sizeof(names[0])));

    /* conteúdo de volta, inclusive procurando com outra caixa */
    memset(buf, 0, sizeof(buf));
    CHECK_EQ(read_all("0:/pasta com nome longo/RELATORIO FINAL.TXT", buf, sizeof(buf)), 19);
    CHECK_STR(buf, "Relatorio Final.txt");

    /* apelidos 8.3 únicos para nomes parecidos */
    CHECK_EQ(write_all("0:/Pasta Com Nome Longo/Documento A.txt", "w", "A", 1), 1);
    CHECK_EQ(write_all("0:/Pasta Com Nome Longo/Documento B.txt", "w", "B", 1), 1);
    memset(buf, 0, sizeof(buf));
    CHECK_EQ(read_all("0:/Pasta Com Nome Longo/DOCUME~2.TXT", buf, sizeof(buf)), 1);
    CHECK_STR(buf, "B");

    /* 200 caracteres = 16 entradas LFN; o caminho inteiro tem limite de 256 */
    char longest[300];
    strcpy(longest, "0:/");
    memset(longest + 3, 'n', 200);
    longest[3 + 200] = '\0';
    CHECK_EQ(vfs_mkdir(longest), 0);
    struct peachos_stat st;
    CHECK_EQ(vfs_stat_path(longest, &st), 0);
    CHECK_EQ(vfs_unlink(longest), 0);
    memset(longest + 3, 'n', 260);
    longest[3 + 260] = '\0';
    CHECK_EQ(vfs_mkdir(longest), -EBADPATH);           /* passa do limite de caminho */

    /* renomear: só a caixa, para nome longo, e entre diretórios */
    CHECK_EQ(write_all("0:/Pasta Com Nome Longo/notas2.txt", "w", "n", 1), 1);
    CHECK_EQ(vfs_rename("0:/Pasta Com Nome Longo/notas2.txt", "0:/Pasta Com Nome Longo/Notas2.txt"), 0);
    CHECK_EQ(vfs_rename("0:/Pasta Com Nome Longo/Notas2.txt", "0:/Um nome bem mais comprido.txt"), 0);
    CHECK_EQ(read_all("0:/um nome bem mais comprido.txt", buf, sizeof(buf)), 1);
    fd = vfs_open("0:/Pasta Com Nome Longo", "r");
    int notas2 = 0;
    while (vfs_readdir(fd, &e) == 1)
    {
        notas2 += istrcmp(e.name, "notas2.txt") == 0;
    }
    vfs_close(fd);
    CHECK_EQ(notas2, 0);
    CHECK(fsck_ok());

    /* mtools lê os nomes longos que NÓS gravamos */
    disk_mock_save(image_path);
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "MTOOLS_SKIP_CHECK=1 mtype -i %s '::/Pasta Com Nome Longo/Relatorio Final.txt' "
             "| grep -qx 'Relatorio Final.txt'", image_path);
    CHECK(system(cmd) == 0);

    /* apagar tudo: as entradas LFN somem junto (o fsck reclamaria de órfãs) */
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        snprintf(path, sizeof(path), "0:/Pasta Com Nome Longo/%s", names[i]);
        CHECK_EQ(vfs_unlink(path), 0);
    }
    CHECK_EQ(vfs_unlink("0:/Pasta Com Nome Longo/Documento A.txt"), 0);
    CHECK_EQ(vfs_unlink("0:/Pasta Com Nome Longo/Documento B.txt"), 0);
    CHECK_EQ(vfs_unlink("0:/Pasta Com Nome Longo"), 0);
    CHECK_EQ(vfs_unlink("0:/Um nome bem mais comprido.txt"), 0);
    CHECK(fsck_ok());
}

/* Muitos nomes longos: as sequências LFN atravessam o limite entre
 * clusters do diretório (64 entradas por cluster). */
TEST(long_names_fill_directory)
{
    CHECK_EQ(vfs_mkdir("0:/MUITOSLONGOS"), 0);
    char path[96];
    for (int i = 0; i < 60; i++)
    {
        snprintf(path, sizeof(path), "0:/MUITOSLONGOS/arquivo de numero %03d.txt", i);
        CHECK_EQ(write_all(path, "w", "z", 1), 1);
    }
    int fd = vfs_open("0:/MUITOSLONGOS", "r");
    struct peachos_dirent e;
    int count = 0;
    while (vfs_readdir(fd, &e) == 1)
    {
        count += strncmp(e.name, "arquivo de numero ", 18) == 0;
    }
    vfs_close(fd);
    CHECK_EQ(count, 60);
    char buf[4] = { 0 };
    CHECK_EQ(read_all("0:/MUITOSLONGOS/arquivo de numero 059.txt", buf, sizeof(buf)), 1);
    CHECK(fsck_ok());
}

TEST(root_full)
{
    /* A raiz desta imagem tem 64 entradas fixas. */
    char path[32];
    int res = 0;
    for (int i = 0; i < 80 && res >= 0; i++)
    {
        snprintf(path, sizeof(path), "0:/R%d", i);
        res = vfs_mkdir(path);
    }
    CHECK_EQ(res, -ENOSPC);
    CHECK(fsck_ok());
}

TEST(unlink_files_and_dirs)
{
    CHECK_EQ(vfs_unlink("0:/NOVA"), -ENOTEMPTY);
    CHECK_EQ(vfs_unlink("0:/NOVA/a.txt"), 0);
    CHECK_EQ(vfs_open("0:/NOVA/a.txt", "r"), -ENOENT);
    CHECK_EQ(vfs_unlink("0:/NOVA/sub/mais"), 0);
    CHECK_EQ(vfs_unlink("0:/NOVA/sub"), 0);
    CHECK_EQ(vfs_unlink("0:/NOVA"), 0);
    CHECK_EQ(vfs_unlink("0:/NOVA"), -ENOENT);
    /* arquivo com nome longo: as entradas LFN também são apagadas */
    CHECK_EQ(vfs_unlink("0:/Nome Comprido.txt"), 0);   /* as entradas LFN somem junto */
    CHECK(fsck_ok());
}

/* Confere, com o mtools, o que o NOSSO driver gravou. */
TEST(cross_check_with_mtools)
{
    CHECK_EQ(vfs_mkdir("0:/FIM"), 0);
    CHECK_EQ(write_all("0:/FIM/nota.txt", "w", "gravado pelo PeachOS\n", 21), 21);
    disk_mock_save(image_path);

    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "MTOOLS_SKIP_CHECK=1 mtype -i %s ::/FIM/nota.txt | grep -qx 'gravado pelo PeachOS'",
             image_path);
    CHECK(system(cmd) == 0);
    snprintf(cmd, sizeof(cmd),
             "MTOOLS_SKIP_CHECK=1 mdir -b -i %s ::/FIM | grep -qx '::/FIM/nota.txt'", image_path);
    CHECK(system(cmd) == 0);   /* o Linux/mtools mostram em minúsculas (flags NT) */
    CHECK(fsck_ok());
}

/* Nenhum descritor nem bloco do heap esquecido depois de tudo. */
TEST(no_leaks)
{
    CHECK_EQ(vfs_open_count(), 0);
}

/* O rótulo do volume vai para o disco, e um volume que diz ter mais setores
 * que o disco (imagem truncada, BPB corrompido) não é montado: o driver
 * leria e gravaria fora do disco. */
TEST(label_and_volume_bigger_than_disk)
{
    CHECK_STR(disk_get(0)->label, "TESTE");
    stub_kprintf_last[0] = '\0';
    size_t before = test_heap_used_blocks();
    CHECK_EQ(disk_mock_mount_sectors(32768), -1);   /* a imagem tem 65536 */
    CHECK(strstr(stub_kprintf_last, "o volume diz ter 65536 setores, mas o disco tem 32768") != NULL);
    CHECK_EQ(test_heap_used_blocks(), before);       /* a recusa não vaza o fat_private */
}

int main(void)
{
    if (!mkdtemp(workdir))
    {
        perror("mkdtemp");
        return 1;
    }
    fs_init();
    make_image();
    size_t baseline = test_heap_used_blocks();   /* o fat_private do volume */

    RUN(reads_file_from_mtools);
    RUN(reads_across_clusters);
    RUN(seek_and_stat);
    RUN(readdir_skips_lfn_and_label);
    RUN(errors);
    RUN(mkdir_everywhere);
    RUN(write_append_truncate);
    RUN(directory_grows);
    RUN(rename_files_and_dirs);
    RUN(long_names);
    RUN(long_names_fill_directory);
    RUN(root_full);
    RUN(unlink_files_and_dirs);
    RUN(cross_check_with_mtools);
    RUN(no_leaks);
    RUN(label_and_volume_bigger_than_disk);
    CHECK_EQ(test_heap_used_blocks(), baseline);

    disk_mock_unload();
    cleanup();
    return test_summary("fat16");
}
