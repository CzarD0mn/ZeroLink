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

/* External displays: number of connected HDMI/DP/composite connectors
 * reported under /sys/class/drm (0 if none or unknown). */
int external_displays(char *names, size_t n);
/* Running on a Linux virtual console (where setfont works)? */
int on_linux_console(void);

#define FONT_COUNT 4
extern const char *const FONT_SIZES[FONT_COUNT];  /* "6x12", "8x16", ... */
extern const char *const FONT_LABELS[FONT_COUNT];
/* Apply a Terminus console font by size; 0 on success. */
int set_console_font(const char *size, char *msg, size_t n);

#endif
