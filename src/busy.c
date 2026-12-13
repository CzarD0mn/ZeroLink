#include "busy.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NBINS (BUSY_BANDS * 4)
#define HZ_PER_BIN ((float)BUSY_RATE / BUSY_N)
#define LOOK_EVERY 8     /* frames between looks: 0.17 s */
#define ACTIVE_DB 7.0f   /* a band this far over the quiet ones has a signal */
#define STEADY_DB 1.6f   /* level wobble of data while it's on; voice is above */
#define SURE_DB 2.3f     /* wobble that can only be voice; between is either */
#define DATA_LOOKS 3     /* looks in a row that make it data... */
#define VOICE_BAR -6     /* ...and up to this many more right after voice */
#define MIN_ON 16        /* frames of signal needed to judge it: 0.34 s */

static float to_db(float p) { return 10.0f * log10f(p + 1e-3f); }

void busy_init(busy_t *b)
{
    memset(b, 0, sizeof *b);
    b->data_frame = b->voice_frame = -1;
}

/* In-place radix-2 FFT. */
static void fft(float *re, float *im, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float a = -2.0f * (float)M_PI / (float)len;
        for (int k = 0; k < len / 2; k++) {
            float wr = cosf(a * (float)k), wi = sinf(a * (float)k);
            for (int i = k; i < n; i += len) {
                int j = i + len / 2;
                float xr = re[j] * wr - im[j] * wi, xi = re[j] * wi + im[j] * wr;
                re[j] = re[i] - xr;
                im[j] = im[i] - xi;
                re[i] += xr;
                im[i] += xi;
            }
        }
    }
}

/* Frame i of the window, 0 = oldest. */
static int slot(const busy_t *b, int i) { return (int)((b->frames - BUSY_WIN + i) % BUSY_WIN); }

/* The wobble (dB, RMS) of a level while it is on, slow fading taken out,
 * over runs of at least MIN_ON frames. -1 if it was never on that long. */
static float wobble(const float *db, const char *on, int *on_frames)
{
    double sum = 0;
    int n = 0;
    *on_frames = 0;
    for (int i = 0; i < BUSY_WIN;) {
        if (!on[i]) {
            i++;
            continue;
        }
        int e = i;
        while (e < BUSY_WIN && on[e]) e++;
        *on_frames += e - i;
        if (e - i >= MIN_ON) {
            int lo = i == 0 ? 0 : i + 2, hi = e == BUSY_WIN ? e : e - 2; /* not the edges */
            for (int k = lo; k < hi; k++) {
                int a = k - 12 < lo ? lo : k - 12, z = k + 13 > hi ? hi : k + 13;
                float m = 0;
                for (int q = a; q < z; q++) m += db[q];
                m = db[k] - m / (float)(z - a);
                sum += (double)(m * m);
                n++;
            }
        }
        i = e;
    }
    return n ? (float)sqrt(sum / n) : -1;
}

/* What is the signal in bands lo..hi (inclusive)? */
static hear_t judge(const busy_t *b, int lo, int hi, float ref, const float *mean, int *sure)
{
    float db[BUSY_WIN], cen[BUSY_WIN];
    char on[BUSY_WIN];
    int nb = (hi - lo + 1) * 4;
    float noise = ref * (float)nb, top = -200;
    for (int i = 0; i < BUSY_WIN; i++) {
        const float *p = b->bin[slot(b, i)] + lo * 4;
        float s = 0, c = 0;
        for (int k = 0; k < nb; k++) {
            s += p[k];
            c += p[k] * (float)k;
        }
        db[i] = to_db(s);
        cen[i] = c / (s + 1e-6f) * HZ_PER_BIN;
        if (db[i] > top) top = db[i];
    }
    /* On = over half way (in dB) from the noise to the signal's top. */
    float gate = (to_db(noise) + top) / 2;
    if (gate < top - 12) gate = top - 12;
    for (int i = 0; i < BUSY_WIN; i++) on[i] = db[i] > gate;
    int n_on;
    float w = wobble(db, on, &n_on);
    double m = 0, v = 0;
    for (int i = 0; i < BUSY_WIN; i++)
        if (on[i]) m += cen[i];
    m /= n_on ? n_on : 1;
    for (int i = 0; i < BUSY_WIN; i++)
        if (on[i]) v += (cen[i] - m) * (cen[i] - m);
    float drift = (float)sqrt(v / (n_on ? n_on : 1)); /* Hz the pitch moves */
    int width = hi - lo + 1;

    if (width <= 4 && n_on >= MIN_ON && drift < 4) {
        /* One pitch: a carrier if nothing ever changes, else CW or PSK31. */
        if (w >= 0 && w < 1.2f && drift < 4 && n_on == BUSY_WIN) return HEAR_CARRIER;
        return HEAR_DATA;
    }
    if (w >= 0 && w < STEADY_DB) {
        /* Steady and wide: data, if it has an edge. Plain noise that slopes
         * (a radio's audio response) has none. */
        for (int d = 2; d <= 3; d++) {
            if (lo - d >= 0 && to_db(mean[lo + 1 < BUSY_BANDS ? lo + 1 : lo]) - to_db(mean[lo - d]) > 6) return HEAR_DATA;
            if (hi + d < BUSY_BANDS && to_db(mean[hi > 0 ? hi - 1 : hi]) - to_db(mean[hi + d]) > 6) return HEAR_DATA;
        }
        return HEAR_QUIET;
    }
    if (w < 0 || w >= SURE_DB) *sure = 1;
    return HEAR_VOICE;
}

/* A wide signal starting: the whole passband jumps up at once and then
 * holds steady. (Noise coming back as the AGC recovers rises slowly.) */
static int wide_start(busy_t *b)
{
    float now = 0;
    for (int i = BUSY_WIN - 4; i < BUSY_WIN; i++) now += b->tot[slot(b, i)] / 4;
    if (b->held) {
        b->held += LOOK_EVERY;
        if (now < (b->held_db + b->before_db) / 2 || b->held * BUSY_HOP / BUSY_RATE > 45) b->held = 0;
        return b->held != 0;
    }
    for (int i = 8; i + 28 <= BUSY_WIN; i++) {
        float before = 0, after = 0, dev = 0, bdev = 0;
        for (int k = 0; k < 8; k++) before += b->tot[slot(b, i - 8 + k)] / 8;
        if (b->tot[slot(b, i + 3)] - before < 5) continue;
        for (int k = 3; k < 28; k++) after += b->tot[slot(b, i + k)] / 25;
        for (int k = 3; k < 28; k++) {
            float d = b->tot[slot(b, i + k)] - after;
            dev += d * d / 25;
        }
        for (int k = 0; k < 8; k++) {
            float d = b->tot[slot(b, i - 8 + k)] - before;
            bdev += d * d / 8;
        }
        if (after - before < 5 || sqrtf(dev) > 1.3f || sqrtf(bdev) > 1.5f) continue;
        b->before_db = before;
        b->held_db = after;
        if (now < (before + after) / 2) return 1; /* a short one, over already */
        b->held = 1;
        return 1;
    }
    return 0;
}

static void look(busy_t *b)
{
    float mean[BUSY_BANDS], sorted[BUSY_BANDS];
    for (int q = 0; q < BUSY_BANDS; q++) {
        float s = 0;
        for (int i = 0; i < BUSY_WIN; i++)
            for (int k = 0; k < 4; k++) s += b->bin[i][q * 4 + k];
        mean[q] = s / (4.0f * BUSY_WIN);
        int j = q;
        for (; j > 0 && sorted[j - 1] > mean[q]; j--) sorted[j] = sorted[j - 1];
        sorted[j] = mean[q];
    }
    /* The quiet bands: a quarter of the way up, above the filter's skirts. */
    float ref = sorted[BUSY_BANDS / 4];
    float floor_db = to_db(ref);
    hear_t r = HEAR_QUIET;
    int sure = 0; /* it can only be voice */
    for (int q = 0; q < BUSY_BANDS;) {
        if (to_db(mean[q]) < floor_db + ACTIVE_DB) {
            q++;
            continue;
        }
        int e = q;
        while (e + 1 < BUSY_BANDS && to_db(mean[e + 1]) >= floor_db + ACTIVE_DB) e++;
        hear_t h = judge(b, q, e, ref, mean, &sure);
        if (h > r) {
            r = h;
            b->hz = (int)(((float)BUSY_BIN0 + (float)(q + e + 1) * 2.0f) * HZ_PER_BIN);
            b->width = (int)((float)(e - q + 1) * 4 * HZ_PER_BIN);
        }
        q = e + 1;
    }
    if (r != HEAR_DATA && wide_start(b)) {
        r = HEAR_DATA;
        b->hz = 1500;
        b->width = 2400;
    }
    /* One look can be fooled by a long vowel, but speech is full of looks
     * that can only be voice: each one raises the bar for calling it data. */
    if (r == HEAR_DATA) b->run++;
    else if (r == HEAR_VOICE) b->run = b->run > 0 ? 0 : b->run - sure;
    else b->run = b->run > 0 ? 0 : b->run;
    if (b->run < VOICE_BAR) b->run = VOICE_BAR;
    if (r == HEAR_DATA && b->run < DATA_LOOKS) r = b->now == HEAR_DATA ? HEAR_DATA : b->run < 0 ? HEAR_VOICE : HEAR_QUIET;
    if (r == HEAR_DATA) b->data_frame = b->frames;
    if (r == HEAR_VOICE) b->voice_frame = b->frames;
    b->now = r;
}

static void frame(busy_t *b)
{
    float re[BUSY_N], im[BUSY_N] = {0};
    for (int i = 0; i < BUSY_N; i++)
        re[i] = b->in[i] * (0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / BUSY_N));
    fft(re, im, BUSY_N);
    int f = (int)(b->frames % BUSY_WIN);
    float sum = 0;
    for (int k = 0; k < NBINS; k++) {
        int j = BUSY_BIN0 + k;
        b->bin[f][k] = re[j] * re[j] + im[j] * im[j];
        sum += b->bin[f][k];
    }
    b->tot[f] = to_db(sum);
    b->frames++;
    if (b->frames >= BUSY_WIN && b->frames % LOOK_EVERY == 0) look(b);
}

void busy_feed(busy_t *b, const short *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        b->in[b->fill++] = s[i];
        if (b->fill == BUSY_N) {
            frame(b);
            memmove(b->in, b->in + BUSY_HOP, (BUSY_N - BUSY_HOP) * sizeof b->in[0]);
            b->fill = BUSY_N - BUSY_HOP;
        }
    }
}

double busy_seconds(const busy_t *b) { return (double)b->frames * BUSY_HOP / BUSY_RATE; }

double busy_clear_seconds(const busy_t *b)
{
    return (double)(b->frames - (b->data_frame < 0 ? 0 : b->data_frame)) * BUSY_HOP / BUSY_RATE;
}

void busy_describe(const busy_t *b, char *out, size_t n)
{
    switch (b->now) {
    case HEAR_DATA: snprintf(out, n, "data signal near %d Hz, about %d Hz wide", b->hz, b->width); break;
    case HEAR_VOICE: snprintf(out, n, "voice (not waiting for it)"); break;
    case HEAR_CARRIER: snprintf(out, n, "a steady carrier (not waiting for it)"); break;
    default: snprintf(out, n, "nothing but noise");
    }
}

int busy_wait_on(const config_t *c)
{
    return cfg_node(c, "busy.wait") ? cfg_bool(c, "busy.wait") : 1;
}

int busy_clear_needed(const config_t *c)
{
    long v = cfg_int(c, "busy.clear_seconds", 8);
    return v < BUSY_CLEAR_MIN ? BUSY_CLEAR_MIN : v > BUSY_CLEAR_MAX ? BUSY_CLEAR_MAX : (int)v;
}
