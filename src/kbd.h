/* Keyboard input from Linux evdev, for the framebuffer mode on the
 * CardputerZero (the launcher gives apps no terminal).
 *
 * The CardputerZero's TCA8418 keypad sends every Sym symbol as its own key
 * code (43 = '^', 53 = '(', 92 = '/', ...), as defined by the stock console
 * keymap /usr/share/keymaps/tca8418_keypad_m5stack_keymap.map. That map is
 * read here (with the same 32 entries built in as a fallback) and applied
 * ONLY to the built-in keypad; USB keyboards keep the US layout.
 * fn+F/X/Z/C arrive as real arrow keys and fn+L/M as PgUp/PgDn.
 *
 * Esc follows the launcher convention: a short press is "back" (delivered
 * on release), holding it for a second exits the app. */
#ifndef ZL_KBD_H
#define ZL_KBD_H

enum {
    KB_NONE = 0, KB_CHAR, KB_ENTER, KB_BKSP, KB_TAB, KB_ESC, KB_UP, KB_DOWN, KB_LEFT, KB_RIGHT,
    KB_PGUP, KB_PGDN, KB_HOME, KB_END, KB_DEL, KB_INS, KB_F1, KB_F2, KB_F3, KB_F4, KB_F5,
    KB_ESC_HOLDING, /* Esc went down: show "hold esc to exit" */
    KB_ESC_HOLD,    /* Esc held for KB_ESC_HOLD_MS: exit */
};
#define KB_ESC_HOLD_MS 1000
#define KB_SHIFT 1
#define KB_CTRL 2
#define KB_ALT 4

typedef struct {
    int key;  /* KB_* */
    int ch;   /* KB_CHAR: the character (ASCII) */
    int mods; /* KB_SHIFT | KB_CTRL | KB_ALT */
} kbev_t;

#define KBD_KEYMAP "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map"

/* Read the keypad's Sym keymap; returns entries read from the file
 * (0 = file missing, built-in table used). */
int kbd_load_keymap(const char *path);
int kbd_keymap_from_file(void);
/* Translate one evdev key code (press) to an event. builtin = the code came
 * from the CardputerZero keypad. mods = KB_* modifiers held. 1 if it maps. */
int kbd_translate(int code, int builtin, int mods, kbev_t *ev);
int kbd_is_builtin_name(const char *name);

/* "auto" = every keyboard-like /dev/input/event*, else one device (or a FIFO
 * of struct input_event, for tests). Loads the keymap ($ZEROLINK_KEYMAP or
 * KBD_KEYMAP) first. Returns the number of devices opened. */
int kbd_open(const char *dev);
void kbd_close(void);
/* "auto" mode: open keyboards plugged in since (returns how many). */
int kbd_rescan(void);
/* Drop device i (unplugged: it reports POLLHUP/POLLERR). */
void kbd_remove(int i);
int kbd_count(void);
int kbd_fd(int i);
const char *kbd_name(int i);
int kbd_builtin(int i);
/* Device i is readable: read its events into out[] (at most max). */
int kbd_read(int i, kbev_t *out, int max);
/* Esc-hold timer: fills ev and returns 1 when the hold fires. */
int kbd_tick(kbev_t *ev);
/* Milliseconds until the hold timer needs a tick, or -1. */
int kbd_timeout_ms(void);

#endif
