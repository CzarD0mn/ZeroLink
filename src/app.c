#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pat.h"
#include "sysinfo.h"
#include "zl.h"

zl_t ZL;

const char *zl_call(void)
{
    const char *c = cfg_callsign(&ZL.cfg);
    return *c ? c : "NOCALL";
}

void zl_refresh(void)
{
    for (int i = 0; i < SVC_COUNT; i++) ZL.svc[i] = svc_state(&ZL.cfg, i);
    ZL.count_in = mbox_count(zl_call(), "in");
    ZL.count_out = mbox_count(zl_call(), "out");
    ZL.displays = external_displays(ZL.display_names, sizeof ZL.display_names);
}

void zl_save(void)
{
    cfg_save(&ZL.cfg);
    write_generated_configs(&ZL.cfg);
    if (pat_binary() && *cfg_callsign(&ZL.cfg) && pat_sync(&ZL.cfg) < 0)
        ui_notify("Pat config not updated");
}

int zl_layout_pref(void)
{
    const char *l = cfg_str(&ZL.cfg, "ui.layout", "auto");
    return !strcmp(l, "compact") ? 1 : !strcmp(l, "large") ? 2 : 0;
}

void zl_header(char *buf, size_t n)
{
    int a = -1;
    for (int i = 0; i < SVC_AUDIO_COUNT; i++)
        if (ZL.svc[i] >= ST_STARTING) a = i;
    if (a >= 0 && !ui_large()) {
        char up[16];
        scopy(up, sizeof up, SERVICES[a].name);
        str_upper(up);
        snprintf(buf, n, "%s %s", zl_call(), up);
    } else {
        scopy(buf, n, zl_call());
    }
}

attr_t state_attr(svc_state_t s)
{
    switch (s) {
    case ST_READY: return A(C_OK, A_BOLD);
    case ST_STARTING: return A(C_WARN, 0);
    case ST_MISSING: return A(C_BAD, 0);
    default: return A(C_DIM, 0);
    }
}

void zl_sidebar(WINDOW *w, int h, int wd)
{
    int y = 0;
    char buf[96];
    const char *loc = cfg_str(&ZL.cfg, "station.locator", "");
    put(w, y++, 1, "Station", A(C_ACCENT, A_BOLD), wd - 2);
    snprintf(buf, sizeof buf, " %s %s", zl_call(), loc);
    put(w, y++, 1, buf, A_BOLD, wd - 2);
    if (*profile_active(&ZL.cfg)) {
        snprintf(buf, sizeof buf, " Radio: %s", profile_active(&ZL.cfg));
        put(w, y++, 1, buf, A_NORMAL, wd - 2);
    }
    y++;
    put(w, y++, 1, "Mail", A(C_ACCENT, A_BOLD), wd - 2);
    snprintf(buf, sizeof buf, " Inbox %d  Outbox %d", ZL.count_in, ZL.count_out);
    put(w, y++, 1, buf, A_NORMAL, wd - 2);
    y++;
    put(w, y++, 1, "Modems", A(C_ACCENT, A_BOLD), wd - 2);
    static const char *short_names[SVC_COUNT] = {"ARDOP", "Mercury", "AX.25", "rigctld"};
    for (int i = 0; i < SVC_COUNT && y < h; i++) {
        snprintf(buf, sizeof buf, " %-8s", short_names[i]);
        put(w, y, 1, buf, A_NORMAL, 10);
        put(w, y++, 11, svc_state_name(ZL.svc[i]), state_attr(ZL.svc[i]), wd - 12);
    }
    y++;
    if (cfg_bool(&ZL.cfg, "rig.enabled") && y + 4 < h) {
        const radio_t *r = cfg_radio(&ZL.cfg);
        put(w, y++, 1, "Radio", A(C_ACCENT, A_BOLD), wd - 2);
        if (r) snprintf(buf, sizeof buf, " %s", r->name);
        else snprintf(buf, sizeof buf, " Hamlib %ld", cfg_int(&ZL.cfg, "rig.model", 1));
        put(w, y++, 1, buf, A_NORMAL, wd - 2);
        y++;
    }
    if (y + 2 < h) {
        int H, W;
        getmaxyx(stdscr, H, W);
        put(w, y++, 1, "Display", A(C_ACCENT, A_BOLD), wd - 2);
        snprintf(buf, sizeof buf, " %dx%d %s", W, H, ZL.displays ? ZL.display_names : "");
        put(w, y++, 1, buf, A_NORMAL, wd - 2);
    }
    if (h - y > 4) {
        put(w, h - 3, 1, "Keys", A(C_ACCENT, A_BOLD), wd - 2);
        put(w, h - 2, 1, " 1-9 open  j/k move", A(C_DIM, 0), wd - 2);
        put(w, h - 1, 1, " Enter pick  esc back", A(C_DIM, 0), wd - 2);
    }
}

/* ---- text views ---------------------------------------------------- */

typedef struct {
    screen_t s;
    pager_t p;
    char *text;
    int svc; /* -1 for static text */
} textview_t;

static void tv_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    textview_t *t = (textview_t *)s;
    pager_draw(&t->p, w, 0, 0, h, wd, t->text);
}

static int tv_key(screen_t *s, int k)
{
    textview_t *t = (textview_t *)s;
    int h, w;
    ui_main_size(&h, &w);
    return pager_key(&t->p, k, h);
}

static void tv_destroy(screen_t *s)
{
    textview_t *t = (textview_t *)s;
    pager_free(&t->p);
    free(t->text);
    free(t);
}

screen_t *textview_new(const char *title, char *text)
{
    textview_t *t = xcalloc(1, sizeof *t);
    screen_init(&t->s, title, "j/k:scroll space:page esc:back");
    pager_init(&t->p, 0);
    t->text = text;
    t->svc = -1;
    t->s.draw = tv_draw;
    t->s.key = tv_key;
    t->s.destroy = tv_destroy;
    return &t->s;
}

static void log_tick(screen_t *s)
{
    textview_t *t = (textview_t *)s;
    free(t->text);
    t->text = svc_tail(t->svc, 300);
    if (!*t->text) {
        free(t->text);
        t->text = xstrdup("(log is empty)");
    }
}

screen_t *logview_new(int svc)
{
    char title[64];
    snprintf(title, sizeof title, "%s log", SERVICES[svc].name);
    screen_t *s = textview_new(title, NULL);
    textview_t *t = (textview_t *)s;
    t->svc = svc;
    t->p.follow = 1;
    s->tick = log_tick;
    s->tick_ms = 1000;
    log_tick(s);
    return s;
}

/* ---- home ---------------------------------------------------------- */

typedef struct {
    screen_t s;
    listpos_t p;
    msglist_t recent; /* large layout: inbox preview */
} home_t;

enum { H_INBOX, H_OUTBOX, H_COMPOSE, H_CONNECT, H_MODEMS, H_FOLDERS, H_SETTINGS, H_SETUP, H_QUIT, H_COUNT };
static const char *const HOME_LABELS[H_COUNT] = {
    "Inbox", "Outbox", "Compose", "Connect (send/receive)", "Modems",
    "Sent & archive", "Settings", "Setup & install", "Quit",
};

static void home_right(int i, char *buf, size_t n)
{
    buf[0] = 0;
    if (i == H_INBOX) snprintf(buf, n, "%d", ZL.count_in);
    else if (i == H_OUTBOX) snprintf(buf, n, "%d", ZL.count_out);
    else if (i == H_MODEMS) {
        int a = -1;
        for (int k = 0; k < SVC_AUDIO_COUNT; k++)
            if (ZL.svc[k] >= ST_STARTING) a = k;
        scopy(buf, n, a >= 0 ? SERVICES[a].name : "off");
    }
}

static void home_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    home_t *hm = (home_t *)s;
    int menu_w = ui_large() ? (wd > 70 ? 34 : wd / 2) : wd;
    list_fix(&hm->p, H_COUNT, h);
    char label[64], right[32];
    for (int r = 0; r < h && hm->p.top + r < H_COUNT; r++) {
        int i = hm->p.top + r;
        snprintf(label, sizeof label, "%d %s", i + 1, HOME_LABELS[i]);
        home_right(i, right, sizeof right);
        draw_row(w, r, 0, menu_w, label, right, A(C_DIM, 0), i == hm->p.sel);
    }
    if (!ui_large()) return;
    /* Large layout: recent inbox messages beside the menu. */
    int x = menu_w + 2, pw = wd - x;
    vline_at(w, 0, menu_w, h);
    put(w, 0, x, "Recent mail", A(C_ACCENT, A_BOLD), pw);
    if (!hm->recent.n) put(w, 2, x, "Inbox is empty. Connect to fetch mail.", A(C_DIM, 0), pw);
    char date[24], line[256];
    for (int i = 0; i < hm->recent.n && 2 + i * 2 < h; i++) {
        message_t *m = &hm->recent.v[i];
        msg_date_short(m, date, sizeof date);
        snprintf(line, sizeof line, "%-10s %s", msg_sender(m), date);
        put(w, 1 + i * 2, x, line, A(C_DIM, 0), pw);
        put(w, 2 + i * 2, x, msg_subject(m), A_NORMAL, pw);
    }
}

static void home_show(screen_t *s)
{
    home_t *hm = (home_t *)s;
    zl_refresh();
    msglist_free(&hm->recent);
    mbox_list(zl_call(), "in", &hm->recent);
}

static void home_open(home_t *hm, int i)
{
    hm->p.sel = i;
    switch (i) {
    case H_INBOX: ui_push(folder_new("in")); break;
    case H_OUTBOX: ui_push(folder_new("out")); break;
    case H_COMPOSE: ui_push(compose_new("", "", "")); break;
    case H_CONNECT: ui_push(connect_new()); break;
    case H_MODEMS: ui_push(modems_new()); break;
    case H_FOLDERS: {
        static const char *const o[] = {"Sent", "Archive"};
        int c = ui_choose("Folder", o, 2, 0);
        if (c >= 0) ui_push(folder_new(c ? "archive" : "sent"));
        break;
    }
    case H_SETTINGS: ui_push(settings_new()); break;
    case H_SETUP: ui_push(setup_new()); break;
    case H_QUIT: ui_quit(); break;
    }
}

static int home_key(screen_t *s, int k)
{
    home_t *hm = (home_t *)s;
    int h, w;
    ui_main_size(&h, &w);
    /* q quits; Esc gets pressed repeatedly to go back, so it asks first.
     * (In framebuffer mode, holding Esc quits straight away.) */
    if (k == 'q' || (k == K_ESC && ui_confirm("Quit ZeroLink?", NULL))) {
        ui_quit();
        return 1;
    }
    if (k == K_ESC) return 1;
    if (list_nav(&hm->p, H_COUNT, k, h)) return 1;
    if (key_enter(k)) home_open(hm, hm->p.sel);
    else if (key_digit(k) >= 0 && key_digit(k) < H_COUNT) home_open(hm, key_digit(k));
    else return 0;
    return 1;
}

static void home_destroy(screen_t *s)
{
    home_t *hm = (home_t *)s;
    msglist_free(&hm->recent);
    free(hm);
}

screen_t *home_new(void)
{
    home_t *hm = xcalloc(1, sizeof *hm);
    screen_init(&hm->s, "ZeroLink", "Enter/1-9:open  q:quit");
    hm->s.draw = home_draw;
    hm->s.key = home_key;
    hm->s.show = home_show;
    hm->s.destroy = home_destroy;
    return &hm->s;
}

/* ---- first run ----------------------------------------------------- */

void first_run(void)
{
    ui_message("Welcome to ZeroLink! Let's set your callsign. You can change everything later in "
               "Settings.",
               "Welcome");
    char *call = ui_prompt("Your callsign", "", PROMPT_UPPER);
    if (call) {
        char *t = str_trim(call);
        str_upper(t);
        cfg_set_str(&ZL.cfg, "station.callsign", t);
    }
    free(call);
    char *grid = ui_prompt("Grid locator (optional)", "", 0);
    if (grid && valid_locator(grid)) cfg_set_str(&ZL.cfg, "station.locator", str_trim(grid));
    free(grid);
    zl_save();
    zl_refresh();
    if (!pat_binary() &&
        ui_confirm("Pat (the Winlink engine) is not installed. Open Setup to install Pat and the modems?",
                   NULL))
        ui_push(setup_new());
}
