/* Sound-card levels through ALSA's simple mixer (amixer), and a peak meter
 * on the capture device (arecord). USB radio interfaces (CM108/CM119,
 * Digirig, the radios' own codecs) expose a capture control ("Mic",
 * "Capture"), a playback control ("Speaker", "PCM") and often an
 * "Auto Gain Control" switch that fights a set level.
 *
 * Settings: audio.in_level / audio.out_level, 0..100 %, or -1 to leave the
 * card as it is. They're applied when a sound modem starts, so another
 * radio (another profile) gets its own levels back. */
#ifndef ZL_MIXER_H
#define ZL_MIXER_H

#include <stddef.h>
#include <sys/types.h>

#include "config.h"

typedef struct {
    char name[64];
    int index;
    int pvol, cvol;   /* has a playback / capture volume */
    int ppct, cpct;   /* current level in %, -1 if unknown */
    int agc;          /* an automatic gain control switch */
    int agc_on;
} mixctl_t;

/* `amixer -c CARD scontents` -> controls (malloc'd). Returns the count. */
int mixer_parse(const char *text, mixctl_t **out);
/* The control to use for input (capture=1) or output; -1 if none. Never a
 * capture source's playback side (that's the monitor loopback). */
int mixer_pick(const mixctl_t *c, int n, int capture);
/* The amixer -c argument for an ALSA device: plughw:CARD=X,DEV=0 -> "X",
 * plughw:1,0 -> "1". "" if it can't tell. */
void mixer_card(const char *dev, char *out, size_t n);

/* Read a card's controls (runs amixer). -1 when amixer is missing. */
int mixer_read(const char *card, mixctl_t **out);
/* Set the chosen input or output control to pct %; the input also gets
 * capture switched on and AGC off. 0, or -1 with a reason in msg. */
int mixer_set(const char *card, int capture, int pct, char *msg, size_t n);
/* Apply audio.in_level / audio.out_level to the configured devices. Writes
 * what it did (or why not) to msg. 0 if nothing failed. */
int mixer_apply(const config_t *c, char *msg, size_t n);

#define LEVEL_UNSET (-1)
int cfg_level(const config_t *c, int capture); /* -1 or 0..100 */

/* Peak meter: arecord on the capture device, read without blocking. */
typedef struct {
    pid_t pid;
    int fd;
    int peak;         /* highest |sample| since the last meter_take */
    int clips;        /* samples at full scale since the last meter_take */
    long long bytes;
    char err[160];
    void (*sink)(void *arg, const short *s, size_t n); /* gets the samples too, if set after meter_open */
    void *sink_arg;
} meter_t;
int meter_open(meter_t *m, const char *dev); /* 0, or -1 with m->err */
void meter_read(meter_t *m);                  /* drain what's there */
void meter_close(meter_t *m);
/* Feed samples (tested without a sound card). */
void meter_feed(meter_t *m, const short *s, size_t n);
/* dBFS of a peak (0 = full scale); -99 for silence. Whole dB. */
int peak_dbfs(int peak);

#endif
