/* Framebuffer mode: how ZeroLink runs on the CardputerZero.
 *
 * Apps started by the CardputerZero launcher get the LCD framebuffer
 * (APPLAUNCH_LINUX_FBDEV_DEVICE) and the keyboard devices, not a terminal.
 * fbterm_run() is a small built-in terminal for that case: it opens the
 * framebuffer (HDMI when a monitor is connected, else the LCD), the evdev
 * keyboards (with the keypad's Sym layer), picks a console font sized for
 * the screen, and runs the normal ZeroLink UI in a pty through libvterm.
 * Plugging in or removing a monitor is noticed within two seconds and the
 * UI re-lays out for the new size, the way QSO-Zero switches layouts.
 *
 * Everywhere else (SSH, the uConsole's console or terminal) this is not used. */
#ifndef ZL_FBTERM_H
#define ZL_FBTERM_H

/* Choose the font size and integer scale for a screen of w x h pixels.
 * external: a monitor (aim for >= 100x30 cells, else >= 80x24);
 * otherwise the LCD, using lcd_pref ("6x12" or "8x16").
 * pref_ext: "auto" or a size name to force on a monitor.
 * Sets *size (index into FONT_SIZE_NAMES) and *scale. */
void fbterm_pick(int w, int h, int external, const char *lcd_pref, const char *pref_ext, int *size,
                 int *scale);

/* Run child(arg) inside the framebuffer terminal; returns the exit status,
 * or -1 if no framebuffer could be opened (child not run). fbdev: "auto" or
 * a device path; kbdev: "auto" or one input device. */
int fbterm_run(const char *fbdev, const char *kbdev, int (*child)(void *), void *arg);

/* In the UI process: ask the host (if any) to reload its font settings. */
void fbterm_notify_settings(void);
/* 1 if this process runs inside the framebuffer terminal. */
int fbterm_active(void);

#endif
