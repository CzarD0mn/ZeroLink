/* Listen on the frequency before a modem transmits (see busy.h for how
 * data is told from voice). It runs before the modem is started, because
 * the modem then owns the sound card; so it works alike for ARDOP, Mercury
 * and packet. Receives only: nothing here keys the radio. */
#ifndef ZL_LISTEN_H
#define ZL_LISTEN_H

#include <stddef.h>

#include "busy.h"
#include "config.h"
#include "mixer.h"

typedef struct {
    meter_t m;
    busy_t b;
    int need_s;             /* clear seconds wanted */
    long long started_ms, last_ms; /* opened, and last samples */
    long long bytes;
} listen_t;

/* Open the input. 0, or -1 with a reason in msg. */
int listen_open(listen_t *l, const config_t *c, char *msg, size_t n);
/* Read what's there. 1 = clear for long enough, 0 = not yet, -1 = the
 * input stopped or never gave any sound (reason in msg). */
int listen_poll(listen_t *l, char *msg, size_t n);
void listen_close(listen_t *l);

/* Get the radio ready to hear the channel: stop the sound modems, start
 * rig control, set the data mode (HF) and tune to khz ("" = leave it).
 * *was_hz gets the old frequency when it was changed, else 0. What was done
 * or the reason it failed goes to msg. */
int listen_prepare(config_t *c, int hf, const char *khz, long long *was_hz, char *msg, size_t n);
/* Put the radio back on was_hz (no-op for 0). */
void listen_restore(const config_t *c, long long was_hz);

#endif
