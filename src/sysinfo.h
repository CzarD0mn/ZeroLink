/* Hardware and OS queries: sound cards, serial/HID ports, tool versions,
 * displays and console fonts. */
#ifndef ZL_SYSINFO_H
#define ZL_SYSINFO_H

#include "util.h"

typedef struct {
    int card, dev;
    char name[128];
} audiodev_t;

int parse_aplay_list(const char *text, audiodev_t **out);
int capture_devices(audiodev_t **out);
int playback_devices(audiodev_t **out);
void audiodev_alsa(const audiodev_t *d, char *out, size_t n); /* plughw:C,D */
int serial_ports(strv *out);
int hidraw_devices(strv *out);
char *tool_version(const char *binary); /* malloc'd, NULL if missing */

/* Hamlib's model numbers in `rigctld -l` output; returns how many. */
int hamlib_parse_list(const char *text, int *models, int max);
/* Does the installed rigctld know this Hamlib model? 1 yes, 0 no, -1 can't
 * tell (no rigctld, or it listed nothing). The list is read once and read
 * again when rigctld changes (or after hamlib_forget()). */
int hamlib_has_model(int model);
void hamlib_forget(void);

/* External displays: number of connected HDMI/DP/composite connectors
 * reported under /sys/class/drm (0 if none or unknown). */
int external_displays(char *names, size_t n);
/* Running on a Linux virtual console (where setfont works)? */
/* "/dev/fb1  fb_st7789v  320x170  16 bpp" for each framebuffer. */
int framebuffers(strv *out);
/* Names of keyboard-like input devices (the CardputerZero keypad marked). */
int keyboards(strv *out);

#endif
