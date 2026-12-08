/* ncurses toolkit sized for small screens, scaling up to big ones.
 *
 * Compact layout (the CardputerZero LCD: 40x10 with the default font,
 * 53x14 with Terminus 6x12): title row, content, key-hint row.
 * Large layout (>= 80x24: HDMI, uConsole, SSH): the same plus a status
 * sidebar, and screens may split into list + preview panes.
 *
 * The main loop sleeps in poll() until a key, watched file descriptor,
 * timer or resize arrives, and redraws only then.
 *
 * Keys: function keys are K_FN(KEY_x); characters are Unicode code points.
 * Lists take the arrows (fn+F/X/Z/C on the CardputerZero), PgUp/PgDn
 * (fn+L/M), j/k and space/b; digits pick rows; Esc / q / Backspace / Left
 * go back. No shortcut uses a symbol key (; , . / ` ...): on the
 * CardputerZero those are Sym-layer chords. */
#ifndef ZL_UI_H
#define ZL_UI_H

#ifndef _XOPEN_SOURCE_EXTENDED
#define _XOPEN_SOURCE_EXTENDED 1
#endif
#include <ncurses.h>
#include <stddef.h>

#include "util.h"

#define K_FN(k) ((k) | 0x1000000)
#define K_ESC 27
#define K_CTRL(c) ((c) & 0x1f)

int key_back(int k);
int key_up(int k);
int key_down(int k);
int key_enter(int k);
int key_pgup(int k);
int key_pgdn(int k);
int key_digit(int k); /* 1..9 -> 0..8, else -1 */

enum { C_TITLE = 1, C_HINT, C_SEL, C_OK, C_WARN, C_BAD, C_DIM, C_ACCENT };
attr_t A(int pair, attr_t extra);

typedef struct screen screen_t;
struct screen {
    char title[64];
    const char *hint;
    void (*draw)(screen_t *s, WINDOW *w, int h, int wd);
    int (*key)(screen_t *s, int k);      /* 1 if handled; else back keys pop */
    void (*show)(screen_t *s);           /* became top of stack */
    void (*tick)(screen_t *s);           /* timer or watched fd fired */
    void (*right)(screen_t *s, char *buf, size_t n); /* title-bar right side */
    void (*destroy)(screen_t *s);        /* free the screen */
    int tick_ms;                         /* 0 = no timer */
    int watch_fd;                        /* -1 = none; readable -> tick() */
};

void screen_init(screen_t *s, const char *title, const char *hint);

typedef struct {
    void (*header_right)(char *buf, size_t n);
    void (*sidebar)(WINDOW *w, int h, int wd);
    void (*status_tick)(void); /* refresh cached status */
    int status_ms;
    int (*layout_pref)(void); /* 0 auto, 1 compact, 2 large */
} ui_hooks_t;

void ui_init(const ui_hooks_t *hooks);
/* Called (outside signal context) after SIGTERM/SIGHUP; should clean up and
 * exit. Without one the UI just quits. */
void ui_on_terminate(void (*fn)(void));
void ui_end(void);
void ui_run(screen_t *root, void (*on_start)(void));
void ui_push(screen_t *s);
void ui_pop(void);
void ui_quit(void);
screen_t *ui_top(void);
void ui_notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void ui_redraw(void);  /* draw now (e.g. before a slow operation) */
void ui_dirty(void);   /* draw at the next loop turn */
int ui_large(void);    /* large layout active */
void ui_main_size(int *h, int *w);

/* Modal dialogs (block until answered). */
int ui_confirm(const char *question, const char *title);
void ui_message(const char *text, const char *title);
#define PROMPT_SECRET 1
#define PROMPT_UPPER 2
char *ui_prompt(const char *label, const char *initial, int flags); /* malloc'd or NULL */
int ui_choose(const char *title, const char *const *opts, int n, int current); /* -1 = cancel */
char *ui_edit(const char *title, const char *text); /* message editor; NULL = discard */

/* Leave curses, run fn on the plain terminal, wait for Enter, come back. */
int ui_run_external(int (*fn)(void *), void *arg);

/* ---- drawing helpers ---- */
int text_width(const char *utf8);
void put(WINDOW *w, int y, int x, const char *utf8, attr_t a, int maxw);
void put_fill(WINDOW *w, int y, int x, int width, const char *utf8, attr_t a);
void hline_at(WINDOW *w, int y, int x, int width);
void vline_at(WINDOW *w, int y, int x, int height);
int wrap_text(const char *utf8, int width, strv *out);
/* A list row: label on the left, optional right text, highlight if sel. */
void draw_row(WINDOW *w, int y, int x, int width, const char *label, const char *right,
              attr_t right_attr, int sel);

typedef struct {
    int sel, top;
} listpos_t;
void list_fix(listpos_t *p, int n, int h);
int list_nav(listpos_t *p, int n, int k, int page); /* 1 if the key moved */

typedef struct {
    strv lines;
    unsigned long hash;
    int width, offset, follow;
} pager_t;
void pager_init(pager_t *p, int follow);
void pager_free(pager_t *p);
void pager_draw(pager_t *p, WINDOW *w, int y, int x, int h, int wd, const char *text);
int pager_key(pager_t *p, int k, int h);

typedef struct {
    const char *label;
    void (*value)(screen_t *s, char *buf, size_t n);
    void (*edit)(screen_t *s);
    int (*visible)(screen_t *s); /* NULL = always */
} field_t;
void form_draw(screen_t *s, const field_t *f, int n, listpos_t *p, WINDOW *w, int y, int x, int h, int wd);
int form_key(screen_t *s, const field_t *f, int n, listpos_t *p, int k);

#endif
