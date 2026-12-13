#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "listen.h"
#include "paths.h"
#include "pat.h"
#include "proc.h"
#include "devices.h"
#include "zl.h"

/* ---- connect ------------------------------------------------------- */

typedef struct {
    screen_t s;
    int transport;
    char target[32], freq[24];
    int send_only;
    listpos_t p;
} connect_t;

static void load_target(connect_t *c)
{
    char key[64];
    snprintf(key, sizeof key, "last_target.%s", TRANSPORTS[c->transport].name);
    scopy(c->target, sizeof c->target, cfg_str(&ZL.cfg, key, ""));
    c->freq[0] = 0;
}

static int not_telnet(screen_t *s) { return ((connect_t *)s)->transport != TR_TELNET; }
static void v_mode(screen_t *s, char *b, size_t n) { scopy(b, n, TRANSPORTS[((connect_t *)s)->transport].title); }
static void v_target(screen_t *s, char *b, size_t n) { connect_t *c = (connect_t *)s; scopy(b, n, *c->target ? c->target : "<pick or type>"); }
static void v_find(screen_t *s, char *b, size_t n) { (void)s; scopy(b, n, "(pat rmslist)"); }
static void v_send_only(screen_t *s, char *b, size_t n) { scopy(b, n, ((connect_t *)s)->send_only ? "yes" : "no"); }

static void v_freq(screen_t *s, char *b, size_t n)
{
    connect_t *c = (connect_t *)s;
    if (!*c->freq) scopy(b, n, "-");
    else snprintf(b, n, "%s%s", c->freq, cfg_bool(&ZL.cfg, "rig.enabled") ? "" : " (tune radio)");
}

static void v_favs(screen_t *s, char *b, size_t n)
{
    (void)s;
    snprintf(b, n, "%d saved", cJSON_GetArraySize(cfg_node(&ZL.cfg, "favorites")));
}

static void e_mode(screen_t *s)
{
    connect_t *c = (connect_t *)s;
    const char *o[TR_COUNT];
    for (int i = 0; i < TR_COUNT; i++) o[i] = TRANSPORTS[i].title;
    int i = ui_choose("Mode", o, TR_COUNT, c->transport);
    if (i >= 0 && i != c->transport) {
        c->transport = i;
        load_target(c);
    }
}

static void e_target(screen_t *s)
{
    connect_t *c = (connect_t *)s;
    char *v = ui_prompt("Gateway callsign", c->target, PROMPT_UPPER);
    if (v) {
        char *t = str_trim(v);
        str_upper(t);
        scopy(c->target, sizeof c->target, t);
        free(v);
    }
}

static void e_freq(screen_t *s)
{
    connect_t *c = (connect_t *)s;
    char *v = ui_prompt("Dial frequency kHz", c->freq, 0);
    if (v) {
        scopy(c->freq, sizeof c->freq, str_trim(v));
        free(v);
    }
}

static void e_send_only(screen_t *s) { ((connect_t *)s)->send_only ^= 1; }

static void v_tries(screen_t *s, char *b, size_t n)
{
    connect_t *c = (connect_t *)s;
    int lim = connect_time_limit(&ZL.cfg, c->transport);
    if (lim) snprintf(b, n, "%d (%d:%02d)", connect_tries(&ZL.cfg), lim / 60, lim % 60);
    else snprintf(b, n, "%d", connect_tries(&ZL.cfg));
}

static void e_tries(screen_t *s) { (void)s; edit_connect_tries(); }

/* A station was picked: tune to it now, so the operator can hear the
 * channel. Only Connect transmits. */
static void tune_to(const connect_t *c)
{
    if (!*c->freq) return;
    if (!cfg_bool(&ZL.cfg, "rig.enabled")) {
        ui_notify("No rig control: tune to %s kHz", c->freq);
        return;
    }
    ui_notify("Tuning to %s kHz...", c->freq);
    ui_redraw();
    char msg[256];
    int rc = rig_tune(&ZL.cfg, c->freq, c->transport == TR_ARDOP || c->transport == TR_MERCURY, NULL, msg, sizeof msg);
    ui_notify("%s", "");
    zl_refresh();
    if (rc == 0) {
        ui_notify("Tuned to %s", msg);
    } else {
        char *t = xasprintf("%s is selected, but the radio was not tuned: %s", c->target, msg);
        ui_message(t, "Rig control");
        free(t);
    }
}

static void e_find(screen_t *s)
{
    connect_t *c = (connect_t *)s;
    if (!pat_binary()) {
        ui_message("Pat is not installed. Use Setup & install.", NULL);
        return;
    }
    const char *band = "";
    static const char *const bands[] = {"any", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "10m"};
    if (c->transport == TR_ARDOP || c->transport == TR_MERCURY) {
        int b = ui_choose("Band", bands, 9, 0);
        if (b < 0) return;
        band = b ? bands[b] : "";
    }
    ui_notify("Fetching gateway list...");
    ui_redraw();
    gateway_t *gws;
    char *raw;
    int picked = 0;
    int n = pat_rmslist(c->transport, &ZL.cfg, band, &gws, &raw);
    ui_notify("%s", "");
    if (!n) {
        size_t l = strlen(raw);
        ui_message(*raw ? raw + (l > 300 ? l - 300 : 0) : "No gateways found.", "rmslist");
    } else {
        char **labels = xcalloc((size_t)n, sizeof(char *));
        for (int i = 0; i < n; i++) {
            labels[i] = xmalloc(128);
            gateway_label(&gws[i], labels[i], 128);
        }
        char title[48];
        snprintf(title, sizeof title, "%d gateways", n);
        int i = ui_choose(title, (const char *const *)labels, n, 0);
        if (i >= 0) {
            scopy(c->target, sizeof c->target, gws[i].call);
            if (!url_freq(gws[i].url, c->freq, sizeof c->freq)) scopy(c->freq, sizeof c->freq, gws[i].dial);
            picked = 1;
        }
        for (int k = 0; k < n; k++) free(labels[k]);
        free(labels);
    }
    free(gws);
    free(raw);
    if (picked) tune_to(c);
}

static void e_favs(screen_t *s)
{
    connect_t *c = (connect_t *)s;
    cJSON *favs = cfg_node(&ZL.cfg, "favorites");
    if (!cJSON_IsArray(favs)) {
        cfg_set_node(&ZL.cfg, "favorites", cJSON_CreateArray());
        favs = cfg_node(&ZL.cfg, "favorites");
    }
    int n = cJSON_GetArraySize(favs);
    char **labels = xcalloc((size_t)n + 1, sizeof(char *));
    for (int i = 0; i < n; i++) {
        cJSON *f = cJSON_GetArrayItem(favs, i);
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(f, "name"));
        const char *tr = cJSON_GetStringValue(cJSON_GetObjectItem(f, "transport"));
        const char *tg = cJSON_GetStringValue(cJSON_GetObjectItem(f, "target"));
        labels[i] = xasprintf("%s  %s %s", name ? name : "?", tr ? tr : "", tg ? tg : "");
    }
    labels[n] = xstrdup("+ Save current as favorite");
    int i = ui_choose("Favorites", (const char *const *)labels, n + 1, 0);
    for (int k = 0; k <= n; k++) free(labels[k]);
    free(labels);
    if (i < 0) return;
    if (i == n) {
        if (c->transport != TR_TELNET && !*c->target) {
            ui_message("Set a gateway first.", NULL);
            return;
        }
        char *name = ui_prompt("Favorite name", *c->target ? c->target : "Telnet CMS", 0);
        if (!name || !*name) {
            free(name);
            return;
        }
        cJSON *f = cJSON_CreateObject();
        cJSON_AddStringToObject(f, "name", name);
        cJSON_AddStringToObject(f, "transport", TRANSPORTS[c->transport].name);
        cJSON_AddStringToObject(f, "target", c->target);
        cJSON_AddStringToObject(f, "freq", c->freq);
        cJSON_AddItemToArray(favs, f);
        free(name);
        cfg_save(&ZL.cfg);
        ui_notify("Saved");
        return;
    }
    cJSON *f = cJSON_GetArrayItem(favs, i);
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(f, "name"));
    static const char *const acts[] = {"Use", "Delete"};
    int a = ui_choose(name ? name : "Favorite", acts, 2, 0);
    if (a == 0) {
        const char *tr = cJSON_GetStringValue(cJSON_GetObjectItem(f, "transport"));
        int t = tr ? transport_by_name(tr) : -1;
        c->transport = t >= 0 ? t : TR_ARDOP;
        const char *tg = cJSON_GetStringValue(cJSON_GetObjectItem(f, "target"));
        const char *fq = cJSON_GetStringValue(cJSON_GetObjectItem(f, "freq"));
        scopy(c->target, sizeof c->target, tg ? tg : "");
        scopy(c->freq, sizeof c->freq, fq ? fq : "");
    } else if (a == 1) {
        cJSON_DeleteItemFromArray(favs, i);
        cfg_save(&ZL.cfg);
    }
}

static void do_connect(screen_t *s)
{
    connect_t *c = (connect_t *)s;
    if (!pat_binary()) {
        ui_message("Pat is not installed. Use Setup & install.", NULL);
        return;
    }
    strv probs;
    sv_init(&probs);
    if (cfg_problems(&ZL.cfg, &probs)) {
        char *j = sv_join(&probs, "\n");
        char *t = xasprintf("Fix in Settings:\n%s", j);
        ui_message(t, NULL);
        free(t);
        free(j);
        sv_free(&probs);
        return;
    }
    sv_free(&probs);
    if (c->transport != TR_TELNET && !*c->target) {
        ui_message("Choose a gateway first.", NULL);
        return;
    }
    char key[64];
    cfg_set_str(&ZL.cfg, "ui.last_transport", TRANSPORTS[c->transport].name);
    snprintf(key, sizeof key, "last_target.%s", TRANSPORTS[c->transport].name);
    cfg_set_str(&ZL.cfg, key, c->target);
    zl_save();
    char url[256];
    pat_connect_url(c->transport, c->target, &ZL.cfg, c->freq, url, sizeof url);
    ui_push(session_new(url, TRANSPORTS[c->transport].service, c->send_only));
}

static const field_t CONNECT_FIELDS[] = {
    {"Mode", v_mode, e_mode, NULL},
    {"Gateway", v_target, e_target, not_telnet},
    {"Find gateway", v_find, e_find, not_telnet},
    {"Dial kHz", v_freq, e_freq, not_telnet},
    {"Favorites", v_favs, e_favs, NULL},
    {"Tries", v_tries, e_tries, not_telnet},
    {"Send only", v_send_only, e_send_only, NULL},
    {">> Connect", NULL, do_connect, NULL},
};
#define NCONNECT ((int)(sizeof CONNECT_FIELDS / sizeof CONNECT_FIELDS[0]))

static void connect_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    connect_t *c = (connect_t *)s;
    form_draw(s, CONNECT_FIELDS, NCONNECT, &c->p, w, 0, 0, h, wd);
    if (ui_large() && h > NCONNECT + 4) {
        char url[256];
        pat_connect_url(c->transport, *c->target ? c->target : "CALL", &ZL.cfg, c->freq, url, sizeof url);
        hline_at(w, NCONNECT + 1, 0, wd);
        put(w, NCONNECT + 2, 0, "Pat will run:", A(C_DIM, 0), wd);
        char line[300];
        snprintf(line, sizeof line, "pat connect %s", url);
        put(w, NCONNECT + 3, 0, line, A_NORMAL, wd);
        int svc = TRANSPORTS[c->transport].service;
        if (svc >= 0) {
            snprintf(line, sizeof line, "Modem: %s (%s)", SERVICES[svc].title, svc_state_name(ZL.svc[svc]));
            put(w, NCONNECT + 4, 0, line, state_attr(ZL.svc[svc]), wd);
        }
    }
}

static int connect_key(screen_t *s, int k)
{
    connect_t *c = (connect_t *)s;
    if (k == 'c') {
        do_connect(s);
        return 1;
    }
    return form_key(s, CONNECT_FIELDS, NCONNECT, &c->p, k);
}

static void connect_destroy(screen_t *s) { free(s); } /* also used by modems */

screen_t *connect_new(void)
{
    connect_t *c = xcalloc(1, sizeof *c);
    screen_init(&c->s, "Connect", "Enter:edit c:connect esc:back");
    int t = transport_by_name(cfg_str(&ZL.cfg, "ui.last_transport", "ardop"));
    c->transport = t >= 0 ? t : TR_ARDOP;
    load_target(c);
    c->s.draw = connect_draw;
    c->s.key = connect_key;
    c->s.destroy = connect_destroy;
    return &c->s;
}

/* ---- session ------------------------------------------------------- */

typedef struct {
    screen_t s;
    char url[256];
    int service, send_only, started, failed, aborts;
    proc_t proc;
    int have_proc;
    strv pre; /* lines shown before pat's own output */
    pager_t p, modem_log;
    char *answered;
    /* Mercury's connect time limit (connect.tries x MERCURY_TRY_SECONDS). */
    int limit_s, connected, scanned, timed_out;
    long long started_ms;
    /* Listening before the call: nothing is sent until the channel is clear. */
    listen_t l;
    int listening, listened, stopped, busy_seen;
    long long was_hz; /* tune the radio back here afterwards, 0 = no */
} session_t;

#define HINT_SESSION "x:abort i:input esc:back"
#define HINT_LISTEN "x:stop o:call anyway esc:back"

static int is_hf(const session_t *x) { return x->service == SVC_ARDOP || x->service == SVC_MERCURY; }

static char *session_text(session_t *x)
{
    sbuf b;
    sb_init(&b);
    for (int i = 0; i < x->pre.n; i++) sb_printf(&b, "%s\n", x->pre.v[i]);
    if (x->listening) {
        char d[96];
        busy_describe(&x->l.b, d, sizeof d);
        long clear = (long)busy_clear_seconds(&x->l.b);
        sb_printf(&b, "Hearing: %s\n", d);
        if (x->l.b.now == HEAR_DATA) sb_puts(&b, "BUSY: in use. Waiting; nothing is sent.\n");
        else sb_printf(&b, "Clear for %ld of %d s.\n", clear > x->l.need_s ? (long)x->l.need_s : clear, x->l.need_s);
    }
    if (x->stopped) sb_puts(&b, "-- stopped; nothing was sent --\n");
    if (x->have_proc) {
        for (int i = 0; i < x->proc.lines.n; i++) sb_printf(&b, "%s\n", x->proc.lines.v[i]);
        if (x->proc.partial.len) sb_printf(&b, "%s\n", x->proc.partial.s);
        if (x->timed_out)
            sb_printf(&b, "-- no connection after %d tries (%d s); stopped. Change Tries on the Connect screen --\n",
                      connect_tries(&ZL.cfg), x->limit_s);
        if (!proc_running(&x->proc))
            sb_puts(&b, x->proc.status ? "-- pat exited with an error --" : "-- session complete --");
    }
    return sb_steal(&b);
}

static void session_call(session_t *x);

static void session_stop_listening(session_t *x)
{
    if (x->listening) listen_close(&x->l);
    x->listening = 0;
    x->s.hint = HINT_SESSION;
    x->s.tick_ms = 500;
}

static void session_retune(session_t *x)
{
    listen_restore(&ZL.cfg, x->was_hz);
    x->was_hz = 0;
}

/* Can't listen: sending blind is the operator's decision. */
static void session_cant_listen(session_t *x, const char *why)
{
    session_stop_listening(x);
    sv_pushf(&x->pre, "Can't listen first: %s.", why);
    char *q = xasprintf("ZeroLink can't hear whether the frequency is in use: %s. Call anyway?", why);
    int yes = ui_confirm(q, "Busy check");
    free(q);
    if (yes) {
        session_call(x);
    } else {
        x->stopped = 1;
        session_retune(x);
    }
}

/* Listen first (Settings -> Busy check), then call. Every way out of here
 * that isn't a clear channel or the operator's say-so sends nothing. */
static void session_start(session_t *x)
{
    x->started = 1;
    if (x->service < 0 || !busy_wait_on(&ZL.cfg) || !svc_installed(x->service)) {
        session_call(x);
        return;
    }
    char msg[256], khz[32];
    url_freq(x->url, khz, sizeof khz);
    if (listen_prepare(&ZL.cfg, is_hf(x), khz, &x->was_hz, msg, sizeof msg) < 0) {
        zl_refresh();
        session_cant_listen(x, msg);
        return;
    }
    zl_refresh();
    sv_pushf(&x->pre, "Listening on %s before calling...", msg);
    if (listen_open(&x->l, &ZL.cfg, msg, sizeof msg) < 0) {
        session_cant_listen(x, msg);
        return;
    }
    x->listening = 1;
    x->s.hint = HINT_LISTEN;
    x->s.tick_ms = 250;
}

static void session_listen_tick(session_t *x)
{
    char msg[200];
    int rc = listen_poll(&x->l, msg, sizeof msg);
    if (rc < 0) {
        session_cant_listen(x, msg);
        return;
    }
    if (x->l.b.now == HEAR_DATA && !x->busy_seen) {
        char d[96];
        busy_describe(&x->l.b, d, sizeof d);
        sv_pushf(&x->pre, "Heard a %s.", d);
        x->busy_seen = 1;
    }
    if (rc == 0) return;
    sv_pushf(&x->pre, "Clear: no data for %d s (listened %ld s).", x->l.need_s, (long)busy_seconds(&x->l.b));
    session_stop_listening(x);
    x->listened = 1;
    ui_redraw();
    session_call(x);
}

static void session_call(session_t *x)
{
    if (x->service >= 0) {
        const svc_spec_t *sp = &SERVICES[x->service];
        if (!svc_installed(x->service)) {
            sv_pushf(&x->pre, "%s is not installed.", sp->title);
            sv_push(&x->pre, "Install it from Setup & install.");
            x->failed = 1;
            return;
        }
        if (!svc_ready(&ZL.cfg, x->service)) {
            sv_pushf(&x->pre, "Starting %s...", sp->title);
            ui_redraw();
            char msg[256];
            if (svc_start(&ZL.cfg, x->service, msg, sizeof msg) < 0 ||
                !svc_wait_ready(&ZL.cfg, x->service, 15000)) {
                sv_pushf(&x->pre, "Modem failed: %s", msg);
                char *tail = svc_tail(x->service, 8);
                char *save = NULL;
                for (char *l = strtok_r(tail, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) sv_push(&x->pre, l);
                free(tail);
                x->failed = 1;
                zl_refresh();
                return;
            }
            sv_push(&x->pre, "Modem ready.");
            zl_refresh();
        }
        /* HF: the radio in its data mode (USB-D, or USB at the widest filter). */
        if (is_hf(x)) {
            char m[200];
            int rc = rig_prepare_data_mode(&ZL.cfg, m, sizeof m);
            if (rc == 0) sv_pushf(&x->pre, "Radio: %s", m);
            else if (rc < 0) sv_pushf(&x->pre, "Radio: could not set the mode (%s). Check it is USB-D/USB.", m);
        }
    }
    sv_pushf(&x->pre, "$ pat connect %s", x->url);
    strv argv;
    sv_init(&argv);
    pat_connect_argv(x->url, x->send_only, x->listened, &argv);
    char log[ZL_PATH];
    snprintf(log, sizeof log, "%s/pat-session.log", path_log_dir());
    for (int t = 0; t < TR_COUNT; t++)
        if (x->service >= 0 && TRANSPORTS[t].service == x->service) x->limit_s = connect_time_limit(&ZL.cfg, t);
    if (x->limit_s)
        sv_pushf(&x->pre, "Gives up after %d tries (%d s) without a connection.", connect_tries(&ZL.cfg), x->limit_s);
    if (proc_spawn(&x->proc, argv.v, log) == 0) {
        x->have_proc = 1;
        x->started_ms = now_ms();
        x->s.watch_fd = x->proc.out_fd;
    } else {
        sv_push(&x->pre, "Could not start pat.");
        x->failed = 1;
    }
    sv_free(&argv);
}

static void session_tick(screen_t *s)
{
    session_t *x = (session_t *)s;
    if (x->listening) {
        session_listen_tick(x);
        return;
    }
    if (!x->have_proc) return;
    proc_read(&x->proc);
    x->s.watch_fd = x->proc.out_fd;
    if (!proc_running(&x->proc)) {
        session_retune(x);
        x->s.tick_ms = 0;
        return;
    }
    for (; x->scanned < x->proc.lines.n; x->scanned++)
        if (pat_line_connected(x->proc.lines.v[x->scanned])) x->connected = 1;
    if (x->limit_s && !x->connected && !x->timed_out && now_ms() - x->started_ms > x->limit_s * 1000LL) {
        x->timed_out = 1;
        proc_interrupt(&x->proc);
        ui_notify("No connection after %d tries; stopping", connect_tries(&ZL.cfg));
        return;
    }
    /* Pat can sit out the modem's own dial timeout after Ctrl-C. */
    if (x->timed_out && now_ms() - x->started_ms > x->limit_s * 1000LL + 10000) {
        proc_kill(&x->proc);
        return;
    }
    const char *partial = x->proc.partial.s ? x->proc.partial.s : "";
    if (pat_account_prompt(partial) && (!x->answered || strcmp(x->answered, partial) != 0)) {
        free(x->answered);
        x->answered = xstrdup(partial);
        sbuf ctx;
        sb_init(&ctx);
        int from = x->proc.lines.n > 4 ? x->proc.lines.n - 4 : 0;
        for (int i = from; i < x->proc.lines.n; i++) sb_printf(&ctx, "%s\n", x->proc.lines.v[i]);
        int yes;
        if (strcasestr(ctx.s, "account")) {
            yes = ui_confirm("Pat could not confirm your Winlink account. Continuing starts an "
                             "over-the-air account activation and a new password will be mailed "
                             "to you. Continue?",
                             "Winlink account");
        } else {
            sb_puts(&ctx, partial);
            yes = ui_confirm(ctx.s, "Pat asks");
        }
        sb_free(&ctx);
        proc_send(&x->proc, yes ? "c\n" : "a\n");
    }
}

static void session_show(screen_t *s)
{
    session_t *x = (session_t *)s;
    if (!x->started) {
        ui_redraw();
        session_start(x);
    }
}

static void session_right(screen_t *s, char *b, size_t n)
{
    session_t *x = (session_t *)s;
    if (x->failed) scopy(b, n, "failed");
    else if (x->stopped) scopy(b, n, "stopped");
    else if (x->listening)
        snprintf(b, n, "%s %lds", x->l.b.now == HEAR_DATA ? "BUSY" : "listening", (long)busy_seconds(&x->l.b));
    else if (!x->have_proc) scopy(b, n, "starting");
    else if (!proc_running(&x->proc)) scopy(b, n, x->timed_out ? "timed out" : "done");
    else if (x->limit_s && !x->connected && !x->timed_out) {
        long left = x->limit_s - (long)((now_ms() - x->started_ms) / 1000);
        snprintf(b, n, "calling %lds", left < 0 ? 0 : left);
    } else scopy(b, n, "live");
}

static void session_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    session_t *x = (session_t *)s;
    char *text = session_text(x);
    int th = h;
    if (ui_large() && x->service >= 0 && h >= 16) {
        th = h * 2 / 3;
        hline_at(w, th, 0, wd);
        char title[64];
        snprintf(title, sizeof title, " %s log ", SERVICES[x->service].name);
        put(w, th, 2, title, A(C_DIM, 0), wd - 4);
        char *tail = svc_tail(x->service, 50);
        pager_draw(&x->modem_log, w, th + 1, 0, h - th - 1, wd, tail);
        free(tail);
    }
    pager_draw(&x->p, w, 0, 0, th, wd, text);
    free(text);
}

static int session_key(screen_t *s, int k)
{
    session_t *x = (session_t *)s;
    int running = x->have_proc && proc_running(&x->proc);
    int h, w;
    ui_main_size(&h, &w);
    if (x->listening && k == 'x') {
        session_stop_listening(x);
        x->stopped = 1;
        session_retune(x);
        return 1;
    }
    if (x->listening && k == 'o') {
        if (ui_confirm(x->l.b.now == HEAR_DATA ? "The frequency is in use: calling now would interfere. Call anyway?"
                                               : "Call now without listening any longer?",
                       "Busy check") && x->listening) {
            session_stop_listening(x);
            sv_push(&x->pre, "Called without waiting, on your say-so.");
            x->listened = 1;
            session_call(x);
        }
        return 1;
    }
    if (k == 'x' && running) {
        /* Pat can sit out a modem's dial timeout after Ctrl-C; a second
         * x stops it hard. */
        if (x->aborts++ == 0) {
            proc_interrupt(&x->proc);
            ui_notify("Aborting... (x again to force)");
        } else {
            proc_kill(&x->proc);
            ui_notify("pat stopped");
        }
        return 1;
    }
    if (k == 'i' && running) {
        char *t = ui_prompt("Send to pat", "", 0);
        if (t) {
            char *line = xasprintf("%s\n", t);
            proc_send(&x->proc, line);
            free(line);
            free(t);
        }
        return 1;
    }
    if (key_back(k)) {
        if (running) {
            if (!ui_confirm("Session still running. Abort it?", NULL)) return 1;
            proc_interrupt(&x->proc);
            ui_notify("Stopping pat...");
            ui_redraw();
            for (int i = 0; i < 30 && proc_running(&x->proc); i++) usleep(100000);
            proc_kill(&x->proc); /* no-op if it already exited */
        }
        session_stop_listening(x);
        session_retune(x);
        zl_refresh();
        ui_pop();
        return 1;
    }
    return pager_key(&x->p, k, h);
}

static void session_destroy(screen_t *s)
{
    session_t *x = (session_t *)s;
    session_stop_listening(x);
    if (x->have_proc) proc_free(&x->proc);
    sv_free(&x->pre);
    pager_free(&x->p);
    pager_free(&x->modem_log);
    free(x->answered);
    free(x);
}

screen_t *session_new(const char *url, int service, int send_only)
{
    session_t *x = xcalloc(1, sizeof *x);
    screen_init(&x->s, "Session", HINT_SESSION);
    scopy(x->url, sizeof x->url, url);
    x->service = service;
    x->send_only = send_only;
    sv_init(&x->pre);
    pager_init(&x->p, 1);
    pager_init(&x->modem_log, 1);
    /* Output wakes us through watch_fd; the timer catches prompts that
     * arrive without a newline and the child's exit. */
    x->s.tick_ms = 500;
    x->s.draw = session_draw;
    x->s.key = session_key;
    x->s.show = session_show;
    x->s.tick = session_tick;
    x->s.right = session_right;
    x->s.destroy = session_destroy;
    return &x->s;
}

/* ---- modems -------------------------------------------------------- */

typedef struct {
    screen_t s;
    listpos_t p;
} modems_t;

static void modems_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    modems_t *m = (modems_t *)s;
    list_fix(&m->p, SVC_COUNT, h);
    char label[64];
    for (int i = 0; i < SVC_COUNT && i < h; i++) {
        snprintf(label, sizeof label, "%d %s", i + 1, SERVICES[i].title);
        draw_row(w, i, 0, wd, label, svc_state_name(ZL.svc[i]), state_attr(ZL.svc[i]), i == m->p.sel);
    }
    if (ui_large() && h > SVC_COUNT + 4) {
        int y = SVC_COUNT + 1;
        hline_at(w, y++, 0, wd);
        put(w, y++, 0, "Only one sound-card modem runs at a time; starting one stops the others.",
            A(C_DIM, 0), wd);
        char line[160];
        char in[128], out[128], si[64], so[64];
        audio_device(&ZL.cfg, 1, in, sizeof in);
        audio_device(&ZL.cfg, 0, out, sizeof out);
        dev_short_name(dev_root(), in, si, sizeof si);
        dev_short_name(dev_root(), out, so, sizeof so);
        snprintf(line, sizeof line, "Audio: %s / %s   PTT: %s", si, so, cfg_str(&ZL.cfg, "ptt.method", ""));
        put(w, y++, 0, line, A_NORMAL, wd);
        const radio_t *r = cfg_radio(&ZL.cfg);
        if (cfg_bool(&ZL.cfg, "rig.enabled")) {
            char port[160], sp[64];
            rig_port(&ZL.cfg, port, sizeof port);
            dev_short_name(dev_root(), port, sp, sizeof sp);
            if (cfg_int(&ZL.cfg, "rig.model", 1) == 1) scopy(sp, sizeof sp, "no port (dummy radio)");
            snprintf(line, sizeof line, "Radio: %s, Hamlib %ld on %s", r ? r->name : "custom", cfg_int(&ZL.cfg, "rig.model", 1), sp);
            put(w, y++, 0, line, A_NORMAL, wd);
        }
    }
}

static void modem_actions(int i)
{
    const svc_spec_t *sp = &SERVICES[i];
    if (!svc_installed(i)) {
        char q[128];
        snprintf(q, sizeof q, "%s is not installed. Install now?", sp->title);
        if (ui_confirm(q, NULL)) {
            const char *keys[] = {sp->component};
            install_components(keys, 1);
        }
        return;
    }
    int running = svc_pid(i) != 0;
    const char *on[] = {"Stop", "Restart", "View log", "Show command"};
    const char *off[] = {"Start", "View log", "Show command"};
    const char *rig[] = {"Test radio", "Set data mode now", running ? "Stop" : "Start", "View log", "Show command"};
    const char *const *opts = i == SVC_RIG ? rig : running ? on : off;
    int n = i == SVC_RIG ? 5 : running ? 4 : 3;
    if (i == SVC_RIG && !cfg_bool(&ZL.cfg, "rig.enabled")) {
        ui_message("No radio is set up for CAT control. Pick one in Settings -> Radio.", "Rig control");
        return;
    }
    int c = ui_choose(sp->title, opts, n, 0);
    if (c < 0) return;
    const char *choice = opts[c];
    char msg[256];
    if (!strcmp(choice, "Stop") || !strcmp(choice, "Restart")) {
        svc_stop(i, msg, sizeof msg);
        ui_notify("%s", msg);
    }
    if (!strcmp(choice, "Start") || !strcmp(choice, "Restart")) {
        zl_save();
        ui_notify("Starting %s...", sp->title);
        ui_redraw();
        if (svc_start(&ZL.cfg, i, msg, sizeof msg) < 0) {
            ui_notify("%s", msg);
            ui_push(logview_new(i));
        } else {
            ui_notify("%s", msg);
        }
    } else if (!strcmp(choice, "Test radio")) {
        char out[300];
        ui_notify("Asking the radio...");
        ui_redraw();
        int rc = rig_report(&ZL.cfg, out, sizeof out);
        ui_message(out, rc == 0 ? "Radio answered" : "No answer");
    } else if (!strcmp(choice, "Set data mode now")) {
        char out[200], msg2[256];
        if (!svc_pid(SVC_RIG) && svc_start(&ZL.cfg, SVC_RIG, msg2, sizeof msg2) < 0) {
            ui_message(msg2, "No answer");
        } else {
            int rc = rig_prepare_data_mode(&ZL.cfg, out, sizeof out);
            if (rc == 1) ui_message("Settings -> Data mode is off: ZeroLink leaves the radio's mode alone.", NULL);
            else ui_message(out, rc == 0 ? "Radio mode set" : "Could not set the mode");
        }
    } else if (!strcmp(choice, "View log")) {
        ui_push(logview_new(i));
    } else if (!strcmp(choice, "Show command")) {
        write_generated_configs(&ZL.cfg);
        strv a;
        sv_init(&a);
        build_argv(i, &ZL.cfg, NULL, &a);
        char *cmd = sv_shell_join(&a);
        sv_free(&a);
        char *extra = i == SVC_MERCURY ? mercury_ini(&ZL.cfg) : i == SVC_AX25 ? direwolf_conf(&ZL.cfg) : xstrdup("");
        ui_push(textview_new("Command", xasprintf("%s\n\n%s", cmd, extra)));
        free(cmd);
        free(extra);
    }
    zl_refresh();
}

static int modems_key(screen_t *s, int k)
{
    modems_t *m = (modems_t *)s;
    if (list_nav(&m->p, SVC_COUNT, k, 4)) return 1;
    int d = key_digit(k);
    if (d >= 0 && d < SVC_COUNT) m->p.sel = d;
    if (key_enter(k) || (d >= 0 && d < SVC_COUNT)) {
        modem_actions(m->p.sel);
        return 1;
    }
    return 0;
}

static void modems_show(screen_t *s)
{
    (void)s;
    zl_refresh();
}

screen_t *modems_new(void)
{
    modems_t *m = xcalloc(1, sizeof *m);
    screen_init(&m->s, "Modems", "Enter:actions esc:back");
    m->s.draw = modems_draw;
    m->s.key = modems_key;
    m->s.show = modems_show;
    m->s.destroy = connect_destroy; /* plain free */
    return &m->s;
}
