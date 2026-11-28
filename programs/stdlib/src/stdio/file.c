/*
 * FILE* da libpeach: um buffer na frente de um descritor.
 *
 * Um FILE está em um de três estados: parado, LENDO (o buffer tem bytes já
 * lidos do disco que o programa ainda não consumiu) ou ESCREVENDO (o buffer
 * tem bytes que o programa escreveu e que ainda não foram para o disco).
 * Trocar de um para o outro (ou fazer seek) esvazia o buffer antes.
 */

#include "stdio/stdio.h"
#include "stdlib/stdlib.h"
#include "string/string.h"
#include "peachos.h"
#include "errno.h"

enum file_state
{
    STATE_IDLE,
    STATE_READING,
    STATE_WRITING,
};

#define FLAG_READ       0x01
#define FLAG_WRITE      0x02
#define FLAG_UNBUFFERED 0x04
#define FLAG_EOF        0x08
#define FLAG_ERROR      0x10
#define FLAG_STATIC     0x20   /* stdin/stdout/stderr: não são liberados */
#define FLAG_CONSOLE    0x40   /* lê do teclado em modo canônico */

struct peachos_file
{
    int fd;
    int flags;
    enum file_state state;
    size_t pos;                /* próximo byte a consumir (leitura) */
    size_t len;                /* bytes válidos (leitura) ou pendentes (escrita) */
    unsigned char buf[BUFSIZ];
};

static FILE std_files[3] = {
    { .fd = PEACHOS_STDIN,  .flags = FLAG_READ | FLAG_STATIC | FLAG_CONSOLE },
    { .fd = PEACHOS_STDOUT, .flags = FLAG_WRITE | FLAG_STATIC | FLAG_UNBUFFERED },
    { .fd = PEACHOS_STDERR, .flags = FLAG_WRITE | FLAG_STATIC | FLAG_UNBUFFERED },
};

FILE* stdin = &std_files[0];
FILE* stdout = &std_files[1];
FILE* stderr = &std_files[2];

static int parse_mode(const char* mode, char* kernel_mode)
{
    int flags = 0;
    switch (mode[0])
    {
    case 'r': flags = FLAG_READ;  break;
    case 'w': flags = FLAG_WRITE; break;
    case 'a': flags = FLAG_WRITE; break;
    default:  return -1;
    }
    for (const char* p = mode + 1; *p; p++)
    {
        if (*p != 'b')
        {
            return -1;   /* "+" (leitura e escrita) ainda não é suportado */
        }
    }
    kernel_mode[0] = mode[0];
    kernel_mode[1] = '\0';
    return flags;
}

FILE* fdopen(int fd, const char* mode)
{
    char kernel_mode[2];
    int flags = parse_mode(mode, kernel_mode);
    if (flags < 0)
    {
        errno = EINVARG;
        return NULL;
    }

    FILE* file = calloc(1, sizeof(FILE));
    if (!file)
    {
        errno = ENOMEM;
        return NULL;
    }
    file->fd = fd;
    file->flags = flags;
    file->state = STATE_IDLE;
    return file;
}

FILE* fopen(const char* path, const char* mode)
{
    char kernel_mode[2];
    if (parse_mode(mode, kernel_mode) < 0)
    {
        errno = EINVARG;
        return NULL;
    }

    int fd = open(path, kernel_mode);
    if (fd < 0)
    {
        errno = -fd;
        return NULL;
    }

    FILE* file = fdopen(fd, mode);
    if (!file)
    {
        close(fd);
    }
    return file;
}

/* Escreve o que está pendente no buffer. */
static int flush_writes(FILE* file)
{
    size_t done = 0;
    while (done < file->len)
    {
        int n = write(file->fd, file->buf + done, file->len - done);
        if (n <= 0)
        {
            file->flags |= FLAG_ERROR;
            errno = n < 0 ? -n : EIO;
            file->len = 0;
            return EOF;
        }
        done += (size_t)n;
    }
    file->len = 0;
    return 0;
}

/* Sai do modo leitura: devolve ao kernel a posição do que não foi consumido. */
static void drop_reads(FILE* file)
{
    if (file->state == STATE_READING && file->pos < file->len && !(file->flags & FLAG_CONSOLE))
    {
        lseek(file->fd, -(int)(file->len - file->pos), PEACHOS_SEEK_CUR);
    }
    file->pos = file->len = 0;
}

int fflush(FILE* file)
{
    if (!file)
    {
        return 0;
    }
    int res = 0;
    if (file->state == STATE_WRITING)
    {
        res = flush_writes(file);
    }
    else if (file->state == STATE_READING)
    {
        drop_reads(file);
    }
    file->state = STATE_IDLE;
    return res;
}

int fclose(FILE* file)
{
    int res = fflush(file);
    if (file->flags & FLAG_STATIC)
    {
        return res;
    }
    if (close(file->fd) < 0)
    {
        res = EOF;
    }
    free(file);
    return res;
}

/* Enche o buffer de leitura. Devolve a quantidade de bytes (0 = fim). */
static int fill(FILE* file)
{
    if (file->state == STATE_WRITING)
    {
        fflush(file);
    }
    file->state = STATE_READING;
    file->pos = 0;
    file->len = 0;

    int n;
    if (file->flags & FLAG_CONSOLE)
    {
        /* Modo canônico: uma linha com eco e edição, terminada por '\n'. */
        n = peachos_terminal_readline((char*)file->buf, BUFSIZ - 1, true);
        peachos_putchar('\n');
        file->buf[n++] = '\n';
    }
    else
    {
        n = read(file->fd, file->buf, BUFSIZ);
    }

    if (n < 0)
    {
        file->flags |= FLAG_ERROR;
        errno = -n;
        return 0;
    }
    if (n == 0)
    {
        file->flags |= FLAG_EOF;
    }
    file->len = (size_t)n;
    return n;
}

int fgetc(FILE* file)
{
    if (!(file->flags & FLAG_READ))
    {
        file->flags |= FLAG_ERROR;
        return EOF;
    }
    if ((file->state != STATE_READING || file->pos >= file->len) && fill(file) == 0)
    {
        return EOF;
    }
    return file->buf[file->pos++];
}

char* fgets(char* buf, int size, FILE* file)
{
    if (size <= 0)
    {
        return NULL;
    }
    int i = 0;
    while (i < size - 1)
    {
        int c = fgetc(file);
        if (c == EOF)
        {
            break;
        }
        buf[i++] = (char)c;
        if (c == '\n')
        {
            break;
        }
    }
    buf[i] = '\0';
    return i > 0 ? buf : NULL;
}

size_t fread(void* ptr, size_t size, size_t count, FILE* file)
{
    if (size == 0 || count == 0)
    {
        return 0;
    }
    unsigned char* out = ptr;
    size_t total = size * count;
    size_t done = 0;
    while (done < total)
    {
        if ((file->state != STATE_READING || file->pos >= file->len) && fill(file) == 0)
        {
            break;
        }
        size_t chunk = file->len - file->pos;
        if (chunk > total - done)
        {
            chunk = total - done;
        }
        memcpy(out + done, file->buf + file->pos, chunk);
        file->pos += chunk;
        done += chunk;
    }
    return done / size;
}

size_t fwrite(const void* ptr, size_t size, size_t count, FILE* file)
{
    if (!(file->flags & FLAG_WRITE))
    {
        file->flags |= FLAG_ERROR;
        return 0;
    }
    if (size == 0 || count == 0)
    {
        return 0;
    }
    size_t total = size * count;

    if (file->flags & FLAG_UNBUFFERED)
    {
        int n = write(file->fd, ptr, total);
        return n < 0 ? 0 : (size_t)n / size;
    }

    if (file->state == STATE_READING)
    {
        fflush(file);
    }
    file->state = STATE_WRITING;

    const unsigned char* in = ptr;
    size_t done = 0;
    while (done < total)
    {
        size_t space = BUFSIZ - file->len;
        size_t chunk = total - done < space ? total - done : space;
        memcpy(file->buf + file->len, in + done, chunk);
        file->len += chunk;
        done += chunk;
        if (file->len == BUFSIZ && flush_writes(file) == EOF)
        {
            return done / size;
        }
    }
    return total / size;
}

int fputc(int c, FILE* file)
{
    unsigned char byte = (unsigned char)c;
    return fwrite(&byte, 1, 1, file) == 1 ? byte : EOF;
}

int fputs(const char* str, FILE* file)
{
    size_t len = strlen(str);
    return fwrite(str, 1, len, file) == len ? 0 : EOF;
}

int vfprintf(FILE* file, const char* fmt, va_list ap)
{
    char small[256];
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(small, sizeof(small), fmt, copy);
    va_end(copy);

    if (n < (int)sizeof(small))
    {
        return fwrite(small, 1, (size_t)n, file) == (size_t)n ? n : EOF;
    }

    char* big = malloc((size_t)n + 1);
    if (!big)
    {
        return EOF;
    }
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    size_t written = fwrite(big, 1, (size_t)n, file);
    free(big);
    return written == (size_t)n ? n : EOF;
}

int fprintf(FILE* file, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(file, fmt, ap);
    va_end(ap);
    return n;
}

int fseek(FILE* file, long offset, int whence)
{
    if (fflush(file) == EOF)
    {
        return -1;
    }
    file->flags &= ~FLAG_EOF;
    int res = lseek(file->fd, (int)offset, whence);
    if (res < 0)
    {
        errno = -res;
        return -1;
    }
    return 0;
}

long ftell(FILE* file)
{
    int pos = lseek(file->fd, 0, PEACHOS_SEEK_CUR);
    if (pos < 0)
    {
        errno = -pos;
        return -1;
    }
    if (file->state == STATE_READING)
    {
        return pos - (long)(file->len - file->pos);
    }
    if (file->state == STATE_WRITING)
    {
        return pos + (long)file->len;
    }
    return pos;
}

void rewind(FILE* file)
{
    fseek(file, 0, PEACHOS_SEEK_SET);
    file->flags &= ~FLAG_ERROR;
}

int feof(FILE* file)
{
    return (file->flags & FLAG_EOF) != 0;
}

int ferror(FILE* file)
{
    return (file->flags & FLAG_ERROR) != 0;
}

int fileno(FILE* file)
{
    return file->fd;
}
