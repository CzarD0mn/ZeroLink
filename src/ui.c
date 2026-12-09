#define _GNU_SOURCE
#include "ui.h"

#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define SIDE_W 26 /* status sidebar width in the large layout */

/* ---- keys ---------------------------------------------------------- */

int key_back(int k)
{
    return k == K_ESC || k == 'q' || k == 127 || k == 8 || k == K_FN(KEY_BACKSPACE) ||
           k == K_FN(KEY_LEFT);
}
/* No symbol keys: on the CardputerZero they are Sym-layer chords. */
int key_up(int k) { return k == K_FN(KEY_UP) || k == 'k'; }
int key_down(int k) { return k == K_FN(KEY_DOWN) || k == 'j'; }
int key_enter(int k) { return k == '\n' || k == '\r' || k == K_FN(KEY_ENTER) || k == K_FN(KEY_RIGHT); }
int key_pgup(int k) { return k == K_FN(KEY_PPAGE) || k == 'b'; }
int key_pgdn(int k) { return k == K_FN(KEY_NPAGE) || k == ' '; }
int key_digit(int k) { return k >= '1' && k <= '9' ? k - '1' : -1; }

/* ---- colours ------------------------------------------------------- */

static int have_color;

attr_t A(int pair, attr_t extra)
{
    if (have_color) return (attr_t)COLOR_PAIR(pair) | extra;
    if (pair == C_TITLE || pair == C_HINT || pair == C_SEL) return A_REVERSE | extra;
    return extra;
}

static void init_colors(void)
{
    if (!has_colors()) return;
    start_color();
    short bg = COLOR_BLACK;
    if (use_default_colors() == OK) bg = -1;
    init_pair(C_TITLE, COLOR_WHITE, COLOR_BLUE);
    init_pair(C_HINT, COLOR_BLACK, COLOR_CYAN);
    init_pair(C_SEL, COLOR_BLACK, COLOR_YELLOW);
    init_pair(C_OK, COLOR_GREEN, bg);
    init_pair(C_WARN, COLOR_YELLOW, bg);
    init_pair(C_BAD, COLOR_RED, bg);
    init_pair(C_DIM, COLOR_CYAN, bg);
    init_pair(C_ACCENT, COLOR_MAGENTA, bg);
    have_color = 1;
}

/* ---- UTF-8 (locale independent) ------------------------------------ */

/* Decode UTF-8 into wide chars; invalid bytes become U+FFFD. */
static int u8_decode(const char *s, wchar_t *out, int max)
{
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;
    while (*p && n < max) {
        unsigned c = *p;
        int extra = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (extra < 0) {
            out[n++] = 0xFFFD;
            p++;
            continue;
        }
        unsigned cp = extra == 0 ? c : extra == 1 ? c & 0x1F : extra == 2 ? c & 0x0F : c & 0x07;
        int ok = 1;
        for (int i = 1; i <= extra; i++) {
            if ((p[i] & 0xC0) != 0x80) {
                ok = 0;
                break;
            }
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        if (!ok) {
            out[n++] = 0xFFFD;
            p++;
            continue;
        }
        p += extra + 1;
        if (cp == '\t') cp = ' ';
        if (cp < 0x20 && cp != '\n') cp = 0xFFFD;
        out[n++] = (wchar_t)cp;
    }
    return n;
}

static void u8_encode(const wchar_t *w, int n, sbuf *b)
{
    for (int i = 0; i < n; i++) {
        unsigned c = (unsigned)w[i];
        char t[4];
        if (c < 0x80) {
            sb_putc(b, (char)c);
        } else if (c < 0x800) {
            t[0] = (char)(0xC0 | (c >> 6));
            t[1] = (char)(0x80 | (c & 0x3F));
            sb_putn(b, t, 2);
        } else if (c < 0x10000) {
            t[0] = (char)(0xE0 | (c >> 12));
            t[1] = (char)(0x80 | ((c >> 6) & 0x3F));
            t[2] = (char)(0x80 | (c & 0x3F));
            sb_putn(b, t, 3);
        } else {
            t[0] = (char)(0xF0 | (c >> 18));
            t[1] = (char)(0x80 | ((c >> 12) & 0x3F));
            t[2] = (char)(0x80 | ((c >> 6) & 0x3F));
            t[3] = (char)(0x80 | (c & 0x3F));
            sb_putn(b, t, 4);
        }
    }
}

static int wcw(wchar_t c)
{
    int x = wcwidth(c);
    return x < 0 ? 1 : x;
}

static wchar_t *decode_alloc(const char *s, int *n)
{
    size_t cap = strlen(s) + 1;
    wchar_t *w = xmalloc(cap * sizeof(wchar_t));
    *n = u8_decode(s, w, (int)cap);
    w[*n] = 0;
    return w;
}

int text_width(const char *utf8)
{
    int n, width = 0;
    wchar_t *w = decode_alloc(utf8, &n);
    for (int i = 0; i < n; i++) width += wcw(w[i]);
    free(w);
    return width;
}

/* ---- drawing ------------------------------------------------------- */

void put(WINDOW *win, int y, int x, const char *utf8, attr_t a, int maxw)
{
    int h, w;
    getmaxyx(win, h, w);
    if (y < 0 || y >= h || x < 0 || x >= w || !utf8) return;
    int room = maxw < 0 ? w - x : (maxw < w - x ? maxw : w - x);
    if (room <= 0) return;
    int n;
    wchar_t *buf = decode_alloc(utf8, &n);
    int used = 0, count = 0;
    while (count < n && buf[count] != '\n') {
        int cw = wcw(buf[count]);
        if (used + cw > room) break;
        used += cw;
        count++;
    }
    wattrset(win, a);
    mvwaddnwstr(win, y, x, buf, count);
    wattrset(win, A_NORMAL);
    free(buf);
}

void put_fill(WINDOW *win, int y, int x, int width, const char *utf8, attr_t a)
{
    int h, w;
    getmaxyx(win, h, w);
    if (y < 0 || y >= h) return;
    if (x + width > w) width = w - x;
    if (width <= 0) return;
    wattrset(win, a);
    mvwhline(win, y, x, ' ', width);
    wattrset(win, A_NORMAL);
    put(win, y, x, utf8, a, width);
}

void hline_at(WINDOW *w, int y, int x, int width) { mvwhline(w, y, x, ACS_HLINE, width); }
void vline_at(WINDOW *w, int y, int x, int height) { mvwvline(w, y, x, ACS_VLINE, height); }

int wrap_text(const char *utf8, int width, strv *out)
{
    if (width < 4) width = 4;
    int n;
    wchar_t *w = decode_alloc(utf8 ? utf8 : "", &n);
    sbuf line;
    sb_init(&line);
    int start = 0;
    while (start <= n) {
        int end = start;
        while (end < n && w[end] != '\n') end++;
        /* wrap paragraph w[start, end) */
        int p = start;
        if (p == end) sv_push(out, "");
        while (p < end) {
            int col = 0, i = p, lastsp = -1;
            while (i < end && col + wcw(w[i]) <= width) {
                if (w[i] == ' ') lastsp = i;
                col += wcw(w[i]);
                i++;
            }
            int stop, next;
            if (i >= end) {
                stop = end;
                next = end;
            } else if (lastsp > p) {
                stop = lastsp;
                next = lastsp + 1;
            } else {
                stop = i > p ? i : p + 1;
                next = stop;
            }
            sb_clear(&line);
            u8_encode(w + p, stop - p, &line);
            sv_push(out, line.s);
            p = next;
        }
        if (end >= n) break;
        start = end + 1;
    }
    sb_free(&line);
    free(w);
    return out->n;
}

void draw_row(WINDOW *w, int y, int x, int width, const char *label, const char *right, attr_t right_attr,
              int sel)
{
    int rw = right && *right ? text_width(right) : 0;
    int space = width - rw - (rw ? 2 : 1);
    if (space < 1) space = 1;
    if (sel) put_fill(w, y, x, width, "", A(C_SEL, A_BOLD));
    put(w, y, x, label, sel ? A(C_SEL, A_BOLD) : A_NORMAL, space);
    if (rw) put(w, y, x + width - rw - 1, right, sel ? A(C_SEL, A_BOLD) : right_attr, rw);
}

/* ---- list, pager, form --------------------------------------------- */

void list_fix(listpos_t *p, int n, int h)
{
    if (n <= 0) {
        p->sel = p->top = 0;
        return;
    }
    if (p->sel >= n) p->sel = n - 1;
    if (p->sel < 0) p->sel = 0;
    if (h < 1) h = 1;
    if (p->sel < p->top) p->top = p->sel;
    if (p->sel >= p->top + h) p->top = p->sel - h + 1;
    if (p->top > n - h) p->top = n - h > 0 ? n - h : 0;
}

int list_nav(listpos_t *p, int n, int k, int page)
{
    if (n <= 0) return 0;
    if (page < 1) page = 1;
    if (key_up(k)) p->sel = (p->sel - 1 + n) % n;
    else if (key_down(k)) p->sel = (p->sel + 1) % n;
    else if (key_pgup(k)) p->sel = p->sel - page < 0 ? 0 : p->sel - page;
    else if (key_pgdn(k)) p->sel = p->sel + page >= n ? n - 1 : p->sel + page;
    else if (k == K_FN(KEY_HOME)) p->sel = 0;
    else if (k == K_FN(KEY_END)) p->sel = n - 1;
    else return 0;
    return 1;
}

void pager_init(pager_t *p, int follow)
{
    memset(p, 0, sizeof *p);
    sv_init(&p->lines);
    p->follow = follow;
}

void pager_free(pager_t *p) { sv_free(&p->lines); }

static unsigned long fnv(const char *s, int width)
{
    unsigned long h = 1469598103934665603UL ^ (unsigned long)width;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 1099511628211UL;
    return h;
}

void pager_draw(pager_t *p, WINDOW *w, int y, int x, int h, int wd, const char *text)
{
    int width = wd - 1 > 10 ? wd - 1 : 10;
    unsigned long hash = fnv(text ? text : "", width);
    if (hash != p->hash || p->lines.n == 0) {
        sv_clear(&p->lines);
        wrap_text(text, width, &p->lines);
        p->hash = hash;
    }
    int max_off = p->lines.n - h > 0 ? p->lines.n - h : 0;
    if (p->follow) p->offset = max_off;
    if (p->offset > max_off) p->offset = max_off;
    if (p->offset < 0) p->offset = 0;
    for (int i = 0; i < h && p->offset + i < p->lines.n; i++) put(w, y + i, x, p->lines.v[p->offset + i], A_NORMAL, wd);
    if (p->lines.n > h) {
        char pct[16];
        int v = 100 * (p->offset + h) / p->lines.n;
        snprintf(pct, sizeof pct, "%3d%%", v > 100 ? 100 : v);
        put(w, y + h - 1, x + wd - 5, pct, A(C_DIM, 0), 4);
    }
}

int pager_key(pager_t *p, int k, int h)
{
    int page = h > 1 ? h - 1 : 1;
    if (key_up(k)) {
        p->follow = 0;
        p->offset--;
    } else if (key_down(k)) {
        p->offset++;
    } else if (key_pgup(k)) {
        p->follow = 0;
        p->offset -= page;
    } else if (key_pgdn(k)) {
        p->offset += page;
    } else if (k == 'g' || k == K_FN(KEY_HOME)) {
        p->follow = 0;
        p->offset = 0;
    } else if (k == 'G' || k == K_FN(KEY_END)) {
        p->offset = 1 << 30;
    } else {
        return 0;
    }
    return 1;
}

static int visible_fields(screen_t *s, const field_t *f, int n, int *idx)
{
    int m = 0;
    for (int i = 0; i < n; i++)
        if (!f[i].visible || f[i].visible(s)) idx[m++] = i;
    return m;
}

void form_draw(screen_t *s, const field_t *f, int n, listpos_t *p, WINDOW *w, int y, int x, int h, int wd)
{
    int idx[64];
    int m = visible_fields(s, f, n > 64 ? 64 : n, idx);
    list_fix(p, m, h);
    int lw = 0;
    for (int i = 0; i < m; i++) {
        const char *l = f[idx[i]].label;
        if (!starts_with(l, ">>") && text_width(l) > lw) lw = text_width(l);
    }
    lw++;
    if (lw > wd / 2) lw = wd / 2;
    char val[256];
    for (int r = 0; r < h && p->top + r < m; r++) {
        const field_t *fd = &f[idx[p->top + r]];
        int sel = p->top + r == p->sel;
        attr_t a = sel ? A(C_SEL, A_BOLD) : A_NORMAL;
        if (sel) put_fill(w, y + r, x, wd, "", a);
        if (starts_with(fd->label, ">>")) {
            put(w, y + r, x, fd->label, sel ? a : A(C_ACCENT, A_BOLD), wd);
            continue;
        }
        put(w, y + r, x, fd->label, a, lw);
        val[0] = 0;
        if (fd->value) fd->value(s, val, sizeof val);
        put(w, y + r, x + lw + 1, val, a, wd - lw - 1);
    }
}

int form_key(screen_t *s, const field_t *f, int n, listpos_t *p, int k)
{
    int idx[64];
    int m = visible_fields(s, f, n > 64 ? 64 : n, idx);
    if (!m) return 0;
    if (key_up(k) || key_down(k) || key_pgup(k) || key_pgdn(k)) return list_nav(p, m, k, 5);
    if (key_enter(k)) {
        list_fix(p, m, 1000);
        if (f[idx[p->sel]].edit) f[idx[p->sel]].edit(s);
        return 1;
    }
    return 0;
}

/* ---- app state and main loop --------------------------------------- */

static struct {
    screen_t **stack;
    int n, cap;
    int running, dirty, large;
    char toast[200];
    long long toast_until, next_status, next_tick;
    ui_hooks_t hooks;
} U;

void screen_init(screen_t *s, const char *title, const char *hint)
{
    memset(s, 0, sizeof *s);
    scopy(s->title, sizeof s->title, title);
    s->hint = hint ? hint : "esc:back";
    s->watch_fd = -1;
}

/* SIGTERM/SIGHUP (the framebuffer host on a held Esc, the launcher, a
 * logout): leave through term_hook at the next key read. */
static volatile sig_atomic_t g_terminate;
static void (*term_hook)(void);
static void on_terminate(int sig)
{
    (void)sig;
    g_terminate = 1;
}
void ui_on_terminate(void (*fn)(void)) { term_hook = fn; }
static void check_terminate(void)
{
    if (!g_terminate) return;
    g_terminate = 0;
    if (term_hook) term_hook();
    ui_quit();
}

void ui_init(const ui_hooks_t *hooks)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_terminate; /* no SA_RESTART: interrupt poll() and reads */
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    memset(&U, 0, sizeof U);
    if (hooks) U.hooks = *hooks;
    if (!U.hooks.status_ms) U.hooks.status_ms = 2000;
    set_escdelay(25);
    initscr();
    raw(); /* Ctrl-C/Z/S/Q reach us as keys (Ctrl-S = save in the editor) */
    noecho();
    nonl();
    keypad(stdscr, TRUE);
    curs_set(0);
    init_colors();
    U.running = 1;
    U.dirty = 1;
}

void ui_end(void)
{
    while (U.n) {
        screen_t *s = U.stack[--U.n];
        if (s->destroy) s->destroy(s);
    }
    free(U.stack);
    U.stack = NULL;
    endwin();
}

screen_t *ui_top(void) { return U.n ? U.stack[U.n - 1] : NULL; }
void ui_quit(void) { U.running = 0; }
void ui_dirty(void) { U.dirty = 1; }
int ui_large(void) { return U.large; }

void ui_push(screen_t *s)
{
    if (U.n == U.cap) {
        U.cap = U.cap ? U.cap * 2 : 8;
        U.stack = xrealloc(U.stack, (size_t)U.cap * sizeof(screen_t *));
    }
    U.stack[U.n++] = s;
    U.next_tick = 0;
    U.dirty = 1;
    if (s->show) s->show(s);
}

void ui_pop(void)
{
    if (!U.n) return;
    screen_t *s = U.stack[--U.n];
    if (s->destroy) s->destroy(s);
    U.next_tick = 0;
    U.dirty = 1;
    if (!U.n) {
        U.running = 0;
        return;
    }
    screen_t *t = ui_top();
    if (t->show) t->show(t);
}

void ui_notify(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(U.toast, sizeof U.toast, fmt, ap);
    va_end(ap);
    U.toast_until = U.toast[0] ? now_ms() + 3000 : 0;
    U.dirty = 1;
}

static int compute_large(int h, int w)
{
    int pref = U.hooks.layout_pref ? U.hooks.layout_pref() : 0;
    if (pref == 1) return 0;
    if (pref == 2) return w >= 60 && h >= 16;
    return w >= 80 && h >= 20;
}

void ui_main_size(int *h, int *w)
{
    int H, W;
    getmaxyx(stdscr, H, W);
    *h = H - 2;
    *w = U.large ? W - SIDE_W - 1 : W;
}

static void draw(void)
{
    int h, w;
    getmaxyx(stdscr, h, w);
    werase(stdscr);
    U.dirty = 0;
    screen_t *s = ui_top();
    if (!s) return;
    if (h < 6 || w < 20) {
        put(stdscr, 0, 0, "Screen too small", A_NORMAL, -1);
        wnoutrefresh(stdscr);
        doupdate();
        return;
    }
    U.large = compute_large(h, w);
    char right[96] = "";
    if (s->right) s->right(s, right, sizeof right);
    if (!right[0] && U.hooks.header_right) U.hooks.header_right(right, sizeof right);
    char title[128];
    snprintf(title, sizeof title, U.large ? " ZeroLink \xe2\x80\xba %s" : " %s", s->title);
    if (U.large && !strcmp(s->title, "ZeroLink")) scopy(title, sizeof title, " ZeroLink");
    put_fill(stdscr, 0, 0, w, title, A(C_TITLE, A_BOLD));
    int rw = text_width(right);
    put(stdscr, 0, w - rw - 1, right, A(C_TITLE, A_BOLD), rw);

    int mw = U.large ? w - SIDE_W - 1 : w;
    WINDOW *main = derwin(stdscr, h - 2, mw, 1, 0);
    if (main) {
        s->draw(s, main, h - 2, mw);
        delwin(main);
    }
    if (U.large) {
        vline_at(stdscr, 1, mw, h - 2);
        WINDOW *side = derwin(stdscr, h - 2, SIDE_W, 1, w - SIDE_W);
        if (side && U.hooks.sidebar) U.hooks.sidebar(side, h - 2, SIDE_W);
        if (side) delwin(side);
    }
    long long now = now_ms();
    if (U.toast[0] && now < U.toast_until) {
        char t[210];
        snprintf(t, sizeof t, " %s", U.toast);
        put_fill(stdscr, h - 1, 0, w, t, A(C_SEL, A_BOLD));
    } else {
        U.toast[0] = 0;
        char t[160];
        snprintf(t, sizeof t, " %s", s->hint);
        put_fill(stdscr, h - 1, 0, w, t, A(C_HINT, 0));
    }
    wnoutrefresh(stdscr);
    doupdate();
}

void ui_redraw(void) { draw(); }

static void handle_key(int k)
{
    screen_t *t = ui_top();
    if (!t) return;
    if (t->key && t->key(t, k)) return;
    if (key_back(k)) ui_pop();
}

static void read_keys(void)
{
    for (;;) {
        /* Every pass: a modal (the editor) may have made stdscr blocking, and
         * then this loop would never return to redraw. */
        nodelay(stdscr, TRUE);
        wint_t ch;
        int r = wget_wch(stdscr, &ch);
        if (r == ERR) break;
        int k = r == KEY_CODE_YES ? K_FN((int)ch) : (int)ch;
        U.dirty = 1;
        if (k == K_FN(KEY_RESIZE)) continue;
        handle_key(k);
        if (!U.running) break;
    }
    nodelay(stdscr, FALSE);
}

void ui_run(screen_t *root, void (*on_start)(void))
{
    ui_push(root);
    if (on_start) {
        draw();
        on_start();
    }
    U.next_status = now_ms() + U.hooks.status_ms;
    while (U.running && U.n) {
        if (U.dirty) draw();
        screen_t *t = ui_top();
        long long now = now_ms();
        if (t->tick_ms && !U.next_tick) U.next_tick = now + t->tick_ms;
        long long wake = U.next_status;
        if (t->tick_ms && U.next_tick < wake) wake = U.next_tick;
        if (U.toast_until && U.toast_until < wake) wake = U.toast_until;
        int timeout = (int)(wake - now);
        if (timeout < 0) timeout = 0;
        struct pollfd fds[2] = {{0, POLLIN, 0}, {t->watch_fd, POLLIN, 0}};
        int nfds = t->watch_fd >= 0 ? 2 : 1;
        int r = poll(fds, (nfds_t)nfds, timeout);
        /* A signal can land between polls; check every turn. */
        check_terminate();
        if (!U.running) break;
        if (r < 0) {
            if (errno == EINTR) read_keys(); /* SIGWINCH: pick up KEY_RESIZE */
            continue;
        }
        if (fds[0].revents & (POLLHUP | POLLERR | POLLNVAL)) {
            /* The terminal went away (closed window, dropped SSH): leave as
             * on SIGHUP rather than spin on a dead descriptor. */
            g_terminate = 1;
            check_terminate();
            break;
        }
        if (fds[0].revents) read_keys();
        if (!U.running || !U.n) break;
        if (ui_top() != t) continue; /* screen changed; recompute */
        if (nfds == 2 && fds[1].revents && t->tick) {
            t->tick(t);
            U.dirty = 1;
        }
        now = now_ms();
        if (ui_top() == t && t->tick_ms && now >= U.next_tick) {
            U.next_tick = now + t->tick_ms;
            if (t->tick) t->tick(t);
            U.dirty = 1;
        }
        if (now >= U.next_status) {
            U.next_status = now + U.hooks.status_ms;
            if (U.hooks.status_tick) U.hooks.status_tick();
            U.dirty = 1;
        }
        if (U.toast_until && now >= U.toast_until) {
            U.toast_until = 0;
            U.dirty = 1;
        }
    }
}

int ui_run_external(int (*fn)(void *), void *arg)
{
    def_prog_mode();
    endwin();
    int rc = fn(arg);
    printf("\n[exit %d] Press Enter to return to ZeroLink...", rc);
    fflush(stdout);
    char line[64];
    if (!fgets(line, sizeof line, stdin)) clearerr(stdin);
    reset_prog_mode();
    clearok(curscr, TRUE);
    U.dirty = 1;
    draw();
    return rc;
}

/* ---- modal dialogs ------------------------------------------------- */

static int modal_getkey(WINDOW *w)
{
    wint_t ch;
    int r;
    wtimeout(w, -1);
    keypad(w, TRUE);
    do {
        check_terminate();
        r = wget_wch(w, &ch);
    } while (r == ERR);
    if (r == KEY_CODE_YES) {
        if (ch == KEY_RESIZE) return K_FN(KEY_RESIZE);
        return K_FN((int)ch);
    }
    return (int)ch;
}

static WINDOW *box_win(int bh, int bw, const char *title)
{
    int h, w;
    getmaxyx(stdscr, h, w);
    if (bw > w) bw = w;
    if (bh > h) bh = h;
    WINDOW *win = newwin(bh, bw, (h - bh) / 2, (w - bw) / 2);
    werase(win);
    box(win, 0, 0);
    char t[96];
    snprintf(t, sizeof t, " %s ", title);
    put(win, 0, 2, t, A_BOLD, bw - 4);
    return win;
}

static void text_box(const char *text, const char *footer, const char *title, WINDOW **out)
{
    int h, w;
    getmaxyx(stdscr, h, w);
    int tw = w - 4 < 48 ? w - 4 : 48;
    strv lines;
    sv_init(&lines);
    wrap_text(text, tw, &lines);
    int shown = lines.n < h - 4 ? lines.n : h - 4;
    if (shown < 0) shown = 0;
    int bw = text_width(title) + 6;
    for (int i = 0; i < shown; i++)
        if (text_width(lines.v[i]) + 4 > bw) bw = text_width(lines.v[i]) + 4;
    if (text_width(footer) + 4 > bw) bw = text_width(footer) + 4;
    if (bw < 24) bw = 24;
    draw();
    WINDOW *win = box_win(shown + 4, bw, title);
    for (int i = 0; i < shown; i++) put(win, 1 + i, 2, lines.v[i], A_NORMAL, bw - 4);
    put(win, shown + 2, 2, footer, A(C_DIM, 0), bw - 4);
    wrefresh(win);
    sv_free(&lines);
    *out = win;
}

int ui_confirm(const char *question, const char *title)
{
    WINDOW *win;
    text_box(question, "y = yes   n/esc = no", title ? title : "Confirm", &win);
    int answer = -1;
    while (answer < 0) {
        int k = modal_getkey(win);
        if (k == 'y' || k == 'Y') answer = 1;
        else if (k == 'n' || k == 'N' || key_back(k)) answer = 0;
    }
    delwin(win);
    U.dirty = 1;
    touchwin(stdscr);
    return answer;
}

void ui_message(const char *text, const char *title)
{
    WINDOW *win;
    text_box(text, "[any key]", title ? title : "ZeroLink", &win);
    int k;
    do {
        k = modal_getkey(win);
    } while (k == K_FN(KEY_RESIZE));
    delwin(win);
    U.dirty = 1;
    touchwin(stdscr);
}

char *ui_prompt(const char *label, const char *initial, int flags)
{
    int h, w;
    getmaxyx(stdscr, h, w);
    int cap = 512, len, pos;
    wchar_t *buf = xcalloc((size_t)cap + 1, sizeof(wchar_t));
    len = u8_decode(initial ? initial : "", buf, cap);
    pos = len;
    draw();
    WINDOW *win = newwin(3, w, h - 4 > 0 ? h - 4 : 0, 0);
    curs_set(1);
    char *result = NULL;
    for (;;) {
        werase(win);
        box(win, 0, 0);
        char t[160];
        snprintf(t, sizeof t, " %s ", label);
        if (text_width(t) + 22 <= w - 2) scopy(t + strlen(t), sizeof t - strlen(t), "(Enter=ok Esc=cancel) ");
        put(win, 0, 1, t, A_BOLD, w - 2);
        int room = w - 4;
        /* scroll so the cursor is visible (by columns) */
        int start = 0, col = 0;
        for (int i = 0; i < pos; i++) col += wcw(buf[i]);
        while (col >= room && start < pos) col -= wcw(buf[start++]);
        int x = 2;
        for (int i = start; i < len && x < 2 + room; i++) {
            wchar_t c = (flags & PROMPT_SECRET) ? L'*' : buf[i];
            mvwaddnwstr(win, 1, x, &c, 1);
            x += wcw(c);
        }
        wmove(win, 1, 2 + col);
        wrefresh(win);
        int k = modal_getkey(win);
        if (k == '\n' || k == '\r' || k == K_FN(KEY_ENTER)) {
            sbuf b;
            sb_init(&b);
            u8_encode(buf, len, &b);
            result = sb_steal(&b);
            break;
        }
        if (k == K_ESC) break;
        if (k == 127 || k == 8 || k == K_FN(KEY_BACKSPACE)) {
            if (pos > 0) {
                memmove(buf + pos - 1, buf + pos, (size_t)(len - pos) * sizeof(wchar_t));
                pos--;
                len--;
            }
        } else if (k == K_FN(KEY_DC)) {
            if (pos < len) {
                memmove(buf + pos, buf + pos + 1, (size_t)(len - pos - 1) * sizeof(wchar_t));
                len--;
            }
        } else if (k == K_FN(KEY_LEFT)) {
            if (pos > 0) pos--;
        } else if (k == K_FN(KEY_RIGHT)) {
            if (pos < len) pos++;
        } else if (k == K_FN(KEY_HOME) || k == K_CTRL('a')) {
            pos = 0;
        } else if (k == K_FN(KEY_END) || k == K_CTRL('e')) {
            pos = len;
        } else if (k == K_CTRL('u')) {
            len = pos = 0;
        } else if (k >= 0x20 && k < 0x1000000 && k != 127 && len < cap) {
            wchar_t c = (wchar_t)k;
            if ((flags & PROMPT_UPPER) && c < 128) c = (wchar_t)towupper((wint_t)c);
            memmove(buf + pos + 1, buf + pos, (size_t)(len - pos) * sizeof(wchar_t));
            buf[pos++] = c;
            len++;
        }
    }
    curs_set(0);
    delwin(win);
    free(buf);
    U.dirty = 1;
    touchwin(stdscr);
    return result;
}

int ui_choose(const char *title, const char *const *opts, int n, int current)
{
    if (n <= 0) return -1;
    listpos_t p = {current < 0 ? 0 : current, 0};
    int result = -2;
    while (result == -2) {
        int h, w;
        getmaxyx(stdscr, h, w);
        int bw = text_width(title) + 6;
        for (int i = 0; i < n; i++)
            if (text_width(opts[i]) + 4 > bw) bw = text_width(opts[i]) + 4;
        if (bw < 24) bw = 24;
        if (bw > w) bw = w;
        int bh = n + 2 < h ? n + 2 : h;
        int rows = bh - 2;
        list_fix(&p, n, rows);
        draw();
        WINDOW *win = box_win(bh, bw, title);
        for (int r = 0; r < rows && p.top + r < n; r++) {
            int idx = p.top + r;
            char row[256];
            snprintf(row, sizeof row, " %s", opts[idx]);
            if (idx == p.sel) put_fill(win, 1 + r, 1, bw - 2, row, A(C_SEL, A_BOLD));
            else put(win, 1 + r, 1, row, A_NORMAL, bw - 2);
        }
        wrefresh(win);
        int k = modal_getkey(win);
        delwin(win);
        int d = key_digit(k);
        if (list_nav(&p, n, k, rows)) continue;
        if (key_enter(k)) result = p.sel;
        else if (key_back(k)) result = -1;
        else if (d >= 0 && d < n) result = d;
    }
    U.dirty = 1;
    touchwin(stdscr);
    return result;
}

/* ---- message editor ------------------------------------------------- */

typedef struct {
    wchar_t *s;
    int len, cap;
} wline_t;

typedef struct {
    wline_t *l;
    int n, cap;
    int r, c, top;
} editor_t;

static void wl_reserve(wline_t *l, int need)
{
    if (need + 1 <= l->cap) return;
    while (need + 1 > l->cap) l->cap = l->cap ? l->cap * 2 : 32;
    l->s = xrealloc(l->s, (size_t)l->cap * sizeof(wchar_t));
}

static void ed_insert_line(editor_t *e, int at, const wchar_t *s, int len)
{
    if (e->n == e->cap) {
        e->cap = e->cap ? e->cap * 2 : 16;
        e->l = xrealloc(e->l, (size_t)e->cap * sizeof(wline_t));
    }
    memmove(e->l + at + 1, e->l + at, (size_t)(e->n - at) * sizeof(wline_t));
    wline_t *l = &e->l[at];
    memset(l, 0, sizeof *l);
    wl_reserve(l, len);
    if (len) memcpy(l->s, s, (size_t)len * sizeof(wchar_t));
    l->len = len;
    e->n++;
}

static void ed_delete_line(editor_t *e, int at)
{
    free(e->l[at].s);
    memmove(e->l + at, e->l + at + 1, (size_t)(e->n - at - 1) * sizeof(wline_t));
    e->n--;
}

static char *ed_text(const editor_t *e)
{
    sbuf b;
    sb_init(&b);
    for (int i = 0; i < e->n; i++) {
        if (i) sb_putc(&b, '\n');
        u8_encode(e->l[i].s, e->l[i].len, &b);
    }
    return sb_steal(&b);
}

/* Visual rows: (line, start column) pairs for soft wrapping. */
typedef struct {
    int line, start;
} vrow_t;

static int ed_rows(const editor_t *e, int width, vrow_t **out)
{
    int n = 0, cap = 64;
    vrow_t *v = xmalloc((size_t)cap * sizeof(vrow_t));
    for (int i = 0; i < e->n; i++) {
        int len = e->l[i].len;
        for (int st = 0;; st += width) {
            if (n == cap) {
                cap *= 2;
                v = xrealloc(v, (size_t)cap * sizeof(vrow_t));
            }
            v[n].line = i;
            v[n].start = st;
            n++;
            if (st + width > len) break; /* cursor at len fits on this row */
        }
    }
    *out = v;
    return n;
}

char *ui_edit(const char *title, const char *text)
{
    editor_t e;
    memset(&e, 0, sizeof e);
    int n;
    wchar_t *all = decode_alloc(text ? text : "", &n);
    int st = 0;
    for (int i = 0; i <= n; i++) {
        if (i == n || all[i] == '\n') {
            ed_insert_line(&e, e.n, all + st, i - st);
            st = i + 1;
        }
    }
    free(all);
    char *original = ed_text(&e);
    char *result = NULL;
    int done = 0;
    curs_set(1);
    while (!done) {
        int h, w;
        getmaxyx(stdscr, h, w);
        int width = w - 1 > 10 ? w - 1 : 10, body = h - 2;
        vrow_t *rows;
        int nr = ed_rows(&e, width, &rows);
        int cv = 0;
        for (int i = 0; i < nr; i++)
            if (rows[i].line == e.r && rows[i].start <= e.c) cv = i;
        if (cv < e.top) e.top = cv;
        if (cv >= e.top + body) e.top = cv - body + 1;
        werase(stdscr);
        char t[96];
        snprintf(t, sizeof t, " %s  L%d:%d", title, e.r + 1, e.c + 1);
        put_fill(stdscr, 0, 0, w, t, A(C_TITLE, A_BOLD));
        for (int i = 0; i < body && e.top + i < nr; i++) {
            vrow_t vr = rows[e.top + i];
            wline_t *l = &e.l[vr.line];
            int cnt = l->len - vr.start;
            if (cnt > width) cnt = width;
            if (cnt > 0) mvwaddnwstr(stdscr, 1 + i, 0, l->s + vr.start, cnt);
        }
        put_fill(stdscr, h - 1, 0, w, " ^X/Esc:done  ^K:cut line  ^G:help", A(C_HINT, 0));
        wmove(stdscr, 1 + cv - e.top, e.c - rows[cv].start);
        wrefresh(stdscr);
        int k = modal_getkey(stdscr);
        wline_t *l = &e.l[e.r];
        if (k == K_CTRL('x') || k == K_ESC || k == K_CTRL('s')) {
            char *now = ed_text(&e);
            if (!strcmp(now, original)) {
                result = now;
                done = 1;
            } else {
                static const char *const o[] = {"Keep changes", "Keep editing", "Discard changes"};
                int ch = ui_choose("Message body", o, 3, 0);
                curs_set(1);
                if (ch == 0) {
                    result = now;
                    done = 1;
                } else {
                    free(now);
                    if (ch == 2) done = 1;
                }
            }
        } else if (k == '\n' || k == '\r' || k == K_FN(KEY_ENTER)) {
            ed_insert_line(&e, e.r + 1, e.l[e.r].s + e.c, e.l[e.r].len - e.c);
            e.l[e.r].len = e.c;
            e.r++;
            e.c = 0;
        } else if (k == 127 || k == 8 || k == K_FN(KEY_BACKSPACE)) {
            if (e.c > 0) {
                memmove(l->s + e.c - 1, l->s + e.c, (size_t)(l->len - e.c) * sizeof(wchar_t));
                l->len--;
                e.c--;
            } else if (e.r > 0) {
                wline_t *prev = &e.l[e.r - 1];
                int plen = prev->len;
                wl_reserve(prev, plen + l->len);
                memcpy(prev->s + plen, l->s, (size_t)l->len * sizeof(wchar_t));
                prev->len += l->len;
                ed_delete_line(&e, e.r);
                e.r--;
                e.c = plen;
            }
        } else if (k == K_FN(KEY_DC)) {
            if (e.c < l->len) {
                memmove(l->s + e.c, l->s + e.c + 1, (size_t)(l->len - e.c - 1) * sizeof(wchar_t));
                l->len--;
            } else if (e.r + 1 < e.n) {
                wline_t *next = &e.l[e.r + 1];
                wl_reserve(l, l->len + next->len);
                memcpy(l->s + l->len, next->s, (size_t)next->len * sizeof(wchar_t));
                l->len += next->len;
                ed_delete_line(&e, e.r + 1);
            }
        } else if (k == K_FN(KEY_LEFT)) {
            if (e.c > 0) e.c--;
            else if (e.r > 0) e.c = e.l[--e.r].len;
        } else if (k == K_FN(KEY_RIGHT)) {
            if (e.c < l->len) e.c++;
            else if (e.r + 1 < e.n) {
                e.r++;
                e.c = 0;
            }
        } else if (k == K_FN(KEY_UP) || k == K_FN(KEY_DOWN)) {
            int target = cv + (k == K_FN(KEY_UP) ? -1 : 1);
            if (target >= 0 && target < nr) {
                int col = e.c - rows[cv].start;
                e.r = rows[target].line;
                e.c = rows[target].start + col;
                if (e.c > e.l[e.r].len) e.c = e.l[e.r].len;
            }
        } else if (k == K_FN(KEY_HOME) || k == K_CTRL('a')) {
            e.c = rows[cv].start;
        } else if (k == K_FN(KEY_END) || k == K_CTRL('e')) {
            e.c = rows[cv].start + width < l->len ? rows[cv].start + width : l->len;
        } else if (k == K_CTRL('k')) {
            if (e.n > 1) {
                ed_delete_line(&e, e.r);
                if (e.r >= e.n) e.r = e.n - 1;
            } else {
                e.l[0].len = 0;
            }
            e.c = 0;
        } else if (k == K_CTRL('g')) {
            ui_message("Type normally. Enter = new line. Arrows move. ^A/^E line start/end. "
                       "^K deletes the line. ^X or Esc when finished.",
                       "Editor help");
            curs_set(1);
        } else if (k == '\t' || (k >= 0x20 && k < 0x1000000 && k != 127)) {
            int count = k == '\t' ? 4 : 1;
            wl_reserve(l, l->len + count);
            memmove(l->s + e.c + count, l->s + e.c, (size_t)(l->len - e.c) * sizeof(wchar_t));
            for (int i = 0; i < count; i++) l->s[e.c + i] = k == '\t' ? L' ' : (wchar_t)k;
            l->len += count;
            e.c += count;
        }
        free(rows);
    }
    curs_set(0);
    for (int i = 0; i < e.n; i++) free(e.l[i].s);
    free(e.l);
    free(original);
    U.dirty = 1;
    clearok(stdscr, TRUE);
    return result;
}
