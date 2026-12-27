#ifndef PEACHOS_TEST_STUBS_H
#define PEACHOS_TEST_STUBS_H

#include <stddef.h>
#include <stdint.h>

/* (Re)cria o heap do kernel numa área estática de 32 MiB. */
void test_heap_reset(void);
size_t test_heap_used_blocks(void);

/* Disco em memória (disk_mock.c) */
int disk_mock_load(const char* path);
int disk_mock_save(const char* path);
int disk_mock_mount(void);
/** Monta fingindo que o disco tem só @p sectors setores. */
int disk_mock_mount_sectors(uint32_t sectors);
void disk_mock_unload(void);

/* Última mensagem do kprintf (o kernel avisa algumas coisas no console). */
extern char stub_kprintf_last[512];

#endif
