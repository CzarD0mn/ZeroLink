/* Serial ports and sound devices for the Settings pickers and the
 * automatic choices. Adapted from QSO-Zero's core/devices.c (same owner,
 * GPL-3.0-or-later).
 *
 * Everything is read from /dev/serial/by-id, /dev and /proc/asound under a
 * root directory: "" on a real system, a fake tree in the tests. The
 * ZEROLINK_DEVROOT environment variable sets it (dev_root()). */
#ifndef ZL_DEVICES_H
#define ZL_DEVICES_H

#define DEV_MAX 32

/* What a device is. */
enum { DEVK_AUTO, DEVK_SERIAL, DEVK_USB, DEVK_BUILTIN, DEVK_HDMI, DEVK_SOFT };

/* Audio scan filter: which kinds of sound device to look for. */
#define SCAN_USB 1u     /* USB sound cards: radio codecs, Digirig, SignaLink, AIOC */
#define SCAN_BUILTIN 2u /* the board's own codec (the CardputerZero's ES8388, Pi headphone jack) */
#define SCAN_HDMI 4u    /* HDMI audio (playback only) */
#define SCAN_SOFT 8u    /* sound-server and ALSA plugin devices: default, pipewire, pulse */
#define SCAN_DEFAULT SCAN_USB

typedef struct {
    char value[128]; /* what goes in the config ("auto" for the automatic choice) */
    char label[48];  /* short name: /dev/ttyUSB0, QMX (input), ... */
    char desc[96];   /* what it is */
    int kind;        /* DEVK_* */
} dev_opt_t;

const char *dev_root(void);

/* Serial ports: "auto" first (if auto_desc is set), then /dev/serial/by-id
 * links (value = the by-id path, so the choice survives ttyUSB
 * renumbering; label = the /dev/ttyUSB# / ttyACM# it points to), then any
 * other ttyUSB / ttyACM. */
int dev_serial_list(const char *root, const char *auto_desc, dev_opt_t *o, int max);
/* All by-id ports matching the '|'-separated hints, most likely CAT port
 * first (an "@ifNN" token names the radio's CAT interface). */
int dev_serial_candidates(const char *root, const char *hints, char out[][160], int max);
/* Automatic CAT port: the best candidate, else `def` if it exists, else the
 * first ttyUSB/ttyACM. 0 and the path in out, -1 if nothing (out = def). */
int dev_serial_auto(const char *root, const char *hints, const char *def, char *out, int outsz);

/* Sound devices of one direction (capture=1: Audio in, 0: Audio out), as
 * plughw:CARD=<id>,DEV=<n>, limited to the SCAN_* kinds in `scan`. "auto"
 * first (if auto_desc is set), then USB, built-in, HDMI, software. */
int dev_audio_list(const char *root, int capture, unsigned scan, const char *auto_desc, dev_opt_t *o, int max);
/* Software devices from `aplay -L` / `arecord -L` output (tests feed text). */
int dev_soft_parse(const char *text, int capture, dev_opt_t *o, int n, int max);
/* Automatic choice: the best USB sound device of that direction. hints
 * ('|'-separated card names) and prefer_card (a card id, e.g. the input's
 * for the output) raise the score. 0 and out, or -1 if there is none. */
int dev_audio_auto(const char *root, const char *hints, int capture, const char *prefer_card, char *out, int outsz);
/* Is this configured device (plughw:CARD=X[,DEV=n]) plugged in? 1 when it
 * can't tell (plughw:1,0, default, ...). */
int dev_audio_present(const char *root, const char *value, int capture);
/* Card id out of plughw:CARD=<id>[,DEV=n] ("" if none). */
void dev_audio_card(const char *value, char *out, int outsz);
/* Short display name: by-id path -> ttyUSB0, plughw:CARD=QMX,DEV=0 -> QMX. */
void dev_short_name(const char *root, const char *value, char *out, int outsz);

/* "usb,builtin" <-> SCAN_* bits */
unsigned dev_scan_parse(const char *s);
void dev_scan_format(unsigned scan, char *out, int outsz);

#endif
