/* Testes da validação de ELF (src/loader/formats/elfloader.c) — bug P06. */

#include "tests/unit/test.h"
#include "loader/formats/elfloader.h"
#include "fs/file.h"
#include "status.h"
#include <stddef.h>

/* elfloader.c também tem elf_load, que usa a VFS; aqui ela não é exercitada. */
int vfs_open(const char* path, const char* mode) { return -EIO; }
int vfs_stat(int fd, struct peachos_stat* stat) { return -EIO; }
int vfs_read(int fd, void* buf, uint32_t size) { return -EIO; }
int vfs_close(int fd) { return 0; }

struct image
{
    struct elf_header h;
    struct elf32_phdr p[2];
    unsigned char code[64];
};

/* ELF mínimo válido: um segmento de código em 0x400000 com a entrada nele. */
static struct image valid(void)
{
    struct image img;
    memset(&img, 0, sizeof(img));
    memcpy(img.h.e_ident, "\x7f" "ELF", 4);
    img.h.e_ident[EI_CLASS] = ELFCLASS32;
    img.h.e_ident[EI_DATA] = ELFDATA2LSB;
    img.h.e_type = ET_EXEC;
    img.h.e_machine = EM_386;
    img.h.e_entry = 0x400000;
    img.h.e_phoff = offsetof(struct image, p);
    img.h.e_phentsize = sizeof(struct elf32_phdr);
    img.h.e_phnum = 1;
    img.p[0].p_type = PT_LOAD;
    img.p[0].p_offset = offsetof(struct image, code);
    img.p[0].p_vaddr = 0x400000;
    img.p[0].p_filesz = sizeof(img.code);
    img.p[0].p_memsz = 0x2000;              /* .bss além do que está no arquivo */
    img.p[0].p_flags = PF_R | PF_X;
    return img;
}

#define REJECT(...)                                                \
    do                                                             \
    {                                                              \
        struct image img = valid();                                \
        __VA_ARGS__;                                               \
        CHECK_EQ(elf_validate(&img, sizeof(img)), -EINFORMAT);     \
    } while (0)

TEST(accepts_valid)
{
    struct image img = valid();
    CHECK_EQ(elf_validate(&img, sizeof(img)), 0);

    img.h.e_phnum = 2;                       /* segundo segmento, em outra página */
    img.p[1] = img.p[0];
    img.p[1].p_vaddr = 0x402000;
    img.p[1].p_flags = PF_R | PF_W;
    CHECK_EQ(elf_validate(&img, sizeof(img)), 0);
}

TEST(rejects_bad_header)
{
    REJECT(img.h.e_ident[0] = 0);
    REJECT(img.h.e_ident[EI_CLASS] = ELFCLASS64);
    REJECT(img.h.e_ident[EI_DATA] = ELFDATA2MSB);
    REJECT(img.h.e_type = ET_DYN);
    REJECT(img.h.e_machine = 62);           /* x86-64 */
    REJECT(img.h.e_phoff = 0);
    REJECT(img.h.e_phnum = 0);
    REJECT(img.h.e_phentsize = 16);
    CHECK_EQ(elf_validate("\x7f" "ELF", 4), -EINFORMAT);   /* menor que o cabeçalho */
}

TEST(rejects_out_of_file)
{
    REJECT(img.h.e_phoff = sizeof(struct image));             /* phdrs além do fim */
    REJECT(img.h.e_phnum = 100);
    REJECT(img.p[0].p_offset = sizeof(struct image) - 4);     /* dados além do fim */
    REJECT(img.p[0].p_offset = 0xFFFFFFF0);                   /* a soma estoura 32 bits */
    REJECT(img.p[0].p_filesz = img.p[0].p_memsz + 1);
}

TEST(rejects_bad_addresses)
{
    REJECT(img.p[0].p_vaddr = 0x1000);                        /* abaixo da área de usuário */
    REJECT(img.p[0].p_vaddr = 0x00FFF000);                    /* invade o heap do kernel */
    REJECT(img.h.e_entry = 0x500000);                         /* entrada fora dos segmentos */
    REJECT(img.h.e_phnum = 2, img.p[1] = img.p[0],            /* dois segmentos na mesma página */
           img.p[1].p_vaddr = 0x401000);
}

int main(void)
{
    RUN(accepts_valid);
    RUN(rejects_bad_header);
    RUN(rejects_out_of_file);
    RUN(rejects_bad_addresses);
    return test_summary("elf");
}
