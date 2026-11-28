/*
 * peachos_readline — leitura de linha com edição e histórico.
 *
 * Teclas: ← → (ou Ctrl+B/F) movem; Home/End (Ctrl+A/E); Backspace e Delete
 * apagam; Ctrl+U apaga até o começo e Ctrl+K até o fim; ↑ ↓ navegam no
 * histórico.
 *
 * O cursor do terminal fica sempre na posição `pos` do texto. Para redesenhar
 * a linha não é preciso saber qual é o prompt: volta `pos` colunas (ESC[nD),
 * reescreve o texto, apaga o resto da linha (ESC[K) e recua até o novo
 * `pos`. Os mesmos bytes funcionam na tela VGA (o kernel interpreta ANSI) e
 * no terminal do outro lado da serial.
 *
 * Limitação: linhas mais longas que a largura do terminal (80 colunas) não
 * são redesenhadas corretamente.
 */

#include "peachos.h"
#include "peachos/keys.h"
#include "lib/printf.h"
#include "lib/string.h"
#include "lib/ctype.h"

struct editor
{
    char* buf;
    int max;
    int len;
    int pos;
    char out[PEACHOS_LINE_MAX * 2 + 64];
    int out_len;
};

static void flush(struct editor* e)
{
    if (e->out_len)
    {
        write(PEACHOS_STDOUT, e->out, (size_t)e->out_len);
        e->out_len = 0;
    }
}

static void emit(struct editor* e, const char* text, int n)
{
    if (e->out_len + n > (int)sizeof(e->out))
    {
        flush(e);
    }
    memcpy(e->out + e->out_len, text, (size_t)n);
    e->out_len += n;
}

static void emit_move(struct editor* e, int n, char direction)
{
    if (n > 0)   /* ESC[0D significa "1" em vários terminais: nunca emitir 0 */
    {
        char seq[16];
        emit(e, seq, snprintf(seq, sizeof(seq), "\x1b[%d%c", n, direction));
    }
}

/* Redesenha a linha; o cursor estava em `old_pos`. */
static void refresh(struct editor* e, int old_pos)
{
    emit_move(e, old_pos, 'D');
    emit(e, e->buf, e->len);
    emit(e, "\x1b[K", 3);
    emit_move(e, e->len - e->pos, 'D');
    flush(e);
}

static void set_text(struct editor* e, const char* text)
{
    int old = e->pos;
    e->len = (int)strlcpy(e->buf, text, (size_t)e->max);
    if (e->len >= e->max)
    {
        e->len = e->max - 1;
    }
    e->pos = e->len;
    refresh(e, old);
}

static void insert(struct editor* e, char c)
{
    if (e->len >= e->max - 1)
    {
        return;
    }
    memmove(e->buf + e->pos + 1, e->buf + e->pos, (size_t)(e->len - e->pos));
    e->buf[e->pos] = c;
    e->len++;
    e->pos++;
    if (e->pos == e->len)
    {
        emit(e, &c, 1);   /* digitando no fim: só ecoa */
        flush(e);
    }
    else
    {
        refresh(e, e->pos - 1);
    }
}

static void delete_at(struct editor* e, int at)
{
    if (at < 0 || at >= e->len)
    {
        return;
    }
    int old = e->pos;
    memmove(e->buf + at, e->buf + at + 1, (size_t)(e->len - at - 1));
    e->len--;
    if (e->pos > at)
    {
        e->pos--;
    }
    refresh(e, old);
}

static void history_add(struct peachos_history* h, const char* line)
{
    if (!h || line[0] == '\0' || (h->count > 0 && strcmp(h->lines[h->count - 1], line) == 0))
    {
        return;
    }
    if (h->count == PEACHOS_HISTORY_SIZE)
    {
        memmove(h->lines[0], h->lines[1], sizeof(h->lines[0]) * (PEACHOS_HISTORY_SIZE - 1));
        h->count--;
    }
    strlcpy(h->lines[h->count++], line, sizeof(h->lines[0]));
}

int peachos_readline(char* out, int max, struct peachos_history* history)
{
    struct editor e = { .buf = out, .max = max };
    char pending[PEACHOS_LINE_MAX] = "";   /* o que estava sendo digitado antes do ↑ */
    int browse = history ? history->count : 0;

    out[0] = '\0';
    for (;;)
    {
        int key = peachos_getkeyblock();
        e.buf[e.len] = '\0';

        switch (key)
        {
        case '\n':
        case '\r':
            e.buf[e.len] = '\0';
            history_add(history, e.buf);
            return e.len;

        case '\b':
        case 0x7F:
            delete_at(&e, e.pos - 1);
            break;
        case KEY_DELETE:
            delete_at(&e, e.pos);
            break;

        case KEY_LEFT:
        case KEY_CTRL('b'):
            if (e.pos > 0)
            {
                e.pos--;
                emit_move(&e, 1, 'D');
                flush(&e);
            }
            break;
        case KEY_RIGHT:
        case KEY_CTRL('f'):
            if (e.pos < e.len)
            {
                e.pos++;
                emit_move(&e, 1, 'C');
                flush(&e);
            }
            break;
        case KEY_HOME:
        case KEY_CTRL('a'):
            emit_move(&e, e.pos, 'D');
            flush(&e);
            e.pos = 0;
            break;
        case KEY_END:
        case KEY_CTRL('e'):
            emit_move(&e, e.len - e.pos, 'C');
            flush(&e);
            e.pos = e.len;
            break;

        case KEY_CTRL('u'):
        {
            int old = e.pos;
            memmove(e.buf, e.buf + e.pos, (size_t)(e.len - e.pos));
            e.len -= e.pos;
            e.pos = 0;
            refresh(&e, old);
            break;
        }
        case KEY_CTRL('k'):
            e.len = e.pos;
            refresh(&e, e.pos);
            break;

        case KEY_UP:
            if (history && browse > 0)
            {
                if (browse == history->count)
                {
                    strlcpy(pending, e.buf, sizeof(pending));
                }
                set_text(&e, history->lines[--browse]);
            }
            break;
        case KEY_DOWN:
            if (history && browse < history->count)
            {
                browse++;
                set_text(&e, browse == history->count ? pending : history->lines[browse]);
            }
            break;

        default:
            if (pl_isprint(key))
            {
                insert(&e, (char)key);
            }
            break;
        }
    }
}
