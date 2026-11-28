#ifndef PEACHOS_STDIO_H
#define PEACHOS_STDIO_H

/**
 * @file stdio.h
 * @brief Entrada e saída da libpeach.
 *
 * Duas camadas, como no Unix:
 *   - descritores (open/read/write em peachos.h): cada chamada é uma syscall;
 *   - FILE* (este arquivo): um buffer de 512 bytes na frente do descritor,
 *     então ler um arquivo caractere a caractere custa uma syscall a cada
 *     512 bytes, e não uma por caractere.
 *
 * stdout e stderr não têm buffer (a saída aparece na hora). stdin, quando é
 * o console, lê uma linha inteira com eco e Backspace ("modo canônico").
 */

#include <stdarg.h>
#include <stddef.h>
#include "lib/printf.h"

#define EOF    (-1)
#define BUFSIZ 512

typedef struct peachos_file FILE;

extern FILE* stdin;
extern FILE* stdout;
extern FILE* stderr;

/** Modos: "r", "w" (cria/trunca), "a" (fim). Um 'b' no modo é aceito e ignorado. */
FILE* fopen(const char* path, const char* mode);
/** FILE* para um descritor já aberto (o fclose fecha o descritor). */
FILE* fdopen(int fd, const char* mode);
int fclose(FILE* file);
int fflush(FILE* file);

int fgetc(FILE* file);
/** Lê até size-1 caracteres, parando depois de '\n'. NULL no fim/erro. */
char* fgets(char* buf, int size, FILE* file);
size_t fread(void* ptr, size_t size, size_t count, FILE* file);

int fputc(int c, FILE* file);
int fputs(const char* str, FILE* file);
size_t fwrite(const void* ptr, size_t size, size_t count, FILE* file);
int fprintf(FILE* file, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
int vfprintf(FILE* file, const char* fmt, va_list ap);

int fseek(FILE* file, long offset, int whence);
long ftell(FILE* file);
void rewind(FILE* file);
int feof(FILE* file);
int ferror(FILE* file);
int fileno(FILE* file);

#define getc(f)    fgetc(f)
#define putc(c, f) fputc((c), (f))

/* Saída direta (sem FILE): sempre em ordem com o que o kernel imprime. */
int putchar(int c);
int puts(const char* str);
int getchar(void);
int printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
int vprintf(const char* fmt, va_list ap);
/** printf para um descritor de arquivo (1 = tela, ou um arquivo aberto). */
int dprintf(int fd, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
int vdprintf(int fd, const char* fmt, va_list ap);

#endif
