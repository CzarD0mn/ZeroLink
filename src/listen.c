#define _GNU_SOURCE
#include "listen.h"

#include <stdio.h>
#include <string.h>

#include "modems.h"
#include "rigctl.h"
#include "util.h"

#define NO_SOUND_MS 5000

static void feed(void *arg, const short *s, size_t n) { busy_feed(arg, s, n); }

int listen_open(listen_t *l, const config_t *c, char *msg, size_t n)
{
    memset(l, 0, sizeof *l);
    l->m.fd = -1;
    char dev[128];
    if (audio_device(c, 1, dev, sizeof dev) < 0) {
        snprintf(msg, n, "no USB sound card is plugged in, and Audio in is automatic");
        return -1;
    }
    if (meter_open(&l->m, dev) < 0) {
        snprintf(msg, n, "%s", l->m.err);
        return -1;
    }
    busy_init(&l->b);
    l->m.sink = feed;
    l->m.sink_arg = &l->b;
    l->need_s = busy_clear_needed(c);
    l->started_ms = l->last_ms = now_ms();
    return 0;
}

int listen_poll(listen_t *l, char *msg, size_t n)
{
    meter_read(&l->m);
    if (l->m.bytes != l->bytes) {
        l->bytes = l->m.bytes;
        l->last_ms = now_ms();
    }
    if (l->m.fd < 0) {
        snprintf(msg, n, "%s", l->m.err);
        return -1;
    }
    if (now_ms() - l->last_ms > NO_SOUND_MS) {
        snprintf(msg, n, "the sound card gives no sound");
        return -1;
    }
    return busy_clear_seconds(&l->b) >= l->need_s;
}

void listen_close(listen_t *l) { meter_close(&l->m); }

int listen_prepare(config_t *c, int hf, const char *khz, long long *was_hz, char *msg, size_t n)
{
    char tmp[256];
    *was_hz = 0;
    for (int i = 0; i < SVC_AUDIO_COUNT; i++) /* a modem holds the sound card */
        if (svc_pid(i)) svc_stop(i, tmp, sizeof tmp);
    if (cfg_level(c, 1) != LEVEL_UNSET) mixer_apply(c, tmp, sizeof tmp);
    int rc = rig_tune(c, khz, hf, was_hz, msg, n);
    if (rc == 1) snprintf(msg, n, "the frequency the radio is on");
    return rc < 0 ? -1 : 0;
}

void listen_restore(const config_t *c, long long was_hz)
{
    if (was_hz <= 0 || !svc_pid(SVC_RIG)) return;
    if (rig_open((int)cfg_int(c, "rig.port", 4532), 1000) == 0) rig_set_freq(was_hz);
    rig_close();
}
