/* Audio levels: the sound card's input and output level (amixer), with a
 * live input peak meter (arecord) while no modem holds the card. Nothing
 * is ever played: a test tone would key the radio through VOX. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mixer.h"
#include "zl.h"

typedef struct {
    screen_t s;
    int sel;                /* 0 in, 1 out */
    char card[2][64];       /* amixer card of the input / output device */
    char ctl[2][64];        /* control name, or "" */
    int cur[2];             /* level shown: setting, else the card's, else -1 */
    char note[160];
    meter_t m;
    int metering, ticks;
    int peak_db, hold_db, clip_ticks, hold_ticks;
} levels_t;

static int modem_holds_card(void)
{
    for (int i = 0; i < SVC_AUDIO_COUNT; i++)
        if (ZL.svc[i] >= ST_STARTING) return 1;
    return 0;
}

static void load(levels_t *x)
{
    for (int cap = 1; cap >= 0; cap--) {
        int i = cap ? 0 : 1;
        char dev[128];
        x->card[i][0] = x->ctl[i][0] = 0;
        x->cur[i] = cfg_level(&ZL.cfg, cap);
        if (audio_device(&ZL.cfg, cap, dev, sizeof dev) < 0) continue;
        mixer_card(dev, x->card[i], sizeof x->card[i]);
        mixctl_t *c;
        int n = *x->card[i] ? mixer_read(x->card[i], &c) : 0;
        if (n < 0) {
            scopy(x->note, sizeof x->note, "amixer is missing: sudo apt install alsa-utils");
            continue;
        }
        int k = mixer_pick(c, n, cap);
        if (k >= 0) {
            scopy(x->ctl[i], sizeof x->ctl[i], c[k].name);
            if (x->cur[i] == LEVEL_UNSET) x->cur[i] = cap ? c[k].cpct : c[k].ppct;
        }
        free(c);
    }
}

static void meter_start(levels_t *x)
{
    char dev[128];
    x->metering = 0;
    x->peak_db = x->hold_db = -99;
    if (modem_holds_card()) {
        scopy(x->note, sizeof x->note, "The meter needs the input: stop the modem (Modems screen) to see it.");
        return;
    }
    if (audio_device(&ZL.cfg, 1, dev, sizeof dev) < 0) {
        scopy(x->note, sizeof x->note, "No input device: pick Audio in first.");
        return;
    }
    if (meter_open(&x->m, dev) < 0) {
        scopy(x->note, sizeof x->note, x->m.err);
        return;
    }
    x->metering = 1;
    x->s.tick_ms = 100;
}

static void set_level(levels_t *x, int i, int pct)
{
    int cap = i == 0;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    char msg[160];
    if (mixer_set(x->card[i], cap, pct, msg, sizeof msg) < 0) {
        scopy(x->note, sizeof x->note, msg);
        return;
    }
    x->cur[i] = pct;
    cfg_set_int(&ZL.cfg, cap ? "audio.in_level" : "audio.out_level", pct);
    cfg_save(&ZL.cfg);
    x->note[0] = 0;
}

static void bar(WINDOW *w, int y, int x, int width, int pct, attr_t a)
{
    if (width < 3) return;
    int inner = width - 2, fill = pct < 0 ? 0 : (pct * inner + 50) / 100;
    mvwaddch(w, y, x, '[');
    for (int i = 0; i < inner; i++) {
        wattron(w, i < fill ? a : A(C_DIM, 0));
        mvwaddch(w, y, x + 1 + i, i < fill ? '#' : '.');
        wattroff(w, i < fill ? a : A(C_DIM, 0));
    }
    mvwaddch(w, y, x + width - 1, ']');
}

static void levels_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    levels_t *x = (levels_t *)s;
    static const char *const lab[] = {"In", "Out"};
    int y = 0;
    for (int i = 0; i < 2 && y < h; i++, y++) {
        char right[24];
        if (x->cur[i] < 0) snprintf(right, sizeof right, "%s", *x->ctl[i] ? "?" : "-");
        else snprintf(right, sizeof right, "%3d%%%s", x->cur[i],
                      cfg_level(&ZL.cfg, i == 0) == LEVEL_UNSET ? "*" : "");
        char label[48];
        snprintf(label, sizeof label, "%-3s %.10s", lab[i], *x->ctl[i] ? x->ctl[i] : "(none)");
        int lw = 15, rw = 6, bw = wd - lw - rw - 1;
        draw_row(w, y, 0, wd, label, right, A_NORMAL, x->sel == i);
        if (bw >= 6) bar(w, y, lw, bw, x->cur[i], x->sel == i ? A(C_ACCENT, A_BOLD) : A(C_ACCENT, 0));
    }
    if (y < h) {
        char t[64];
        int db = x->peak_db;
        if (!x->metering) snprintf(t, sizeof t, "Peak  (no meter)");
        else snprintf(t, sizeof t, "Peak %3d dBFS", db);
        attr_t a = !x->metering ? A(C_DIM, 0) : x->clip_ticks ? A(C_BAD, A_BOLD)
                 : db > -6 ? A(C_WARN, A_BOLD) : db < -45 ? A(C_DIM, 0) : A(C_OK, 0);
        put(w, y, 0, t, a, wd);
        int bx = 15, bw = wd - bx - 7;
        if (x->metering && bw >= 6) {
            /* -60..0 dBFS across the bar; hold mark for the recent maximum */
            int pct = db <= -60 ? 0 : (db + 60) * 100 / 60;
            bar(w, y, bx, bw, pct, a);
            int hold = x->hold_db <= -60 ? -1 : (x->hold_db + 60) * (bw - 2) / 60;
            if (hold >= 0 && hold < bw - 2) mvwaddch(w, y, bx + 1 + hold, '|');
        }
        if (x->clip_ticks) put(w, y, wd - 5, "CLIP", A(C_BAD, A_BOLD | A_REVERSE), 4);
        y++;
    }
    y++;
    strv lines;
    sv_init(&lines);
    const char *help = *x->note ? x->note
        : "Left/Right -/+5. In: peaks -20..-10 dBFS, never CLIP. Out: raise until the radio's ALC just "
          "moves. * card's own level (not saved).";
    wrap_text(help, wd, &lines);
    for (int i = 0; i < lines.n && y < h; i++, y++) put(w, y, 0, lines.v[i], *x->note ? A(C_WARN, 0) : A(C_DIM, 0), wd);
    sv_free(&lines);
}

static void levels_tick(screen_t *s)
{
    levels_t *x = (levels_t *)s;
    if (!x->metering) return;
    meter_read(&x->m);
    if (x->m.fd < 0) {
        x->metering = 0;
        x->s.tick_ms = 0;
        scopy(x->note, sizeof x->note, x->m.err);
        ui_dirty();
        return;
    }
    if (++x->ticks % 3) return; /* a reading every 0.3 s */
    x->peak_db = peak_dbfs(x->m.peak);
    if (x->m.clips) x->clip_ticks = 7;
    else if (x->clip_ticks) x->clip_ticks--;
    if (x->peak_db >= x->hold_db || !x->hold_ticks) {
        x->hold_db = x->peak_db;
        x->hold_ticks = 10;
    } else {
        x->hold_ticks--;
    }
    x->m.peak = x->m.clips = 0;
    ui_dirty();
}

static int levels_key(screen_t *s, int k)
{
    levels_t *x = (levels_t *)s;
    int i = x->sel;
    if (key_up(k) || key_down(k)) {
        x->sel ^= 1;
        return 1;
    }
    if (k == K_FN(KEY_LEFT) || k == K_FN(KEY_RIGHT)) {
        if (!*x->ctl[i]) {
            if (!*x->note)
                snprintf(x->note, sizeof x->note, "This card has no %s level control: use the radio's own %s setting.",
                         i ? "output" : "input", i ? "TX audio / USB input" : "USB audio out");
            return 1;
        }
        int base = x->cur[i] < 0 ? 50 : x->cur[i];
        set_level(x, i, base + (k == K_FN(KEY_RIGHT) ? 5 : -5));
        return 1;
    }
    if (key_enter(k)) {
        if (!*x->ctl[i]) return 1;
        char init[8];
        snprintf(init, sizeof init, "%d", x->cur[i] < 0 ? 50 : x->cur[i]);
        char *v = ui_prompt(i ? "Out level % (0-100)" : "In level % (0-100)", init, 0);
        if (v) {
            char *end;
            long p = strtol(str_trim(v), &end, 10);
            if (end != v && p >= 0 && p <= 100) set_level(x, i, (int)p);
            else ui_notify("0 to 100");
            free(v);
        }
        return 1;
    }
    if (k == 'a') { /* leave the card's level alone from now on */
        cfg_set_int(&ZL.cfg, i ? "audio.out_level" : "audio.in_level", LEVEL_UNSET);
        cfg_save(&ZL.cfg);
        load(x);
        ui_notify("%s level: left to the card", i ? "Out" : "In");
        return 1;
    }
    return 0;
}

static void levels_show(screen_t *s)
{
    levels_t *x = (levels_t *)s;
    if (!x->metering) meter_start(x);
}

static void levels_destroy(screen_t *s)
{
    levels_t *x = (levels_t *)s;
    if (x->metering) meter_close(&x->m);
    free(x);
}

screen_t *levels_new(int capture)
{
    levels_t *x = xcalloc(1, sizeof *x);
    screen_init(&x->s, "Audio levels", "L/R:level a:auto esc:back");
    x->sel = capture ? 0 : 1;
    x->m.fd = -1;
    x->peak_db = x->hold_db = -99;
    load(x);
    x->s.draw = levels_draw;
    x->s.key = levels_key;
    x->s.tick = levels_tick;
    x->s.show = levels_show;
    x->s.destroy = levels_destroy;
    return &x->s;
}
