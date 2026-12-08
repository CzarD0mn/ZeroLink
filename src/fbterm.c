#define _GNU_SOURCE
#include "fbterm.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <vterm.h>

#include "config.h"
#include "fbdev.h"
#include "font.h"
#include "kbd.h"
#include "paths.h"
#include "util.h"

#define HOTPLUG_MS 2000
#define DEFAULT_FG 0xd8d8d8
#define DEFAULT_BG 0x000000

/* ---- cell size ----------------------------------------------------- */

typedef struct {
    int size, scale;
} cand_t;

/* Smallest cell first. */
static const cand_t CANDS[] = {{0, 1}, {1, 1}, {2, 1}, {3, 1}, {2, 2}, {3, 2}};
#define NCANDS ((int)(sizeof CANDS / sizeof *CANDS))
static const int CELL_W[FONT_SIZE_COUNT] = {6, 8, 12, 16};
static const int CELL_H[FONT_SIZE_COUNT] = {12, 16, 24, 32};

static int size_index(const char *name)
{
    for (int i = 0; name && i < FONT_SIZE_COUNT; i++)
        if (!strcmp(name, FONT_SIZE_NAMES[i])) return i;
    return -1;
}

void fbterm_pick(int w, int h, int external, const char *lcd_pref, const char *pref_ext, int *size,
                 int *scale)
{
    *scale = 1;
    if (!external) {
        int i = size_index(lcd_pref);
        *size = i >= 0 ? i : 0;
        return;
    }
    int forced = size_index(pref_ext);
    if (forced >= 0) {
        *size = forced;
        return;
    }
    /* Biggest text that still gives a roomy large layout, else any large layout. */
    static const int want[2][2] = {{100, 30}, {80, 24}};
    for (int t = 0; t < 2; t++)
        for (int c = NCANDS - 1; c >= 0; c--) {
            int cw = CELL_W[CANDS[c].size] * CANDS[c].scale, ch = CELL_H[CANDS[c].size] * CANDS[c].scale;
            if (w / cw >= want[t][0] && h / ch >= want[t][1]) {
                *size = CANDS[c].size;
                *scale = CANDS[c].scale;
                return;
            }
        }
    *size = 0;
}

/* ---- the terminal -------------------------------------------------- */

typedef struct {
    fbdev_t fb;
    font_t font;
    int scale, cw, ch; /* cell size in pixels */
    int cols, rows, ox, oy;
    VTerm *vt;
    VTermScreen *vs;
    int master;
    pid_t child;
    VTermPos cursor;
    int cursor_visible;
    int overlay; /* "hold esc to exit" banner shown */
    sbuf out;    /* keyboard bytes for the pty */
    char fbwant[64];
} term_t;

static term_t T;
static volatile sig_atomic_t g_reload, g_term;

static void on_usr1(int sig)
{
    (void)sig;
    g_reload = 1;
}
static void on_term(int sig)
{
    (void)sig;
    g_term = 1;
}

static uint32_t rgb_of(VTermColor *c, int is_fg)
{
    if ((is_fg && VTERM_COLOR_IS_DEFAULT_FG(c)) || (!is_fg && VTERM_COLOR_IS_DEFAULT_BG(c)))
        return is_fg ? DEFAULT_FG : DEFAULT_BG;
    vterm_screen_convert_color_to_rgb(T.vs, c);
    return (uint32_t)c->rgb.red << 16 | (uint32_t)c->rgb.green << 8 | c->rgb.blue;
}

static void draw_text(int row, const char *text, uint32_t fg, uint32_t bg)
{
    int x = T.ox, y = T.oy + row * T.ch;
    for (int c = 0; c < T.cols; c++) {
        uint32_t cp = ' ';
        if (*text) cp = (unsigned char)*text++;
        fbdev_glyph(&T.fb, x + c * T.cw, y, font_glyph(&T.font, cp), T.font.w, T.font.h, T.font.pitch, T.scale, fg,
                    bg, 0);
    }
}

static void draw_cell(int row, int col)
{
    VTermScreenCell cell;
    VTermPos pos = {row, col};
    if (!vterm_screen_get_cell(T.vs, pos, &cell)) return;
    uint32_t fg = rgb_of(&cell.fg, 1), bg = rgb_of(&cell.bg, 0);
    int inverse = cell.attrs.reverse;
    if (T.cursor_visible && row == T.cursor.row && col == T.cursor.col) inverse = !inverse;
    if (inverse) {
        uint32_t t = fg;
        fg = bg;
        bg = t;
    }
    uint32_t cp = cell.chars[0] ? cell.chars[0] : ' ';
    if (cell.width == 0) return; /* right half of a wide character */
    int x = T.ox + col * T.cw, y = T.oy + row * T.ch;
    fbdev_glyph(&T.fb, x, y, font_glyph(&T.font, cp), T.font.w, T.font.h, T.font.pitch, T.scale, fg, bg,
                cell.attrs.bold);
    if (cell.attrs.underline) fbdev_fill(&T.fb, x, y + T.ch - T.scale, T.cw, T.scale, fg);
}

static int cb_damage(VTermRect r, void *user)
{
    (void)user;
    for (int row = r.start_row; row < r.end_row && row < T.rows; row++)
        for (int col = r.start_col; col < r.end_col && col < T.cols; col++) draw_cell(row, col);
    return 1;
}

static int cb_movecursor(VTermPos pos, VTermPos old, int visible, void *user)
{
    (void)user;
    VTermPos prev = T.cursor;
    T.cursor = pos;
    T.cursor_visible = visible;
    (void)old;
    if (prev.row < T.rows && prev.col < T.cols) draw_cell(prev.row, prev.col);
    if (pos.row < T.rows && pos.col < T.cols) draw_cell(pos.row, pos.col);
    return 1;
}

static int cb_settermprop(VTermProp prop, VTermValue *val, void *user)
{
    (void)user;
    if (prop == VTERM_PROP_CURSORVISIBLE) {
        T.cursor_visible = val->boolean;
        if (T.cursor.row < T.rows && T.cursor.col < T.cols) draw_cell(T.cursor.row, T.cursor.col);
    }
    return 1;
}

static const VTermScreenCallbacks CALLBACKS = {
    .damage = cb_damage,
    .movecursor = cb_movecursor,
    .settermprop = cb_settermprop,
};

static void cb_output(const char *s, size_t len, void *user)
{
    (void)user;
    sb_putn(&T.out, s, len);
}

static void flush_output(void)
{
    size_t off = 0;
    while (off < T.out.len) {
        ssize_t w = write(T.master, T.out.s + off, T.out.len - off);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) break;
        off += (size_t)w;
    }
    sb_clear(&T.out);
}

static void redraw_all(void)
{
    fbdev_fill(&T.fb, 0, 0, fbdev_width(&T.fb), fbdev_height(&T.fb), DEFAULT_BG);
    for (int r = 0; r < T.rows; r++)
        for (int c = 0; c < T.cols; c++) draw_cell(r, c);
}

/* Read the font settings and size the grid for the current framebuffer. */
static void layout(void)
{
    config_t c;
    cfg_load(&c, NULL);
    const char *lcd = cfg_str(&c, "ui.lcd_font", "6x12");
    const char *ext = cfg_str(&c, "ui.monitor_font", "auto");
    int w = fbdev_width(&T.fb), h = fbdev_height(&T.fb), size, scale;
    fbterm_pick(w, h, T.fb.is_external, lcd, ext, &size, &scale);
    font_free(&T.font);
    if (font_load_size(&T.font, FONT_SIZE_NAMES[size]) < 0) {
        /* Try the other sizes, nearest first, then the built-in font. */
        int ok = 0;
        for (int d = 1; d < FONT_SIZE_COUNT && !ok; d++)
            for (int s = -1; s <= 1 && !ok; s += 2) {
                int k = size + s * d;
                if (k >= 0 && k < FONT_SIZE_COUNT && font_load_size(&T.font, FONT_SIZE_NAMES[k]) == 0) ok = 1;
            }
        if (!ok) {
            font_builtin(&T.font);
            scale = 1;
            while (T.fb.is_external && w / (6 * (scale + 1)) >= 100 && h / (9 * (scale + 1)) >= 30) scale++;
        }
    }
    cfg_free(&c);
    T.scale = scale;
    T.cw = T.font.w * scale;
    T.ch = T.font.h * scale;
    T.cols = w / T.cw;
    T.rows = h / T.ch;
    if (T.cols < 1) T.cols = 1;
    if (T.rows < 1) T.rows = 1;
    T.ox = (w - T.cols * T.cw) / 2;
    T.oy = (h - T.rows * T.ch) / 2;
}

static void apply_size(void)
{
    int rows, cols;
    vterm_get_size(T.vt, &rows, &cols);
    /* Resize only on a real change: libvterm reflows on any resize and
     * loses the background of erased line ends. */
    if (rows != T.rows || cols != T.cols) {
        struct winsize ws = {.ws_row = (unsigned short)T.rows, .ws_col = (unsigned short)T.cols,
                             .ws_xpixel = (unsigned short)(T.cols * T.cw),
                             .ws_ypixel = (unsigned short)(T.rows * T.ch)};
        vterm_set_size(T.vt, T.rows, T.cols);
        if (T.master >= 0) ioctl(T.master, TIOCSWINSZ, &ws); /* the UI gets SIGWINCH and repaints */
    }
    redraw_all();
}

static void send_key(const kbev_t *e)
{
    VTermModifier mod = VTERM_MOD_NONE;
    if (e->mods & KB_SHIFT) mod |= VTERM_MOD_SHIFT;
    if (e->mods & KB_CTRL) mod |= VTERM_MOD_CTRL;
    if (e->mods & KB_ALT) mod |= VTERM_MOD_ALT;
    VTermKey k = VTERM_KEY_NONE;
    switch (e->key) {
    case KB_CHAR:
        /* Shift is already in the character; ctrl/alt go through libvterm. */
        vterm_keyboard_unichar(T.vt, (uint32_t)e->ch, mod & ~VTERM_MOD_SHIFT);
        return;
    case KB_ENTER: k = VTERM_KEY_ENTER; break;
    case KB_BKSP: k = VTERM_KEY_BACKSPACE; break;
    case KB_TAB: k = VTERM_KEY_TAB; break;
    case KB_ESC: k = VTERM_KEY_ESCAPE; break;
    case KB_UP: k = VTERM_KEY_UP; break;
    case KB_DOWN: k = VTERM_KEY_DOWN; break;
    case KB_LEFT: k = VTERM_KEY_LEFT; break;
    case KB_RIGHT: k = VTERM_KEY_RIGHT; break;
    case KB_PGUP: k = VTERM_KEY_PAGEUP; break;
    case KB_PGDN: k = VTERM_KEY_PAGEDOWN; break;
    case KB_HOME: k = VTERM_KEY_HOME; break;
    case KB_END: k = VTERM_KEY_END; break;
    case KB_DEL: k = VTERM_KEY_DEL; break;
    case KB_INS: k = VTERM_KEY_INS; break;
    case KB_F1: case KB_F2: case KB_F3: case KB_F4: case KB_F5:
        k = (VTermKey)(VTERM_KEY_FUNCTION(1 + e->key - KB_F1));
        break;
    default: return;
    }
    vterm_keyboard_key(T.vt, k, mod);
}

static void show_overlay(int on)
{
    if (on == T.overlay) return;
    T.overlay = on;
    if (on) draw_text(T.rows - 1, " Hold esc to exit ZeroLink...", 0x000000, 0xe0c000);
    else
        for (int c = 0; c < T.cols; c++) draw_cell(T.rows - 1, c);
}

static void stop_child(void)
{
    if (T.child <= 0) return;
    kill(T.child, SIGTERM); /* the UI quits cleanly (and stops modems if set to) */
    for (int i = 0; i < 50; i++) {
        if (waitpid(T.child, NULL, WNOHANG) == T.child) {
            T.child = 0;
            return;
        }
        usleep(100000);
    }
    kill(T.child, SIGKILL);
    waitpid(T.child, NULL, 0);
    T.child = 0;
}

static int open_pty(char *slave, size_t n)
{
    int m = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (m < 0) return -1;
    if (grantpt(m) || unlockpt(m) || ptsname_r(m, slave, n)) {
        close(m);
        return -1;
    }
    return m;
}

static int utf8_locale(void)
{
    const char *vars[] = {"LC_ALL", "LC_CTYPE", "LANG"};
    for (int i = 0; i < 3; i++) {
        const char *v = getenv(vars[i]);
        if (v && *v) return strcasestr(v, "utf-8") || strcasestr(v, "utf8");
    }
    return 0;
}

int fbterm_run(const char *fbdev, const char *kbdev, int (*child)(void *), void *arg)
{
    memset(&T, 0, sizeof T);
    T.master = -1;
    scopy(T.fbwant, sizeof T.fbwant, fbdev ? fbdev : "auto");
    if (fbdev_open(&T.fb, T.fbwant) < 0) return -1;
    const char *in = getenv("ZEROLINK_INPUT");
    kbd_open(in && *in ? in : kbdev);
    layout();

    T.vt = vterm_new(T.rows, T.cols);
    vterm_set_utf8(T.vt, 1);
    vterm_output_set_callback(T.vt, cb_output, NULL);
    T.vs = vterm_obtain_screen(T.vt);
    vterm_screen_set_callbacks(T.vs, &CALLBACKS, NULL);
    VTermColor fg, bg;
    vterm_color_rgb(&fg, (DEFAULT_FG >> 16) & 255, (DEFAULT_FG >> 8) & 255, DEFAULT_FG & 255);
    vterm_color_rgb(&bg, 0, 0, 0);
    vterm_screen_set_default_colors(T.vs, &fg, &bg);
    vterm_screen_enable_altscreen(T.vs, 1);
    vterm_screen_reset(T.vs, 1);
    sb_init(&T.out);

    char slave[128];
    T.master = open_pty(slave, sizeof slave);
    if (T.master < 0) {
        fbdev_close(&T.fb);
        return -1;
    }
    struct winsize ws = {.ws_row = (unsigned short)T.rows, .ws_col = (unsigned short)T.cols};
    ioctl(T.master, TIOCSWINSZ, &ws);
    redraw_all();

    char hostpid[32];
    snprintf(hostpid, sizeof hostpid, "%d", (int)getpid());
    T.child = fork();
    if (T.child < 0) return -1;
    if (T.child == 0) {
        setsid();
        int s = open(slave, O_RDWR);
        if (s < 0) _exit(127);
        ioctl(s, TIOCSCTTY, 0);
        dup2(s, 0);
        dup2(s, 1);
        dup2(s, 2);
        if (s > 2) close(s);
        kbd_close();
        fbdev_close(&T.fb);
        setenv("TERM", "xterm-256color", 1);
        setenv("ZEROLINK_FB_HOST", hostpid, 1);
        if (!utf8_locale()) setenv("LC_ALL", "C.UTF-8", 1);
        _exit(child(arg));
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {0};
    sa.sa_handler = on_usr1;
    sigaction(SIGUSR1, &sa, NULL);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    int auto_fb = !strcmp(T.fbwant, "auto") && !getenv("ZEROLINK_FB_FILE");
    int was_external = fbdev_external_connected();
    long long next_hotplug = now_ms() + HOTPLUG_MS;
    int status = 0;

    for (;;) {
        if (g_term) {
            stop_child();
            break;
        }
        if (g_reload) {
            g_reload = 0;
            layout();
            apply_size();
        }
        struct pollfd p[9];
        int n = 0;
        p[n++] = (struct pollfd){.fd = T.master, .events = POLLIN};
        for (int i = 0; i < kbd_count() && n < 9; i++) p[n++] = (struct pollfd){.fd = kbd_fd(i), .events = POLLIN};
        int timeout = (int)(next_hotplug - now_ms()); /* keyboards and monitors, every 2 s */
        int kt = kbd_timeout_ms();
        if (kt >= 0 && (timeout < 0 || kt < timeout)) timeout = kt;
        if (timeout < 0) timeout = 0;
        int r = poll(p, (nfds_t)n, timeout);
        if (r < 0 && errno != EINTR) break;

        if (r > 0 && (p[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            char buf[8192];
            ssize_t got = read(T.master, buf, sizeof buf);
            if (got > 0) {
                vterm_input_write(T.vt, buf, (size_t)got);
                vterm_screen_flush_damage(T.vs);
                if (T.overlay) { /* keep the banner on top of new output */
                    T.overlay = 0;
                    show_overlay(1);
                }
            } else if (got == 0 || (errno != EINTR && errno != EAGAIN)) {
                break; /* the UI exited */
            }
        }
        for (int i = n - 1; r > 0 && i >= 1; i--) { /* backwards: kbd_remove() shifts */
            if (!(p[i].revents & POLLIN)) {
                if (p[i].revents & (POLLHUP | POLLERR | POLLNVAL)) kbd_remove(i - 1); /* unplugged */
                continue;
            }
            kbev_t ev[32];
            int k = kbd_read(i - 1, ev, 32);
            for (int j = 0; j < k; j++) {
                if (ev[j].key == KB_ESC_HOLDING) {
                    show_overlay(1);
                    continue;
                }
                if (ev[j].key == KB_ESC) show_overlay(0);
                send_key(&ev[j]);
            }
        }
        kbev_t hold;
        if (kbd_tick(&hold)) {
            stop_child();
            break;
        }
        flush_output();

        if (now_ms() >= next_hotplug) {
            next_hotplug = now_ms() + HOTPLUG_MS;
            kbd_rescan(); /* a USB keyboard plugged in */
            int ext = auto_fb ? fbdev_external_connected() : was_external;
            if (ext != was_external) { /* monitor plugged in or removed */
                was_external = ext;
                fbdev_t nfb;
                if (fbdev_open(&nfb, "auto") == 0) {
                    fbdev_close(&T.fb);
                    T.fb = nfb;
                    layout();
                    apply_size();
                }
            }
        }
    }

    if (T.child > 0) {
        int st = 0;
        if (waitpid(T.child, &st, 0) == T.child) status = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    }
    fbdev_fill(&T.fb, 0, 0, fbdev_width(&T.fb), fbdev_height(&T.fb), 0);
    vterm_free(T.vt);
    close(T.master);
    font_free(&T.font);
    kbd_close();
    fbdev_close(&T.fb);
    sb_free(&T.out);
    return status;
}

void fbterm_notify_settings(void)
{
    const char *h = getenv("ZEROLINK_FB_HOST");
    long pid;
    if (h && str_to_int(h, &pid) == 0 && pid > 1) kill((pid_t)pid, SIGUSR1);
}

int fbterm_active(void) { return getenv("ZEROLINK_FB_HOST") != NULL; }
