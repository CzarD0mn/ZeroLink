#define _GNU_SOURCE
#include "mixer.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <unistd.h>

#include "modems.h"
#include "util.h"

/* ---- amixer scontents ---------------------------------------------- */

static int has_word(const char *line, const char *w)
{
    size_t l = strlen(w);
    for (const char *p = line; (p = strstr(p, w)); p += l)
        if ((p == line || p[-1] == ' ' || p[-1] == ':') && (!p[l] || p[l] == ' ' || p[l] == '\n')) return 1;
    return 0;
}

/* "Capture 10 [62%]" -> 62 */
static int pct_after(const char *line, const char *dir)
{
    for (const char *p = line; (p = strstr(p, dir)); p++) {
        const char *q = p + strlen(dir);
        if (*q != ' ' || !isdigit((unsigned char)q[1])) continue;
        const char *b = strchr(q, '[');
        if (b && isdigit((unsigned char)b[1])) return atoi(b + 1);
    }
    return -1;
}

int mixer_parse(const char *text, mixctl_t **out)
{
    int n = 0, cap = 0;
    mixctl_t *v = NULL, *cur = NULL;
    const char *line = text;
    while (line && *line) {
        const char *nl = strchr(line, '\n');
        size_t len = nl ? (size_t)(nl - line) : strlen(line);
        char buf[512];
        if (len >= sizeof buf) len = sizeof buf - 1;
        memcpy(buf, line, len);
        buf[len] = 0;
        line = nl ? nl + 1 : NULL;

        const char *q;
        if (!strncmp(buf, "Simple mixer control '", 22) && (q = strrchr(buf, '\''))) {
            if (n == cap) {
                cap = cap ? cap * 2 : 8;
                v = xrealloc(v, (size_t)cap * sizeof *v);
            }
            cur = &v[n++];
            memset(cur, 0, sizeof *cur);
            size_t nl2 = (size_t)(q - (buf + 22));
            if (nl2 >= sizeof cur->name) nl2 = sizeof cur->name - 1;
            memcpy(cur->name, buf + 22, nl2);
            cur->name[nl2] = 0;
            cur->index = q[1] == ',' ? atoi(q + 2) : 0;
            cur->ppct = cur->cpct = -1;
            cur->agc = strcasestr(cur->name, "auto gain") || strcasestr(cur->name, "AGC");
            continue;
        }
        if (!cur) continue;
        char *t = buf;
        while (*t == ' ') t++;
        if (!strncmp(t, "Capabilities:", 13)) {
            cur->pvol = has_word(t, "pvolume") || has_word(t, "volume");
            cur->cvol = has_word(t, "cvolume") || has_word(t, "volume");
        } else if (strchr(t, ':') && strncmp(t, "Limits:", 7) && strncmp(t, "Playback channels", 17) &&
                   strncmp(t, "Capture channels", 16)) {
            int p = pct_after(t, "Playback"), c = pct_after(t, "Capture");
            if (p >= 0 && cur->ppct < 0) cur->ppct = p;
            if (c >= 0 && cur->cpct < 0) cur->cpct = c;
            if (cur->ppct < 0 && cur->pvol && !strstr(t, "Playback") && !strstr(t, "Capture")) {
                const char *b = strchr(t, '['); /* common volume: "Mono: 20 [65%]" */
                if (b && isdigit((unsigned char)b[1])) cur->ppct = cur->cpct = atoi(b + 1);
            }
            if (cur->agc && strstr(t, "[on]")) cur->agc_on = 1;
        }
    }
    *out = v;
    return n;
}

static int name_score(const char *name, int capture)
{
    static const char *const in[] = {"Mic", "Capture", "Line", "ADC", "Input", NULL};
    static const char *const outn[] = {"Speaker", "PCM", "Headphone", "Master", "Line Out", "Output", "DAC", NULL};
    const char *const *l = capture ? in : outn;
    for (int i = 0; l[i]; i++)
        if (strcasestr(name, l[i])) return 20 - i;
    return 1;
}

int mixer_pick(const mixctl_t *c, int n, int capture)
{
    int best = -1, score = 0;
    for (int i = 0; i < n; i++) {
        if (c[i].agc) continue;
        if (capture ? !c[i].cvol : !c[i].pvol) continue;
        if (!capture) {
            /* The playback side of an input is the monitor loopback:
             * raising it would play the receiver back into the radio. */
            static const char *const bad[] = {"Mic", "Capture", "Line In", "Loopback", "Sidetone", "Monitor", NULL};
            int skip = c[i].cvol;
            for (int k = 0; bad[k]; k++)
                if (strcasestr(c[i].name, bad[k])) skip = 1;
            if (skip) continue;
        }
        int s = name_score(c[i].name, capture);
        if (s > score) {
            score = s;
            best = i;
        }
    }
    return best;
}

void mixer_card(const char *dev, char *out, size_t n)
{
    out[0] = 0;
    if (!dev) return;
    const char *p = strstr(dev, "CARD=");
    if (p) {
        p += 5;
        snprintf(out, n, "%.*s", (int)strcspn(p, ","), p);
        return;
    }
    p = strchr(dev, ':');
    if (p && (starts_with(dev, "hw:") || starts_with(dev, "plughw:"))) {
        p++;
        size_t l = strcspn(p, ",");
        if (l) snprintf(out, n, "%.*s", (int)l, p);
    }
}

/* ---- amixer -------------------------------------------------------- */

int mixer_read(const char *card, mixctl_t **out)
{
    *out = NULL;
    char *bin = which("amixer");
    if (!bin) return -1;
    char *argv[] = {bin, "-c", (char *)card, "scontents", NULL};
    char *text = NULL;
    int rc = run_capture(argv, NULL, &text, 5000);
    free(bin);
    int n = rc == 0 && text ? mixer_parse(text, out) : 0;
    free(text);
    return n;
}

static int amixer(const char *card, const mixctl_t *c, const char *dir, const char *val, const char *sw,
                  char *msg, size_t n)
{
    char *bin = which("amixer");
    if (!bin) {
        snprintf(msg, n, "amixer is missing (sudo apt install alsa-utils)");
        return -1;
    }
    char ctl[80];
    snprintf(ctl, sizeof ctl, "%s,%d", c->name, c->index);
    /* the direction comes first: it applies to the values after it */
    char *argv[10];
    int k = 0;
    argv[k++] = bin;
    argv[k++] = "-q";
    argv[k++] = "-c";
    argv[k++] = (char *)card;
    argv[k++] = "sset";
    argv[k++] = ctl;
    if (dir) argv[k++] = (char *)dir;
    if (val) argv[k++] = (char *)val;
    if (sw) argv[k++] = (char *)sw;
    argv[k] = NULL;
    char *o = NULL;
    int rc = run_capture(argv, NULL, &o, 5000);
    if (rc != 0) snprintf(msg, n, "amixer %s: %s", c->name, o && *o ? str_trim(o) : "failed");
    free(o);
    free(bin);
    return rc ? -1 : 0;
}

int mixer_set(const char *card, int capture, int pct, char *msg, size_t n)
{
    msg[0] = 0;
    if (!card || !*card) {
        snprintf(msg, n, "can't tell which sound card (pick the device in Settings)");
        return -1;
    }
    mixctl_t *c;
    int nc = mixer_read(card, &c);
    if (nc < 0) {
        snprintf(msg, n, "amixer is missing (sudo apt install alsa-utils)");
        return -1;
    }
    int i = mixer_pick(c, nc, capture);
    if (i < 0) {
        snprintf(msg, n, "card %s has no %s level control; use the radio's own setting", card,
                 capture ? "input" : "output");
        free(c);
        return -1;
    }
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    char val[8];
    snprintf(val, sizeof val, "%d%%", pct);
    int rc = amixer(card, &c[i], capture ? "capture" : "playback", val, capture ? "cap" : "unmute", msg, n);
    if (rc == 0 && capture)
        for (int k = 0; k < nc; k++)
            if (c[k].agc && c[k].agc_on) amixer(card, &c[k], NULL, NULL, "off", msg, n);
    if (rc == 0) snprintf(msg, n, "%s %d%%", c[i].name, pct);
    free(c);
    return rc;
}

int cfg_level(const config_t *c, int capture)
{
    long v = cfg_int(c, capture ? "audio.in_level" : "audio.out_level", LEVEL_UNSET);
    return v < 0 ? LEVEL_UNSET : v > 100 ? 100 : (int)v;
}

int mixer_apply(const config_t *c, char *msg, size_t n)
{
    sbuf b;
    sb_init(&b);
    int bad = 0;
    for (int cap = 1; cap >= 0; cap--) {
        int lvl = cfg_level(c, cap);
        if (lvl == LEVEL_UNSET) continue;
        char dev[128], card[64], m[160];
        if (audio_device(c, cap, dev, sizeof dev) < 0) continue;
        mixer_card(dev, card, sizeof card);
        if (mixer_set(card, cap, lvl, m, sizeof m) < 0) bad = 1;
        sb_printf(&b, "%s%s %s", b.len ? ", " : "", cap ? "in" : "out", m);
    }
    snprintf(msg, n, "%s", b.len ? b.s : "levels left as they are");
    sb_free(&b);
    return bad ? -1 : 0;
}

/* ---- meter --------------------------------------------------------- */

void meter_feed(meter_t *m, const short *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int a = s[i] < 0 ? -(int)s[i] : s[i];
        if (a > m->peak) m->peak = a;
        if (a >= 32700) m->clips++;
    }
}

int peak_dbfs(int peak)
{
    if (peak <= 0) return -99;
    double t = 32768.0;
    int db = 0;
    while (db > -99 && peak < t * 0.944060876) { /* 10^(-0.5/20): round to the nearest dB */
        t *= 0.891250938;                         /* 10^(-1/20) */
        db--;
    }
    return db;
}

int meter_open(meter_t *m, const char *dev)
{
    memset(m, 0, sizeof *m);
    m->fd = -1;
    char *bin = which("arecord");
    if (!bin) {
        snprintf(m->err, sizeof m->err, "arecord is missing (sudo apt install alsa-utils)");
        return -1;
    }
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) {
        free(bin);
        snprintf(m->err, sizeof m->err, "pipe: %s", strerror(errno));
        return -1;
    }
    pid_t pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        int nul = open("/dev/null", O_WRONLY);
        if (nul >= 0) dup2(nul, 2);
        char *argv[] = {bin, "-q", "-D", (char *)dev, "-f", "S16_LE", "-r", "12000", "-c", "1", "-t", "raw", NULL};
        execv(bin, argv);
        _exit(127);
    }
    free(bin);
    close(p[1]);
    if (pid < 0) {
        close(p[0]);
        snprintf(m->err, sizeof m->err, "fork: %s", strerror(errno));
        return -1;
    }
    fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
    m->pid = pid;
    m->fd = p[0];
    return 0;
}

void meter_read(meter_t *m)
{
    if (m->fd < 0) return;
    short buf[2048];
    for (;;) {
        ssize_t r = read(m->fd, buf, sizeof buf);
        if (r > 0) {
            meter_feed(m, buf, (size_t)r / 2);
            if (m->sink) m->sink(m->sink_arg, buf, (size_t)r / 2);
            m->bytes += r;
            continue;
        }
        if (r < 0 && (errno == EINTR)) continue;
        if (r == 0 || (r < 0 && errno != EAGAIN)) { /* arecord exited: device busy or gone */
            close(m->fd);
            m->fd = -1;
            if (m->pid > 0) waitpid(m->pid, NULL, 0);
            m->pid = 0;
            snprintf(m->err, sizeof m->err, "the input can't be opened (in use by a modem, or unplugged)");
        }
        return;
    }
}

void meter_close(meter_t *m)
{
    if (m->fd >= 0) close(m->fd);
    m->fd = -1;
    if (m->pid > 0) {
        kill(m->pid, SIGTERM);
        waitpid(m->pid, NULL, 0);
    }
    m->pid = 0;
}
