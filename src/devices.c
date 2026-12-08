#define _GNU_SOURCE
/* Serial port and sound device discovery. Adapted from QSO-Zero's
 * core/devices.c (GPL-3.0-or-later): the by-id CAT port scoring and the
 * /proc/asound parsing are QSO-Zero's; scan filters and software devices
 * are ZeroLink's. */
#include "devices.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "util.h"

const char *dev_root(void)
{
    const char *r = getenv("ZEROLINK_DEVROOT");
    return r ? r : "";
}

static void set(dev_opt_t *o, const char *v, const char *l, const char *d, int kind)
{
    snprintf(o->value, sizeof o->value, "%s", v);
    snprintf(o->label, sizeof o->label, "%s", l);
    snprintf(o->desc, sizeof o->desc, "%s", d);
    o->kind = kind;
}

static int cmp_label(const void *x, const void *y)
{
    return strcmp(((const dev_opt_t *)x)->label, ((const dev_opt_t *)y)->label);
}

/* by-id link -> "/dev/ttyUSB0", or "" */
static void link_target(const char *root, const char *path, char *out, int outsz)
{
    char full[300], t[256];
    snprintf(full, sizeof full, "%s%s", root, path);
    ssize_t n = readlink(full, t, sizeof t - 1);
    out[0] = 0;
    if (n <= 0) return;
    t[n] = 0;
    const char *b = strrchr(t, '/');
    snprintf(out, (size_t)outsz, "/dev/%s", b ? b + 1 : t);
}

/* "usb-Silicon_Labs_CP2102N_USB_to_UART_Bridge_Controller_1234-if00-port0"
 *   -> "Silicon Labs CP2102N USB to UART Bridge Controller 1234" */
static void tidy_id(const char *id, char *out, int outsz)
{
    const char *s = !strncmp(id, "usb-", 4) ? id + 4 : id;
    snprintf(out, (size_t)outsz, "%s", s);
    char *e = strstr(out, "-if0");
    if (e) *e = 0;
    for (char *p = out; *p; ++p)
        if (*p == '_') *p = ' ';
}

int dev_serial_list(const char *root, const char *auto_desc, dev_opt_t *o, int max)
{
    int n = 0;
    if (max < 1) return 0;
    if (auto_desc) set(&o[n++], "auto", "auto", auto_desc, DEVK_AUTO);
    int first = n;
    char dir[300], p[300], tgt[64], desc[128];
    snprintf(dir, sizeof dir, "%s/dev/serial/by-id", root);
    DIR *d = opendir(dir);
    struct dirent *e;
    if (d) {
        while ((e = readdir(d)) && n < max) {
            if (e->d_name[0] == '.') continue;
            snprintf(p, sizeof p, "/dev/serial/by-id/%s", e->d_name);
            link_target(root, p, tgt, sizeof tgt);
            if (!tgt[0]) continue;
            tidy_id(e->d_name, desc, sizeof desc);
            if (strstr(e->d_name, "ClockworkPI_uConsole")) /* its keyboard's serial interface */
                snprintf(desc, sizeof desc, "the uConsole's keyboard - not a radio");
            set(&o[n++], p, tgt, desc, DEVK_SERIAL);
        }
        closedir(d);
    }
    snprintf(dir, sizeof dir, "%s/dev", root);
    if ((d = opendir(dir))) {
        while ((e = readdir(d)) && n < max) {
            if (strncmp(e->d_name, "ttyUSB", 6) && strncmp(e->d_name, "ttyACM", 6)) continue;
            snprintf(p, sizeof p, "/dev/%s", e->d_name);
            int dup = 0;
            for (int i = first; i < n; ++i)
                if (!strcmp(o[i].label, p)) dup = 1;
            if (!dup) set(&o[n++], p, p, "USB serial", DEVK_SERIAL);
        }
        closedir(d);
    }
    qsort(o + first, (size_t)(n - first), sizeof *o, cmp_label);
    return n;
}

int dev_serial_candidates(const char *root, const char *hints, char out[][160], int max)
{
    dev_opt_t o[DEV_MAX];
    int n = dev_serial_list(root, NULL, o, DEV_MAX), sc[DEV_MAX], idx[DEV_MAX], k = 0;
    char pref[16] = "-if00"; /* CAT is usually the first interface... */
    if (hints) {
        const char *at = strstr(hints, "@if"); /* ...unless the profile says "@if02" */
        if (at) snprintf(pref, sizeof pref, "-%.4s", at + 1);
    }
    for (int i = 0; i < n; ++i) {
        if (strncmp(o[i].value, "/dev/serial/by-id/", 18)) continue;
        /* earlier hints win: "CP2105|CP210" prefers the FT-891's own CP2105
         * over a Digirig Mobile's CP2102N */
        int score = 0, ti = 0;
        char h[128];
        snprintf(h, sizeof h, "%s", hints ? hints : "");
        for (char *save = NULL, *t = strtok_r(h, "|", &save); t; t = strtok_r(NULL, "|", &save), ++ti)
            if (t[0] != '@' && strcasestr(o[i].value, t)) {
                score = 10 + 2 * (8 - (ti < 8 ? ti : 8));
                break;
            }
        if (!score) continue;
        if (strstr(o[i].value, pref)) score += 5;
        sc[k] = score;
        idx[k] = i;
        ++k;
    }
    for (int a = 0; a < k; ++a) /* best first */
        for (int b = a + 1; b < k; ++b)
            if (sc[b] > sc[a] || (sc[b] == sc[a] && strcmp(o[idx[b]].value, o[idx[a]].value) < 0)) {
                int t = sc[a];
                sc[a] = sc[b];
                sc[b] = t;
                t = idx[a];
                idx[a] = idx[b];
                idx[b] = t;
            }
    int m = 0;
    for (int a = 0; a < k && m < max; ++a) snprintf(out[m++], 160, "%s", o[idx[a]].value);
    return m;
}

int dev_serial_auto(const char *root, const char *hints, const char *def, char *out, int outsz)
{
    dev_opt_t o[DEV_MAX];
    int n = dev_serial_list(root, NULL, o, DEV_MAX);
    char c[4][160];
    if (hints && *hints && dev_serial_candidates(root, hints, c, 4) > 0) {
        snprintf(out, (size_t)outsz, "%s", c[0]);
        return 0;
    }
    char p[300];
    snprintf(p, sizeof p, "%s%s", root, def ? def : "");
    if (def && def[0] && access(p, F_OK) == 0) {
        snprintf(out, (size_t)outsz, "%s", def);
        return 0;
    }
    for (int i = 0; i < n; ++i)
        if (!strncmp(o[i].label, "/dev/tty", 8) && !strstr(o[i].desc, "uConsole")) {
            snprintf(out, (size_t)outsz, "%s", o[i].value);
            return 0;
        }
    snprintf(out, (size_t)outsz, "%s", def ? def : "");
    return -1;
}

/* ---- sound devices -------------------------------------------------- */

typedef struct {
    int num;
    char id[32], driver[32], name[80], longname[80];
} card_t;

static int read_cards(const char *root, card_t *c, int max)
{
    char path[300], line[256], line2[256];
    snprintf(path, sizeof path, "%s/proc/asound/cards", root);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        /* " 1 [QMX            ]: USB-Audio - QMX Transceiver" + a long-name line */
        char *lb = strchr(line, '['), *rb = lb ? strchr(lb, ']') : NULL;
        if (!lb || !rb) continue;
        card_t *k = &c[n];
        memset(k, 0, sizeof *k);
        k->num = atoi(line);
        size_t L = (size_t)(rb - lb - 1);
        if (L >= sizeof k->id) L = sizeof k->id - 1;
        memcpy(k->id, lb + 1, L);
        while (L && k->id[L - 1] == ' ') k->id[--L] = 0;
        const char *p = rb + 1;
        if (*p == ':') ++p;
        while (*p == ' ') ++p;
        const char *dash = strstr(p, " - ");
        size_t dl = dash ? (size_t)(dash - p) : strcspn(p, "\r\n");
        if (dl >= sizeof k->driver) dl = sizeof k->driver - 1;
        memcpy(k->driver, p, dl);
        snprintf(k->name, sizeof k->name, "%s", dash ? dash + 3 : k->id);
        k->name[strcspn(k->name, "\r\n")] = 0;
        if (fgets(line2, sizeof line2, f)) { /* "C-Media ... USB Audio Device at usb-..., full speed" */
            char *q = line2;
            while (*q == ' ') ++q;
            q[strcspn(q, "\r\n")] = 0;
            char *at = strstr(q, " at usb-");
            if (at) *at = 0;
            char *inc = strstr(q, " Electronics Inc."); /* "C-Media Electronics Inc. USB ..." */
            if (inc) memmove(inc, inc + 17, strlen(inc + 17) + 1);
            snprintf(k->longname, sizeof k->longname, "%s", q);
        }
        ++n;
    }
    fclose(f);
    return n;
}

static int is_usb(const card_t *k) { return !strcmp(k->driver, "USB-Audio"); }
static int is_hdmi(const card_t *k) { return strcasestr(k->id, "hdmi") || strcasestr(k->name, "hdmi"); }
static int card_kind(const card_t *k) { return is_usb(k) ? DEVK_USB : is_hdmi(k) ? DEVK_HDMI : DEVK_BUILTIN; }

/* pcm endpoints of one direction: from /proc/asound/pcm
 * ("01-00: USB Audio : USB Audio : playback 1 : capture 1"), else from the
 * card directories (pcm0c / pcm0p). */
typedef struct {
    int card, dev;
    char pname[64];
} ep_t;

static int read_endpoints(const char *root, int capture, ep_t *e, int max, const card_t *cards, int nc)
{
    char path[300], line[256];
    int n = 0;
    snprintf(path, sizeof path, "%s/proc/asound/pcm", root);
    FILE *f = fopen(path, "r");
    if (f) {
        while (n < max && fgets(line, sizeof line, f)) {
            int c, d;
            if (sscanf(line, "%d-%d:", &c, &d) != 2) continue;
            if (!strstr(line, capture ? "capture" : "playback")) continue;
            char *a = strstr(line, ": ");
            char *b = a ? strstr(a + 2, " : ") : NULL; /* after the id field */
            char *z = b ? strstr(b + 3, " : ") : NULL; /* end of the name field */
            e[n].card = c;
            e[n].dev = d;
            e[n].pname[0] = 0;
            if (b && z) snprintf(e[n].pname, sizeof e[n].pname, "%.*s", (int)(z - b - 3), b + 3);
            ++n;
        }
        fclose(f);
        return n;
    }
    for (int i = 0; i < nc && n < max; ++i) {
        snprintf(path, sizeof path, "%s/proc/asound/card%d", root, cards[i].num);
        DIR *d = opendir(path);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d)) && n < max) {
            size_t L = strlen(de->d_name);
            if (strncmp(de->d_name, "pcm", 3) || L < 5 || de->d_name[L - 1] != (capture ? 'c' : 'p')) continue;
            e[n].card = cards[i].num;
            e[n].dev = atoi(de->d_name + 3);
            e[n].pname[0] = 0;
            ++n;
        }
        closedir(d);
    }
    return n;
}

static const card_t *card_by_num(const card_t *c, int nc, int num)
{
    for (int i = 0; i < nc; ++i)
        if (c[i].num == num) return &c[i];
    return NULL;
}

static void ep_value(const card_t *k, int dev, char *out, size_t sz) { snprintf(out, sz, "plughw:CARD=%s,DEV=%d", k->id, dev); }

static int cmp_dev(const void *x, const void *y) /* USB, built-in, HDMI, software; then by label */
{
    const dev_opt_t *a = x, *b = y;
    if (a->kind != b->kind) return a->kind - b->kind;
    return strcmp(a->label, b->label);
}

int dev_soft_parse(const char *text, int capture, dev_opt_t *o, int n, int max)
{
    static const char *const keep[] = {"default", "sysdefault", "pipewire", "pulse", "jack"};
    const char *p = text;
    while (p && *p && n < max) {
        const char *eol = strchr(p, '\n');
        size_t L = eol ? (size_t)(eol - p) : strlen(p);
        if (L && *p != ' ' && *p != '\t') {
            char name[64];
            snprintf(name, sizeof name, "%.*s", (int)(L < sizeof name - 1 ? L : sizeof name - 1), p);
            int ok = 0;
            for (size_t i = 0; i < sizeof keep / sizeof *keep; i++)
                if (!strcmp(name, keep[i])) ok = 1;
            if (ok) {
                char desc[96] = "";
                const char *d = eol ? eol + 1 : NULL; /* the indented description */
                if (d && (*d == ' ' || *d == '\t')) {
                    while (*d == ' ' || *d == '\t') d++;
                    snprintf(desc, sizeof desc, "%.*s", (int)strcspn(d, "\n"), d);
                }
                char l[48], dd[96];
                snprintf(l, sizeof l, "%s %s", name, capture ? "(input)" : "(output)");
                snprintf(dd, sizeof dd, "software: %s", desc[0] ? desc : name);
                set(&o[n++], name, l, dd, DEVK_SOFT);
            }
        }
        p = eol ? eol + 1 : NULL;
    }
    return n;
}

static int soft_devices(const char *root, int capture, dev_opt_t *o, int n, int max)
{
    char *text = NULL;
    if (root[0]) { /* tests: the listing lives in the fake tree */
        char p[300];
        snprintf(p, sizeof p, "%s/alsa-L-%s.txt", root, capture ? "capture" : "playback");
        text = read_file(p, NULL);
    } else {
        char *argv[] = {capture ? "arecord" : "aplay", "-L", NULL};
        if (run_capture(argv, NULL, &text, 3000) != 0) {
            free(text);
            text = NULL;
        }
    }
    if (text) n = dev_soft_parse(text, capture, o, n, max);
    free(text);
    return n;
}

int dev_audio_list(const char *root, int capture, unsigned scan, const char *auto_desc, dev_opt_t *o, int max)
{
    int n = 0;
    if (max < 1) return 0;
    if (auto_desc) set(&o[n++], "auto", "auto", auto_desc, DEVK_AUTO);
    card_t cards[16];
    ep_t ep[48];
    int nc = read_cards(root, cards, 16);
    int ne = read_endpoints(root, capture, ep, 48, cards, nc);
    int first = n;
    for (int i = 0; i < ne && n < max; ++i) {
        const card_t *k = card_by_num(cards, nc, ep[i].card);
        if (!k) continue;
        int kind = card_kind(k);
        if ((kind == DEVK_USB && !(scan & SCAN_USB)) || (kind == DEVK_BUILTIN && !(scan & SCAN_BUILTIN)) ||
            (kind == DEVK_HDMI && !(scan & SCAN_HDMI)))
            continue;
        char v[96], l[48], d[200], pn[64];
        ep_value(k, ep[i].dev, v, sizeof v);
        int multi = 0;
        for (int j = 0; j < ne; ++j)
            if (j != i && ep[j].card == ep[i].card) multi = 1;
        if (multi) snprintf(l, sizeof l, "%s,%d %s", k->id, ep[i].dev, capture ? "(input)" : "(output)");
        else snprintf(l, sizeof l, "%s %s", k->id, capture ? "(input)" : "(output)");
        /* device name, minus driver noise like "(null)-" and repeats of the card name */
        snprintf(pn, sizeof pn, "%s", !strncmp(ep[i].pname, "(null)-", 7) ? ep[i].pname + 7 : ep[i].pname);
        const char *cn = is_usb(k) && k->longname[0] ? k->longname : k->name;
        int show_pn = multi && pn[0] && !strstr(cn, pn);
        snprintf(d, sizeof d, "%s %s: %s%s%s", kind == DEVK_USB ? "USB" : kind == DEVK_HDMI ? "HDMI" : "built-in",
                 capture ? "in" : "out", cn, show_pn ? " - " : "", show_pn ? pn : "");
        set(&o[n++], v, l, d, kind);
    }
    if (scan & SCAN_SOFT) n = soft_devices(root, capture, o, n, max);
    qsort(o + first, (size_t)(n - first), sizeof *o, cmp_dev);
    return n;
}

int dev_audio_auto(const char *root, const char *hints, int capture, const char *prefer_card, char *out, int outsz)
{
    card_t cards[16];
    ep_t ep[48];
    int nc = read_cards(root, cards, 16);
    int ne = read_endpoints(root, capture, ep, 48, cards, nc);
    int best = -1, best_score = 0;
    for (int i = 0; i < ne; ++i) {
        const card_t *k = card_by_num(cards, nc, ep[i].card);
        if (!k || is_hdmi(k) || !is_usb(k)) continue; /* a radio is a USB sound card */
        int score = 100 - ep[i].dev;
        if (hints && *hints) {
            char h[128];
            snprintf(h, sizeof h, "%s", hints);
            for (char *save = NULL, *t = strtok_r(h, "|", &save); t; t = strtok_r(NULL, "|", &save))
                if (strcasestr(k->id, t) || strcasestr(k->name, t) || strcasestr(k->longname, t)) {
                    score += 50;
                    break;
                }
        }
        if (prefer_card && *prefer_card && !strcmp(k->id, prefer_card)) score += 200; /* same radio codec */
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best < 0) {
        out[0] = 0;
        return -1;
    }
    ep_value(card_by_num(cards, nc, ep[best].card), ep[best].dev, out, (size_t)outsz);
    return 0;
}

void dev_audio_card(const char *value, char *out, int outsz)
{
    const char *id = value ? strstr(value, "CARD=") : NULL;
    if (!id) {
        out[0] = 0;
        return;
    }
    id += 5;
    snprintf(out, (size_t)outsz, "%.*s", (int)strcspn(id, ","), id);
}

int dev_audio_present(const char *root, const char *value, int capture)
{
    if (!value || !value[0]) return 1;
    if (strncmp(value, "plughw:CARD=", 12) && strncmp(value, "hw:CARD=", 8)) return 1; /* can't tell: let ALSA try */
    char want[40];
    dev_audio_card(value, want, sizeof want);
    const char *dv = strstr(value, "DEV=");
    int dev = dv ? atoi(dv + 4) : -1;
    card_t cards[16];
    ep_t ep[48];
    int nc = read_cards(root, cards, 16);
    int ne = read_endpoints(root, capture, ep, 48, cards, nc);
    for (int i = 0; i < ne; ++i) {
        const card_t *k = card_by_num(cards, nc, ep[i].card);
        if (k && !strcmp(k->id, want) && (dev < 0 || dev == ep[i].dev)) return 1;
    }
    return 0;
}

void dev_short_name(const char *root, const char *value, char *out, int outsz)
{
    if (!value || !value[0] || !strcmp(value, "auto")) {
        snprintf(out, (size_t)outsz, "auto");
        return;
    }
    if (!strncmp(value, "/dev/serial/by-id/", 18)) {
        char t[64];
        link_target(root, value, t, sizeof t);
        snprintf(out, (size_t)outsz, "%s", t[0] ? t + 5 : "(unplugged)");
        return;
    }
    if (!strncmp(value, "/dev/", 5)) {
        snprintf(out, (size_t)outsz, "%s", value + 5);
        return;
    }
    if (!strncmp(value, "plughw:CARD=", 12)) {
        const char *c = strstr(value, ",DEV=");
        if (c && atoi(c + 5) == 0) snprintf(out, (size_t)outsz, "%.*s", (int)(c - value - 12), value + 12);
        else if (c) snprintf(out, (size_t)outsz, "%.*s,%d", (int)(c - value - 12), value + 12, atoi(c + 5));
        else snprintf(out, (size_t)outsz, "%s", value + 12);
        return;
    }
    snprintf(out, (size_t)outsz, "%s", value);
}

static const struct {
    unsigned bit;
    const char *name;
} SCAN_NAMES[] = {{SCAN_USB, "usb"}, {SCAN_BUILTIN, "builtin"}, {SCAN_HDMI, "hdmi"}, {SCAN_SOFT, "software"}};

unsigned dev_scan_parse(const char *s)
{
    if (!s || !*s) return SCAN_DEFAULT;
    unsigned m = 0;
    for (size_t i = 0; i < sizeof SCAN_NAMES / sizeof *SCAN_NAMES; i++)
        if (strstr(s, SCAN_NAMES[i].name)) m |= SCAN_NAMES[i].bit;
    return m ? m : SCAN_DEFAULT;
}

void dev_scan_format(unsigned scan, char *out, int outsz)
{
    out[0] = 0;
    for (size_t i = 0; i < sizeof SCAN_NAMES / sizeof *SCAN_NAMES; i++)
        if (scan & SCAN_NAMES[i].bit) {
            size_t L = strlen(out);
            snprintf(out + L, (size_t)outsz - L, "%s%s", L ? "," : "", SCAN_NAMES[i].name);
        }
}
