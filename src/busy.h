/* Listen before transmitting: is the frequency in use by a digital signal?
 *
 * The modems can't answer that. ardopcf and Mercury have energy detectors,
 * which voice trips as easily as data, and Dire Wolf only notices packet.
 * So ZeroLink listens itself, before the modem opens the sound card, and
 * tells data from voice by how the sound behaves:
 *
 *   data    a level that stays put while it is on (FSK, PSK, OFDM), or a
 *           narrow signal that stays on one pitch (CW, PSK31)
 *   voice   a level that jumps from syllable to syllable over a wide band
 *   carrier one steady tone: a birdie or a tune-up, not traffic
 *
 * Only data counts as busy. A wide signal that fills the whole passband
 * looks like noise; it is noticed when it starts, not if it was already on. */
#ifndef ZL_BUSY_H
#define ZL_BUSY_H

#include <stddef.h>

#include "config.h"

#define BUSY_RATE 12000 /* samples/s, what meter_open() records */
#define BUSY_N 512      /* FFT size: 43 ms, 23 Hz a bin */
#define BUSY_HOP 256
#define BUSY_BIN0 9     /* 211 Hz */
#define BUSY_BANDS 30   /* of 4 bins (94 Hz) each, up to 3000 Hz */
#define BUSY_WIN 72     /* frames looked at together: 1.5 s */

typedef enum { HEAR_QUIET, HEAR_CARRIER, HEAR_VOICE, HEAR_DATA } hear_t;

typedef struct {
    float in[BUSY_N];
    int fill;
    float bin[BUSY_WIN][BUSY_BANDS * 4]; /* power, a ring of frames */
    float tot[BUSY_WIN];                 /* dB over the whole passband */
    long frames;
    float held_db;   /* level of a wide signal seen starting, while it lasts */
    float before_db;
    int held;        /* frames it has lasted, 0 = none */
    int run;         /* looks in a row that heard data; below 0 after voice */
    hear_t now;
    int hz, width;   /* where the data is: centre and width */
    long data_frame; /* last frame with data, -1 = never */
    long voice_frame;
} busy_t;

void busy_init(busy_t *b);
void busy_feed(busy_t *b, const short *s, size_t n);
double busy_seconds(const busy_t *b);       /* listened so far */
double busy_clear_seconds(const busy_t *b); /* since data was last heard (or since the start) */
/* "data signal at 1500 Hz, 500 Hz wide", "voice (not waiting for it)", ... */
void busy_describe(const busy_t *b, char *out, size_t n);

#define BUSY_CLEAR_MIN 6 /* shorter can fall in the gap before a signal is recognized */
#define BUSY_CLEAR_MAX 60
int busy_wait_on(const config_t *c);     /* busy.wait, on by default */
int busy_clear_needed(const config_t *c); /* busy.clear_seconds */

#endif
