#define _GNU_SOURCE
#include "kbd.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define MAXDEV 8
static int g_fd[MAXDEV], g_builtin[MAXDEV], g_n;
static char g_names[MAXDEV][64], g_paths[MAXDEV][32];
static int g_auto;
static char g_sym[KEY_MAX + 1];
static int g_keymap_from_file;
static int g_mods;
static int g_esc_down, g_esc_fired;
static long long g_esc_t0;

/* The stock keymap's 32 entries, used if the file is missing. */
static const struct {
    unsigned char code;
    char ch;
} ZERO_SYM[] = {
    {26, '!'}, {27, '@'}, {39, '#'}, {40, '$'}, {41, '%'}, {43, '^'}, {51, '&'}, {52, '*'},
    {53, '('}, {94, ')'}, {55, '~'}, {69, '`'}, {70, '_'}, {71, '-'}, {72, '+'}, {73, '='},
    {74, '['}, {75, ']'}, {76, '{'}, {77, '}'}, {79, ';'}, {80, ':'}, {81, '\''}, {82, '"'},
    {83, '<'}, {85, '>'}, {86, '\\'}, {89, '|'}, {90, ','}, {91, '.'}, {92, '/'}, {93, '?'},
};

/* US layout: USB keyboards, and the keypad's letters and digits. */
static const char LO[KEY_SLASH + 1] = {
    [KEY_1] = '1', [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4', [KEY_5] = '5', [KEY_6] = '6',
    [KEY_7] = '7', [KEY_8] = '8', [KEY_9] = '9', [KEY_0] = '0', [KEY_MINUS] = '-', [KEY_EQUAL] = '=',
    [KEY_Q] = 'q', [KEY_W] = 'w', [KEY_E] = 'e', [KEY_R] = 'r', [KEY_T] = 't', [KEY_Y] = 'y',
    [KEY_U] = 'u', [KEY_I] = 'i', [KEY_O] = 'o', [KEY_P] = 'p', [KEY_LEFTBRACE] = '[', [KEY_RIGHTBRACE] = ']',
    [KEY_A] = 'a', [KEY_S] = 's', [KEY_D] = 'd', [KEY_F] = 'f', [KEY_G] = 'g', [KEY_H] = 'h',
    [KEY_J] = 'j', [KEY_K] = 'k', [KEY_L] = 'l', [KEY_SEMICOLON] = ';', [KEY_APOSTROPHE] = '\'',
    [KEY_GRAVE] = '`', [KEY_BACKSLASH] = '\\', [KEY_Z] = 'z', [KEY_X] = 'x', [KEY_C] = 'c',
    [KEY_V] = 'v', [KEY_B] = 'b', [KEY_N] = 'n', [KEY_M] = 'm', [KEY_COMMA] = ',', [KEY_DOT] = '.',
    [KEY_SLASH] = '/',
};
static const char HI[KEY_SLASH + 1] = {
    [KEY_1] = '!', [KEY_2] = '@', [KEY_3] = '#', [KEY_4] = '$', [KEY_5] = '%', [KEY_6] = '^',
    [KEY_7] = '&', [KEY_8] = '*', [KEY_9] = '(', [KEY_0] = ')', [KEY_MINUS] = '_', [KEY_EQUAL] = '+',
    [KEY_LEFTBRACE] = '{', [KEY_RIGHTBRACE] = '}', [KEY_SEMICOLON] = ':', [KEY_APOSTROPHE] = '"',
    [KEY_GRAVE] = '~', [KEY_BACKSLASH] = '|', [KEY_COMMA] = '<', [KEY_DOT] = '>', [KEY_SLASH] = '?',
};

static const struct {
    const char *name;
    char ch;
} KEYSYMS[] = {
    {"exclam", '!'}, {"at", '@'}, {"numbersign", '#'}, {"dollar", '$'}, {"percent", '%'},
    {"asciicircum", '^'}, {"ampersand", '&'}, {"asterisk", '*'}, {"parenleft", '('}, {"parenright", ')'},
    {"asciitilde", '~'}, {"grave", '`'}, {"underscore", '_'}, {"minus", '-'}, {"plus", '+'}, {"equal", '='},
    {"bracketleft", '['}, {"bracketright", ']'}, {"braceleft", '{'}, {"braceright", '}'},
    {"semicolon", ';'}, {"colon", ':'}, {"apostrophe", '\''}, {"quotedbl", '"'}, {"less", '<'},
    {"greater", '>'}, {"backslash", '\\'}, {"bar", '|'}, {"comma", ','}, {"period", '.'},
    {"slash", '/'}, {"question", '?'}, {"space", ' '},
    {"zero", '0'}, {"one", '1'}, {"two", '2'}, {"three", '3'}, {"four", '4'},
    {"five", '5'}, {"six", '6'}, {"seven", '7'}, {"eight", '8'}, {"nine", '9'},
};

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static char keysym_char(const char *name)
{
    if (name[0] && !name[1] && isgraph((unsigned char)name[0])) return name[0];
    for (size_t i = 0; i < sizeof KEYSYMS / sizeof *KEYSYMS; i++)
        if (!strcmp(KEYSYMS[i].name, name)) return KEYSYMS[i].ch;
    return 0;
}

/* "keycode 43 = asciicircum   # ..." -> g_sym[43] = '^'. Lines with a
 * modifier prefix (shift, altgr, ...) and codes that just give the normal US
 * character are left to the regular handling, so Shift keeps working. */
int kbd_load_keymap(const char *path)
{
    memset(g_sym, 0, sizeof g_sym);
    g_keymap_from_file = 0;
    FILE *f = path ? fopen(path, "r") : NULL;
    int n = 0;
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            char *hash = strchr(line, '#');
            if (hash) *hash = 0;
            char *p = line;
            while (isspace((unsigned char)*p)) p++;
            if (!strncmp(p, "plain", 5)) p += 5;
            while (isspace((unsigned char)*p)) p++;
            int code;
            char name[64];
            if (sscanf(p, "keycode %d = %63s", &code, name) != 2 || code < 0 || code > KEY_MAX) continue;
            char c = keysym_char(name);
            if (!c) continue;
            if (code <= KEY_SLASH && LO[code] && LO[code] == tolower((unsigned char)c)) continue;
            g_sym[code] = c;
            n++;
        }
        fclose(f);
    }
    if (n) {
        g_keymap_from_file = 1;
        return n;
    }
    for (size_t i = 0; i < sizeof ZERO_SYM / sizeof *ZERO_SYM; i++) g_sym[ZERO_SYM[i].code] = ZERO_SYM[i].ch;
    return 0;
}

int kbd_keymap_from_file(void) { return g_keymap_from_file; }

int kbd_translate(int code, int builtin, int mods, kbev_t *ev)
{
    ev->mods = mods;
    ev->ch = 0;
    if (builtin && code >= 0 && code <= KEY_MAX && g_sym[code]) { /* a Sym symbol */
        ev->key = KB_CHAR;
        ev->ch = g_sym[code];
        return 1;
    }
    switch (code) {
    case KEY_ENTER: case KEY_KPENTER: ev->key = KB_ENTER; return 1;
    case KEY_BACKSPACE: ev->key = KB_BKSP; return 1;
    case KEY_TAB: ev->key = KB_TAB; return 1;
    case KEY_ESC: ev->key = KB_ESC; return 1;
    case KEY_UP: ev->key = KB_UP; return 1;
    case KEY_DOWN: ev->key = KB_DOWN; return 1;
    case KEY_LEFT: ev->key = KB_LEFT; return 1;
    case KEY_RIGHT: ev->key = KB_RIGHT; return 1;
    case KEY_PAGEUP: ev->key = KB_PGUP; return 1;
    case KEY_PAGEDOWN: ev->key = KB_PGDN; return 1;
    case KEY_HOME: ev->key = KB_HOME; return 1;
    case KEY_END: ev->key = KB_END; return 1;
    case KEY_DELETE: ev->key = KB_DEL; return 1;
    case KEY_INSERT: ev->key = KB_INS; return 1;
    case KEY_F1: ev->key = KB_F1; return 1;
    case KEY_F2: ev->key = KB_F2; return 1;
    case KEY_F3: ev->key = KB_F3; return 1;
    case KEY_F4: ev->key = KB_F4; return 1;
    case KEY_F5: ev->key = KB_F5; return 1;
    case KEY_SPACE: ev->key = KB_CHAR; ev->ch = ' '; return 1;
    }
    if (code >= 0 && code <= KEY_SLASH && LO[code]) {
        char c = (mods & KB_SHIFT) && HI[code] ? HI[code] : LO[code];
        if ((mods & KB_SHIFT) && c >= 'a' && c <= 'z') c = (char)(c - 32);
        ev->key = KB_CHAR;
        ev->ch = c;
        return 1;
    }
    return 0;
}

int kbd_is_builtin_name(const char *name)
{
    char l[64];
    size_t i = 0;
    for (; name[i] && i < sizeof l - 1; i++) l[i] = (char)tolower((unsigned char)name[i]);
    l[i] = 0;
    return strstr(l, "tca8418") || strstr(l, "m5stack") || strstr(l, "cardputer");
}

#define BITS_PER_LONG (sizeof(long) * 8)
#define TESTBIT(b, a) ((a[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1)

static int is_keyboard(int fd)
{
    unsigned long ev[EV_MAX / BITS_PER_LONG + 1] = {0}, keys[KEY_MAX / BITS_PER_LONG + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(0, sizeof ev), ev) < 0 || !TESTBIT(EV_KEY, ev)) return 0;
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0) return 0;
    return TESTBIT(KEY_A, keys) && TESTBIT(KEY_ENTER, keys);
}

static void add_dev(int fd, const char *path)
{
    snprintf(g_paths[g_n], sizeof g_paths[0], "%s", path);
    g_names[g_n][0] = 0;
    if (ioctl(fd, EVIOCGNAME(sizeof g_names[0]), g_names[g_n]) < 0) g_names[g_n][0] = 0;
    /* A device with no name (or a test FIFO) on a CardputerZero image is its keypad. */
    g_builtin[g_n] = g_names[g_n][0] ? kbd_is_builtin_name(g_names[g_n]) : g_keymap_from_file;
    g_fd[g_n++] = fd;
}

int kbd_open(const char *dev)
{
    const char *km = getenv("ZEROLINK_KEYMAP");
    kbd_load_keymap(km ? km : KBD_KEYMAP);
    g_n = 0;
    g_mods = 0;
    g_esc_down = 0;
    if (dev && *dev && strcmp(dev, "auto")) {
        int fd = open(dev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) add_dev(fd, dev);
        g_auto = 0;
        return g_n;
    }
    g_auto = 1;
    kbd_rescan();
    return g_n;
}

int kbd_rescan(void)
{
    if (!g_auto) return 0;
    DIR *d = opendir("/dev/input");
    if (!d) return 0;
    int added = 0;
    struct dirent *e;
    while ((e = readdir(d)) && g_n < MAXDEV) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[32];
        snprintf(p, sizeof p, "/dev/input/%.20s", e->d_name);
        int known = 0;
        for (int i = 0; i < g_n; i++) known |= !strcmp(g_paths[i], p);
        if (known) continue;
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (is_keyboard(fd)) {
            add_dev(fd, p);
            added++;
        } else {
            close(fd);
        }
    }
    closedir(d);
    return added;
}

void kbd_remove(int i)
{
    if (i < 0 || i >= g_n) return;
    close(g_fd[i]);
    for (int k = i; k < g_n - 1; k++) {
        g_fd[k] = g_fd[k + 1];
        g_builtin[k] = g_builtin[k + 1];
        memcpy(g_names[k], g_names[k + 1], sizeof g_names[0]);
        memcpy(g_paths[k], g_paths[k + 1], sizeof g_paths[0]);
    }
    g_n--;
    g_mods = 0; /* a modifier may have been held on the removed keyboard */
}

void kbd_close(void)
{
    for (int i = 0; i < g_n; i++) close(g_fd[i]);
    g_n = 0;
}

int kbd_count(void) { return g_n; }
int kbd_fd(int i) { return i >= 0 && i < g_n ? g_fd[i] : -1; }
const char *kbd_name(int i) { return i >= 0 && i < g_n ? (g_names[i][0] ? g_names[i] : "?") : ""; }
int kbd_builtin(int i) { return i >= 0 && i < g_n ? g_builtin[i] : 0; }

int kbd_read(int i, kbev_t *out, int max)
{
    int n = 0;
    struct input_event e;
    while (n < max && read(g_fd[i], &e, sizeof e) == (ssize_t)sizeof e) {
        if (e.type != EV_KEY) continue;
        int m = 0;
        switch (e.code) {
        case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: m = KB_SHIFT; break;
        case KEY_LEFTCTRL: case KEY_RIGHTCTRL: m = KB_CTRL; break;
        case KEY_LEFTALT: case KEY_RIGHTALT: m = KB_ALT; break;
        case KEY_FN: continue; /* the driver already turned fn+key into the real key */
        }
        if (m) {
            if (e.value) g_mods |= m;
            else g_mods &= ~m;
            continue;
        }
        if (e.code == KEY_ESC) {
            if (e.value == 1 && !g_esc_down) {
                g_esc_down = 1;
                g_esc_fired = 0;
                g_esc_t0 = mono_ms();
                out[n++] = (kbev_t){.key = KB_ESC_HOLDING, .mods = g_mods};
            } else if (e.value == 0 && g_esc_down) {
                g_esc_down = 0;
                if (!g_esc_fired) out[n++] = (kbev_t){.key = KB_ESC, .mods = g_mods};
            }
            continue; /* autorepeat while held */
        }
        if (e.value == 0) continue; /* release */
        kbev_t ev;
        if (kbd_translate(e.code, g_builtin[i], g_mods, &ev)) out[n++] = ev; /* press or autorepeat */
    }
    return n;
}

int kbd_tick(kbev_t *ev)
{
    if (g_esc_down && !g_esc_fired && mono_ms() - g_esc_t0 >= KB_ESC_HOLD_MS) {
        g_esc_fired = 1;
        *ev = (kbev_t){.key = KB_ESC_HOLD, .mods = g_mods};
        return 1;
    }
    return 0;
}

int kbd_timeout_ms(void)
{
    if (!g_esc_down || g_esc_fired) return -1;
    long long left = KB_ESC_HOLD_MS - (mono_ms() - g_esc_t0);
    return left < 0 ? 0 : (int)left;
}
