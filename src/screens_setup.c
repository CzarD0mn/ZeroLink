#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "about.h"
#include "busy.h"
#include "desktop.h"
#include "devices.h"
#include "installer.h"
#include "mixer.h"
#include "modems.h"
#include "radios.h"
#include "kbd.h"
#include "fbterm.h"
#include "paths.h"
#include "pat.h"
#include "sysinfo.h"
#include "zl.h"

/* ---- installing ---------------------------------------------------- */

typedef struct {
    const char *const *keys;
    int n;
} install_args_t;

static int install_fn(void *arg)
{
    install_args_t *a = arg;
    return install_run(a->keys, a->n);
}

void install_components(const char *const keys[], int n)
{
    svc_stop_all(); /* builds need the RAM; modems must not hold files */
    install_args_t a = {keys, n};
    int rc = ui_run_external(install_fn, &a);
    pat_binary_reset();
    hamlib_forget();
    ui_notify(rc == 0 ? "Install finished" : "Install failed (exit %d)", rc);
    if (rc == 0) zl_save();
    zl_refresh();
}

/* ---- doctor -------------------------------------------------------- */

char *doctor_report(const config_t *c)
{
    sbuf b;
    sb_init(&b);
    sb_puts(&b, "Tools:\n");
    for (int i = 0; i < COMPONENT_COUNT; i++) {
        if (!COMPONENTS[i].binary) continue;
        int dup = 0;
        for (int j = 0; j < i; j++) dup |= COMPONENTS[j].binary && !strcmp(COMPONENTS[j].binary, COMPONENTS[i].binary);
        if (dup) continue;
        char *v = tool_version(COMPONENTS[i].binary);
        sb_printf(&b, "  %-9s %s\n", COMPONENTS[i].binary, v ? v : "MISSING");
        free(v);
    }
    char hv[64];
    int hc = hamlib_check(hv, sizeof hv);
    if (hc == 2) sb_puts(&b, "  Hamlib has the QMX and X6200 models\n");
    else if (hc == 1) sb_printf(&b, "  Hamlib has the QMX and X6200 models (" HAMLIB_LATEST " is newer)\n");
    else if (hc == 0)
        sb_printf(&b, "  ! Hamlib %s: zerolink install hamlib-latest (Setup) gets " HAMLIB_LATEST "\n", hv);
    /* Every kind of sound device, whatever the scan setting. */
    dev_opt_t o[DEV_MAX];
    unsigned all = SCAN_USB | SCAN_BUILTIN | SCAN_HDMI;
    for (int cap = 1; cap >= 0; cap--) {
        int n = dev_audio_list(dev_root(), cap, all, NULL, o, DEV_MAX);
        sb_printf(&b, "\nSound %s:\n", cap ? "inputs" : "outputs");
        for (int i = 0; i < n; i++) sb_printf(&b, "  %-24s %s\n", o[i].value, o[i].desc);
        if (!n) sb_puts(&b, "  none found (/proc/asound)\n");
        char dev[128];
        int ok = audio_device(c, cap, dev, sizeof dev) == 0;
        sb_printf(&b, "  ZeroLink uses: %s%s\n", ok ? dev : "nothing (auto found no USB sound card)",
                  ok && !dev_audio_present(dev_root(), dev, cap) ? "  ! not plugged in" : "");
    }
    strv ports;
    sv_init(&ports);
    sb_puts(&b, "Serial ports:\n");
    int n = dev_serial_list(dev_root(), NULL, o, DEV_MAX);
    for (int i = 0; i < n; i++) sb_printf(&b, "  %-13s %s\n", o[i].label, o[i].desc);
    if (!n) sb_puts(&b, "  none\n");
    if (cfg_bool(c, "rig.enabled")) {
        const radio_t *r = cfg_radio(c);
        char port[160];
        int found = rig_port(c, port, sizeof port) == 0;
        sb_printf(&b, "Radio: %s, Hamlib model %ld, CAT %s%s, %d baud\n", r ? r->name : "custom",
                  cfg_int(c, "rig.model", 1), found ? port : "not found", found ? "" : " !", rig_baud(c));
        int want = r ? r->model : (int)cfg_int(c, "rig.model", 1);
        if (hamlib_has_model(want) == 0)
            sb_printf(&b, "  ! this Hamlib has no model %d%s: install Hamlib " HAMLIB_LATEST "\n", want,
                      r && r->fallback ? " (the older backend is used)" : "");
        else if (r && cfg_int(c, "rig.model", 1) != r->model && hamlib_has_model(r->model) == 1)
            sb_printf(&b, "  Hamlib now has model %d: the next rigctld start switches to it\n", r->model);
    } else {
        sb_puts(&b, "Radio: no CAT control (tune by hand)\n");
    }
    sb_puts(&b, "HID (CM108):\n");
    hidraw_devices(&ports);
    for (int i = 0; i < ports.n; i++) sb_printf(&b, "  %s\n", ports.v[i]);
    if (!ports.n) sb_puts(&b, "  none\n");
    sv_free(&ports);
    char names[64];
    int d = external_displays(names, sizeof names);
    sb_printf(&b, "External displays: %s\n", d ? names : "none detected");
    sb_printf(&b, "UI mode: %s\n", fbterm_active() ? "framebuffer (CardputerZero)" : "terminal");
    sv_init(&ports);
    sb_puts(&b, "Framebuffers:\n");
    framebuffers(&ports);
    for (int i = 0; i < ports.n; i++) sb_printf(&b, "  %s\n", ports.v[i]);
    if (!ports.n) sb_puts(&b, "  none\n");
    sv_clear(&ports);
    sb_puts(&b, "Keyboards:\n");
    keyboards(&ports);
    for (int i = 0; i < ports.n; i++) sb_printf(&b, "  %s\n", ports.v[i]);
    if (!ports.n) sb_puts(&b, "  none found (or no access)\n");
    sv_free(&ports);
    if (is_file(KBD_KEYMAP)) sb_printf(&b, "Keypad Sym keymap: %s\n", KBD_KEYMAP);

    strv probs;
    sv_init(&probs);
    cfg_problems(c, &probs);
    sb_printf(&b, "\nSettings:%s\n", probs.n ? "" : " OK");
    for (int i = 0; i < probs.n; i++) sb_printf(&b, "  ! %s\n", probs.v[i]);
    sv_free(&probs);
    cJSON *pc = pat_config_load();
    int have = cJSON_GetArraySize(pc) > 0;
    const char *mycall = cJSON_GetStringValue(cJSON_GetObjectItem(pc, "mycall"));
    sb_printf(&b, "Pat config: %s", have ? "found" : "missing");
    if (have) sb_printf(&b, ", mycall=%s", mycall && *mycall ? mycall : "-");
    sb_putc(&b, '\n');
    const char *pw = cJSON_GetStringValue(cJSON_GetObjectItem(pc, "secure_login_password"));
    if (have && (!pw || !*pw)) sb_puts(&b, "  ! Winlink password not set\n");
    cJSON_Delete(pc);
    sb_printf(&b, "Scripts: %s\n", path_scripts_dir());
    return sb_steal(&b);
}

/* ---- setup --------------------------------------------------------- */

typedef struct {
    screen_t s;
    listpos_t p;
    char *versions[COMPONENT_COUNT];
    int ok[COMPONENT_COUNT];
} setup_t;

#define SETUP_ROWS (COMPONENT_COUNT + 2) /* all + components + check */

static void setup_show(screen_t *s)
{
    setup_t *x = (setup_t *)s;
    for (int i = 0; i < COMPONENT_COUNT; i++) {
        free(x->versions[i]);
        x->versions[i] = COMPONENTS[i].binary ? tool_version(COMPONENTS[i].binary) : NULL;
        x->ok[i] = x->versions[i] != NULL;
        if (!strcmp(COMPONENTS[i].key, "hamlib-latest")) { /* "4.6.2" / "4.5.5, no QMX X6200" */
            char v[64];
            int hc = hamlib_check(v, sizeof v);
            free(x->versions[i]);
            x->versions[i] = hc < 0 ? NULL : xstrdup(v);
            x->ok[i] = hc == 2;
        }
    }
}

static void setup_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    setup_t *x = (setup_t *)s;
    int rows = h;
    if (ui_large() && h > SETUP_ROWS + 3) rows = SETUP_ROWS;
    list_fix(&x->p, SETUP_ROWS, rows);
    char label[96];
    for (int r = 0; r < rows && x->p.top + r < SETUP_ROWS; r++) {
        int i = x->p.top + r;
        const char *right = "";
        attr_t ra = A(C_DIM, 0);
        if (i == 0) {
            snprintf(label, sizeof label, "1 Install everything");
        } else if (i == SETUP_ROWS - 1) {
            snprintf(label, sizeof label, "  System check");
        } else {
            int c = i - 1;
            snprintf(label, sizeof label, "%c %s", i < 9 ? '1' + i : ' ', COMPONENTS[c].title);
            if (COMPONENTS[c].binary) {
                right = x->versions[c] ? x->versions[c] : "missing";
                ra = x->ok[c] ? A(C_OK, 0) : x->versions[c] ? A(C_DIM, 0) : A(C_BAD, 0);
            }
        }
        draw_row(w, r, 0, wd, label, right, ra, i == x->p.sel);
    }
    if (rows < h) {
        hline_at(w, rows, 0, wd);
        int sel = x->p.sel;
        const char *note = sel == 0 ? "Pat, Hamlib, Dire Wolf, ardopcf and Mercury. Needs internet and sudo."
                           : sel == SETUP_ROWS - 1 ? "Installed versions, sound cards, ports, displays."
                                                   : COMPONENTS[sel - 1].note;
        strv lines;
        sv_init(&lines);
        wrap_text(note, wd, &lines);
        for (int i = 0; i < lines.n && rows + 1 + i < h; i++) put(w, rows + 1 + i, 0, lines.v[i], A(C_DIM, 0), wd);
        sv_free(&lines);
    }
}

static int setup_key(screen_t *s, int k)
{
    setup_t *x = (setup_t *)s;
    int h, w;
    ui_main_size(&h, &w);
    if (list_nav(&x->p, SETUP_ROWS, k, h)) return 1;
    int d = key_digit(k);
    if (d >= 0 && d < SETUP_ROWS) x->p.sel = d;
    if (!key_enter(k) && d < 0) return 0;
    int i = x->p.sel;
    if (i == 0) {
        if (ui_confirm("Install Pat, Hamlib, Dire Wolf, ardopcf and Mercury? Needs internet and sudo. "
                       "Mercury takes a long time to build.",
                       NULL)) {
            const char *keys[] = {"all"};
            install_components(keys, 1);
        }
    } else if (i == SETUP_ROWS - 1) {
        ui_notify("Checking...");
        ui_redraw();
        ui_push(textview_new("System check", doctor_report(&ZL.cfg)));
        ui_notify("%s", ""); /* done: clear the progress notice */
        return 1;
    } else {
        const component_t *c = &COMPONENTS[i - 1];
        char q[256];
        snprintf(q, sizeof q, "%s %s? %s.", component_installed(i - 1) == 1 ? "Reinstall" : "Install", c->title,
                 c->note);
        if (ui_confirm(q, NULL)) {
            const char *keys[] = {c->key};
            install_components(keys, 1);
        }
    }
    setup_show(s);
    return 1;
}

static void setup_destroy(screen_t *s)
{
    setup_t *x = (setup_t *)s;
    for (int i = 0; i < COMPONENT_COUNT; i++) free(x->versions[i]);
    free(x);
}

screen_t *setup_new(void)
{
    setup_t *x = xcalloc(1, sizeof *x);
    screen_init(&x->s, "Setup & install", "Enter:install/update esc:back");
    x->s.draw = setup_draw;
    x->s.key = setup_key;
    x->s.show = setup_show;
    x->s.destroy = setup_destroy;
    return &x->s;
}

/* ---- settings ------------------------------------------------------ */

typedef struct {
    screen_t s;
    listpos_t p;
} settings_t;

static void changed(void)
{
    zl_save();
    zl_refresh();
    ui_notify("Saved");
}

static void show_str(char *b, size_t n, const char *key, const char *empty)
{
    const char *v = cfg_str(&ZL.cfg, key, "");
    scopy(b, n, *v ? v : empty);
}

static void edit_int(const char *key, const char *label, long lo, long hi)
{
    char cur[32];
    snprintf(cur, sizeof cur, "%ld", cfg_int(&ZL.cfg, key, 0));
    char *v = ui_prompt(label, cur, 0);
    if (!v) return;
    long x;
    if (str_to_int(v, &x) < 0 || x < lo || x > hi) {
        char m[96];
        snprintf(m, sizeof m, "Enter a whole number from %ld to %ld.", lo, hi);
        ui_message(m, NULL);
    } else {
        cfg_set_int(&ZL.cfg, key, x);
        changed();
    }
    free(v);
}

static void pick_int(const char *key, const char *title, const long *opts, int n)
{
    char *labels[8];
    int cur = 0;
    for (int i = 0; i < n; i++) {
        labels[i] = xasprintf("%ld", opts[i]);
        if (cfg_int(&ZL.cfg, key, 0) == opts[i]) cur = i;
    }
    int c = ui_choose(title, (const char *const *)labels, n, cur);
    for (int i = 0; i < n; i++) free(labels[i]);
    if (c >= 0) {
        cfg_set_int(&ZL.cfg, key, opts[c]);
        changed();
    }
}

void edit_connect_tries(void)
{
    static const int o[] = {1, 2, 3, 5, 8, 10, 12, 15, 20, 25, 30};
    enum { N = sizeof o / sizeof *o };
    char *labels[N];
    int cur = 0, now = connect_tries(&ZL.cfg);
    for (int i = 0; i < N; i++) {
        labels[i] = xasprintf("%2d%s", o[i], o[i] == 10 ? "  (default)" : "");
        if (o[i] <= now) cur = i;
    }
    int c = ui_choose("Connect tries", (const char *const *)labels, N, cur);
    for (int i = 0; i < N; i++) free(labels[i]);
    if (c >= 0) {
        cfg_set_int(&ZL.cfg, "connect.tries", o[c]);
        changed();
    }
}

static void v_tries(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%d", connect_tries(&ZL.cfg)); }
static void e_tries(screen_t *s) { (void)s; edit_connect_tries(); }

static void v_busy(screen_t *s, char *b, size_t n)
{
    (void)s;
    if (busy_wait_on(&ZL.cfg)) snprintf(b, n, "wait until %d s clear", busy_clear_needed(&ZL.cfg));
    else scopy(b, n, "off");
}

static void e_busy(screen_t *s)
{
    (void)s;
    static const int o[] = {6, 8, 10, 15, 20, 30, 60};
    enum { N = sizeof o / sizeof *o };
    char *labels[N + 1];
    int cur = busy_wait_on(&ZL.cfg) ? 0 : N, now = busy_clear_needed(&ZL.cfg);
    for (int i = 0; i < N; i++) {
        labels[i] = xasprintf("Wait until clear for %d s%s", o[i], o[i] == 8 ? "  (default)" : "");
        if (cur != N && o[i] <= now) cur = i;
    }
    labels[N] = xstrdup("Off: call without listening");
    int c = ui_choose("Busy check", (const char *const *)labels, N + 1, cur);
    for (int i = 0; i <= N; i++) free(labels[i]);
    if (c < 0) return;
    cfg_set_bool(&ZL.cfg, "busy.wait", c < N);
    if (c < N) cfg_set_int(&ZL.cfg, "busy.clear_seconds", o[c]);
    changed();
}

static int ptt_in(const char *a, const char *b, const char *c)
{
    const char *m = cfg_str(&ZL.cfg, "ptt.method", "");
    return !strcmp(m, a) || (b && !strcmp(m, b)) || (c && !strcmp(m, c));
}

static int vis_ptt_dev(screen_t *s) { (void)s; return ptt_in("rts", "dtr", "cm108"); }
static int vis_cm108(screen_t *s) { (void)s; return ptt_in("cm108", NULL, NULL); }
static int vis_gpio(screen_t *s) { (void)s; return ptt_in("gpio", NULL, NULL); }
static int vis_rig(screen_t *s) { (void)s; return cfg_bool(&ZL.cfg, "rig.enabled"); }

static void v_call(screen_t *s, char *b, size_t n) { (void)s; scopy(b, n, *cfg_callsign(&ZL.cfg) ? cfg_callsign(&ZL.cfg) : "<required>"); }
static void v_grid(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "station.locator", "-"); }
/* "auto (QMX)", "auto (none found)", "Device", "plughw:1,0" */
static void show_audio(char *b, size_t n, int capture)
{
    const char *v = cfg_str(&ZL.cfg, capture ? "audio.capture" : "audio.playback", "auto");
    char dev[128], sn[64];
    int found = audio_device(&ZL.cfg, capture, dev, sizeof dev) == 0;
    dev_short_name(dev_root(), dev, sn, sizeof sn);
    if (!*v || !strcmp(v, "auto")) snprintf(b, n, "auto (%s)", found ? sn : "none found");
    else if (!dev_audio_present(dev_root(), v, capture)) snprintf(b, n, "%s (unplugged)", sn);
    else scopy(b, n, sn);
}
static void v_in(screen_t *s, char *b, size_t n) { (void)s; show_audio(b, n, 1); }
static void v_out(screen_t *s, char *b, size_t n) { (void)s; show_audio(b, n, 0); }
static void v_profile(screen_t *s, char *b, size_t n)
{
    (void)s;
    const char *p = profile_active(&ZL.cfg);
    scopy(b, n, *p ? p : "(none)");
}

static void stop_modems_for_profile(void)
{
    int any = 0;
    for (int i = 0; i < SVC_COUNT; i++) any |= ZL.svc[i] >= ST_STARTING;
    if (!any || !ui_confirm("Modems are running with the old radio's settings. Stop them now?", "Profile")) return;
    char m[160];
    for (int i = 0; i < SVC_COUNT; i++)
        if (ZL.svc[i] >= ST_STARTING) svc_stop(i, m, sizeof m);
}

static char *ask_profile_name(const char *title, const char *initial)
{
    for (;;) {
        char *v = ui_prompt(title, initial, 0);
        if (!v) return NULL;
        char *t = str_trim(v);
        if (!*t || strlen(t) > 40) {
            free(v);
            ui_message("1 to 40 characters.", title);
            continue;
        }
        if (profile_exists(&ZL.cfg, t)) {
            ui_message("There is already a profile with that name.", title);
            free(v);
            continue;
        }
        char *r = xstrdup(t);
        free(v);
        return r;
    }
}

static void e_profile(screen_t *s)
{
    (void)s;
    strv names;
    sv_init(&names);
    profile_names(&ZL.cfg, &names);
    const char *act = profile_active(&ZL.cfg);
    int n = names.n, cur = 0;
    char **labels = xcalloc((size_t)n + 1, sizeof(char *));
    for (int i = 0; i < n; i++) {
        labels[i] = xasprintf("%s%s", names.v[i], !strcmp(names.v[i], act) ? "  (in use)" : "");
        if (!strcmp(names.v[i], act)) cur = i;
    }
    labels[n] = xstrdup("+ Save current radio settings as...");
    int c = ui_choose("Radio profiles", (const char *const *)labels, n + 1, n ? cur : 0);
    for (int i = 0; i <= n; i++) free(labels[i]);
    free(labels);
    if (c == n) {
        const radio_t *r = cfg_radio(&ZL.cfg);
        char *name = ask_profile_name("Profile name", r ? r->name : "");
        if (name && profile_save_as(&ZL.cfg, name) == 0) {
            changed();
            ui_notify("Saved profile %s", name);
        }
        free(name);
    } else if (c >= 0) {
        char name[64];
        scopy(name, sizeof name, names.v[c]);
        static const char *const acts[] = {"Use this radio", "Rename", "Delete"};
        int a = ui_choose(name, acts, 3, 0);
        if (a == 0) {
            profile_use(&ZL.cfg, name);
            changed();
            stop_modems_for_profile();
            zl_refresh();
            ui_notify("Using %s", name);
        } else if (a == 1) {
            char *to = ask_profile_name("New name", name);
            if (to && profile_rename(&ZL.cfg, name, to) == 0) changed();
            free(to);
        } else if (a == 2) {
            char *q = xasprintf("Delete the profile %s? The current settings stay as they are.", name);
            if (ui_confirm(q, "Profile") && profile_delete(&ZL.cfg, name) == 0) changed();
            free(q);
        }
    }
    sv_free(&names);
}

static int vis_menu(screen_t *s)
{
    (void)s;
    return desktop_session() || desktop_entry_present();
}
static void v_menu(screen_t *s, char *b, size_t n)
{
    (void)s;
    char p[ZL_PATH];
    desktop_entry_path(p, sizeof p);
    scopy(b, n, is_file(p) ? "added" : desktop_entry_present() ? "system-wide" : "not added");
}
static void e_menu(screen_t *s)
{
    (void)s;
    char p[ZL_PATH], m[ZL_PATH + 64];
    desktop_entry_path(p, sizeof p);
    int have = is_file(p);
    if (!ui_confirm(have ? "Remove ZeroLink from the desktop's application menu?"
                         : "Add ZeroLink to the desktop's application menu (opens in a terminal window)?",
                    "Menu entry"))
        return;
    if (have) desktop_entry_remove(m, sizeof m);
    else desktop_entry_install(m, sizeof m);
    cfg_set_bool(&ZL.cfg, "ui.desktop_offered", 1);
    cfg_save(&ZL.cfg);
    ui_message(m, "Menu entry");
}

static void show_level(char *b, size_t n, int capture)
{
    int l = cfg_level(&ZL.cfg, capture);
    if (l == LEVEL_UNSET) scopy(b, n, "card's own");
    else snprintf(b, n, "%d%%", l);
}
static void v_inlvl(screen_t *s, char *b, size_t n) { (void)s; show_level(b, n, 1); }
static void v_outlvl(screen_t *s, char *b, size_t n) { (void)s; show_level(b, n, 0); }
static void e_inlvl(screen_t *s) { (void)s; ui_push(levels_new(1)); }
static void e_outlvl(screen_t *s) { (void)s; ui_push(levels_new(0)); }
static void v_scan(screen_t *s, char *b, size_t n)
{
    (void)s;
    char f[64];
    dev_scan_format(dev_scan_parse(cfg_str(&ZL.cfg, "audio.scan", "usb")), f, sizeof f);
    scopy(b, n, f);
}
static void v_ptt(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "ptt.method", "vox"); }
static void v_pttdev(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "ptt.device", "-"); }
static void v_cm108(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, "ptt.cm108_gpio", 3)); }
static void v_gpio(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, "ptt.gpio_pin", 17)); }
static void v_rig(screen_t *s, char *b, size_t n)
{
    (void)s;
    const radio_t *r = cfg_radio(&ZL.cfg);
    if (!cfg_bool(&ZL.cfg, "rig.enabled")) scopy(b, n, "none (tune by hand)");
    else if (r) scopy(b, n, r->name);
    else snprintf(b, n, "Hamlib model %ld", cfg_int(&ZL.cfg, "rig.model", 1));
}
static void v_rigmodel(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, "rig.model", 1)); }
static void v_rigdev(screen_t *s, char *b, size_t n)
{
    (void)s;
    const char *v = cfg_str(&ZL.cfg, "rig.device", "auto");
    char port[160], sn[64];
    int found = rig_port(&ZL.cfg, port, sizeof port) == 0;
    dev_short_name(dev_root(), port, sn, sizeof sn);
    if (!*v || !strcmp(v, "auto")) snprintf(b, n, "auto (%s)", found ? sn : "none found");
    else scopy(b, n, sn);
}
static void v_datamode(screen_t *s, char *b, size_t n)
{
    (void)s;
    const radio_t *r = cfg_radio(&ZL.cfg);
    if (!cfg_bool(&ZL.cfg, "rig.data_mode")) scopy(b, n, "off (leave the radio)");
    else snprintf(b, n, "%s before HF connects", r && !strcmp(r->data_mode, "USB") ? "USB" : "USB-D");
}
static int vis_custom_rig(screen_t *s) { (void)s; return cfg_bool(&ZL.cfg, "rig.enabled") && !cfg_radio(&ZL.cfg); }
static void v_ardbw(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld Hz", cfg_int(&ZL.cfg, "ardop.bandwidth", 500)); }
static void v_merbw(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld Hz", cfg_int(&ZL.cfg, "mercury.bandwidth", 2300)); }
static void v_ax25(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, "ax25.modem", 1200)); }
static void v_stop(screen_t *s, char *b, size_t n) { (void)s; scopy(b, n, cfg_bool(&ZL.cfg, "ui.stop_modems_on_exit") ? "yes" : "no"); }
static void v_layout(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "ui.layout", "auto"); }
static void v_adv(screen_t *s, char *b, size_t n) { (void)s; scopy(b, n, "ports, extra args"); }

static void v_rigbaud(screen_t *s, char *b, size_t n)
{
    (void)s;
    long v = cfg_int(&ZL.cfg, "rig.baud", 0);
    int d = rig_baud(&ZL.cfg);
    if (v) snprintf(b, n, "%ld", v);
    else if (d) snprintf(b, n, "auto (%d)", d);
    else scopy(b, n, "Hamlib default");
}

static void v_lcdfont(screen_t *s, char *b, size_t n)
{
    (void)s;
    scopy(b, n, cfg_str(&ZL.cfg, "ui.lcd_font", "6x12"));
}

static void v_monfont(screen_t *s, char *b, size_t n)
{
    (void)s;
    scopy(b, n, cfg_str(&ZL.cfg, "ui.monitor_font", "auto"));
}

/* The font settings belong to the framebuffer mode: show them on a
 * CardputerZero (or whenever that mode is running). */
static int on_cardputer(screen_t *s)
{
    (void)s;
    return fbterm_active() || is_file(KBD_KEYMAP);
}

static void v_pw(screen_t *s, char *b, size_t n)
{
    (void)s;
    if (!pat_binary()) {
        scopy(b, n, "(install Pat first)");
        return;
    }
    char *pw = pat_get_password();
    scopy(b, n, *pw ? "set" : "<not set>");
    free(pw);
}

static void e_call(screen_t *s)
{
    (void)s;
    char *v = ui_prompt("Callsign", cfg_callsign(&ZL.cfg), PROMPT_UPPER);
    if (!v) return;
    char *t = str_trim(v);
    str_upper(t);
    char q[96];
    snprintf(q, sizeof q, "'%s' does not look like a callsign. Use it anyway?", t);
    if (!*t || valid_callsign(t) || ui_confirm(q, NULL)) {
        cfg_set_str(&ZL.cfg, "station.callsign", t);
        changed();
    }
    free(v);
}

static void e_grid(screen_t *s)
{
    (void)s;
    char *v = ui_prompt("Maidenhead grid (e.g. EM12ab)", cfg_str(&ZL.cfg, "station.locator", ""), 0);
    if (!v) return;
    if (!valid_locator(v)) ui_message("Grid must look like EM12 or EM12ab.", NULL);
    else {
        cfg_set_str(&ZL.cfg, "station.locator", str_trim(v));
        changed();
    }
    free(v);
}

static void e_pw(screen_t *s)
{
    (void)s;
    if (!pat_binary()) {
        ui_message("Install Pat first (Setup & install).", NULL);
        return;
    }
    char *v = ui_prompt("Winlink password", "", PROMPT_SECRET);
    if (v) {
        pat_set_password(v);
        zl_save();
        ui_notify("Password stored in Pat's config");
        free(v);
    }
}

static void pick_audio(const char *which_key, int capture)
{
    dev_opt_t o[DEV_MAX];
    unsigned scan = dev_scan_parse(cfg_str(&ZL.cfg, "audio.scan", "usb"));
    const radio_t *r = cfg_radio(&ZL.cfg);
    char autod[96];
    snprintf(autod, sizeof autod, "the %s sound card, found when a modem starts", r ? r->name : "radio's USB");
    int n = dev_audio_list(dev_root(), capture, scan, autod, o, DEV_MAX - 2);
    char *labels[DEV_MAX + 2];
    int cur = 0;
    for (int i = 0; i < n; i++) {
        labels[i] = xasprintf("%-16s %s", o[i].label, o[i].desc);
        if (!strcmp(o[i].value, cfg_str(&ZL.cfg, which_key, "auto"))) cur = i;
    }
    char f[64];
    dev_scan_format(scan, f, sizeof f);
    labels[n] = xasprintf("Scan settings... (now: %s)", f);
    labels[n + 1] = xstrdup("Type a device name...");
    int c = ui_choose(capture ? "Audio input" : "Audio output", (const char *const *)labels, n + 2, cur);
    for (int i = 0; i < n + 2; i++) free(labels[i]);
    if (c == n) {
        ui_push(audiodevs_new());
        return;
    }
    char *value = NULL;
    if (c >= 0 && c < n) value = xstrdup(o[c].value);
    else if (c == n + 1) value = ui_prompt("ALSA device", cfg_str(&ZL.cfg, which_key, ""), 0);
    if (!value || !*value) {
        free(value);
        return;
    }
    cfg_set_str(&ZL.cfg, which_key, str_trim(value));
    /* The radio's codec does both: offer the other direction on the same card. */
    const char *other = capture ? "audio.playback" : "audio.capture";
    char card[48];
    dev_audio_card(value, card, sizeof card);
    if (!strcmp(value, "auto")) {
        if (strcmp(cfg_str(&ZL.cfg, other, ""), "auto") && ui_confirm(capture ? "Output on auto as well?" : "Input on auto as well?", NULL))
            cfg_set_str(&ZL.cfg, other, "auto");
    } else if (card[0]) {
        char alt[128];
        snprintf(alt, sizeof alt, "plughw:CARD=%s,DEV=0", card);
        if (dev_audio_present(dev_root(), alt, !capture) && strcmp(cfg_str(&ZL.cfg, other, ""), alt)) {
            char q[128];
            snprintf(q, sizeof q, "Use %s for %s too?", card, capture ? "output" : "input");
            if (ui_confirm(q, NULL)) cfg_set_str(&ZL.cfg, other, alt);
        }
    }
    free(value);
    changed();
}

static void e_in(screen_t *s) { (void)s; pick_audio("audio.capture", 1); }
static void e_out(screen_t *s) { (void)s; pick_audio("audio.playback", 0); }

static void e_ptt(screen_t *s)
{
    (void)s;
    char *labels[PTT_COUNT];
    int cur = 0;
    for (int i = 0; i < PTT_COUNT; i++) {
        labels[i] = xasprintf("%-8s %s", PTT_METHODS[i], PTT_HELP[i]);
        if (!strcmp(cfg_str(&ZL.cfg, "ptt.method", ""), PTT_METHODS[i])) cur = i;
    }
    int c = ui_choose("PTT method", (const char *const *)labels, PTT_COUNT, cur);
    for (int i = 0; i < PTT_COUNT; i++) free(labels[i]);
    if (c < 0) return;
    cfg_set_str(&ZL.cfg, "ptt.method", PTT_METHODS[c]);
    if (!strcmp(PTT_METHODS[c], "rigctld") && !cfg_bool(&ZL.cfg, "rig.enabled")) {
        cfg_set_bool(&ZL.cfg, "rig.enabled", 1);
        ui_message("Rig control turned on. Set the Hamlib rig model and port.", NULL);
    }
    if (!strcmp(PTT_METHODS[c], "dtr")) ui_message("Note: ardopcf can only key RTS. DTR works with Mercury and Dire Wolf.", NULL);
    changed();
}

static void pick_device(const char *key, const char *title, int hid, const char *auto_desc)
{
    if (hid) {
        strv devs;
        sv_init(&devs);
        hidraw_devices(&devs);
        sv_push(&devs, "Type a device...");
        int c = ui_choose(title, (const char *const *)devs.v, devs.n, 0);
        char *value = NULL;
        if (c >= 0 && c < devs.n - 1) value = xstrdup(devs.v[c]);
        else if (c == devs.n - 1) value = ui_prompt(title, cfg_str(&ZL.cfg, key, ""), 0);
        sv_free(&devs);
        if (value && *value) {
            cfg_set_str(&ZL.cfg, key, str_trim(value));
            changed();
        }
        free(value);
        return;
    }
    /* Serial: by-id names, so the choice survives ttyUSB renumbering. */
    dev_opt_t o[DEV_MAX];
    int n = dev_serial_list(dev_root(), auto_desc, o, DEV_MAX - 1);
    char *labels[DEV_MAX + 1];
    int cur = 0;
    for (int i = 0; i < n; i++) {
        labels[i] = xasprintf("%-13s %s", o[i].label, o[i].desc);
        if (!strcmp(o[i].value, cfg_str(&ZL.cfg, key, ""))) cur = i;
    }
    labels[n] = xstrdup("Type a device...");
    int c = ui_choose(title, (const char *const *)labels, n + 1, cur);
    for (int i = 0; i <= n; i++) free(labels[i]);
    char *value = NULL;
    if (c >= 0 && c < n) value = xstrdup(o[c].value);
    else if (c == n) value = ui_prompt(title, cfg_str(&ZL.cfg, key, ""), 0);
    if (value && *value) {
        cfg_set_str(&ZL.cfg, key, str_trim(value));
        changed();
    }
    free(value);
}

static void e_pttdev(screen_t *s) { (void)s; pick_device("ptt.device", "PTT device", ptt_in("cm108", NULL, NULL), NULL); }
static void e_rigdev(screen_t *s)
{
    (void)s;
    const radio_t *r = cfg_radio(&ZL.cfg);
    char d[96];
    snprintf(d, sizeof d, "%s's port, found when rigctld starts", r ? r->name : "the radio");
    pick_device("rig.device", "Rig CAT port", 0, d);
}
static void e_cm108(screen_t *s) { (void)s; edit_int("ptt.cm108_gpio", "CM108 GPIO pin (1-4)", 1, 4); }
static void e_gpio(screen_t *s) { (void)s; edit_int("ptt.gpio_pin", "BCM GPIO pin", 0, 53); }
static void e_rigmodel(screen_t *s) { (void)s; edit_int("rig.model", "Hamlib model (rigctl -l)", 1, 999999); }
static void e_rigbaud(screen_t *s)
{
    (void)s;
    static const long rates[] = {0, 4800, 9600, 19200, 38400, 57600, 115200};
    const char *labels[8];
    char first[48];
    int d = rig_baud(&ZL.cfg);
    if (cfg_int(&ZL.cfg, "rig.baud", 0) == 0 && d) snprintf(first, sizeof first, "auto (%d, the radio's default)", d);
    else snprintf(first, sizeof first, "auto (the radio's default)");
    labels[0] = first;
    static const char *const names[] = {"4800", "9600", "19200", "38400", "57600", "115200"};
    int cur = 0;
    for (int i = 1; i < 7; i++) {
        labels[i] = names[i - 1];
        if (cfg_int(&ZL.cfg, "rig.baud", 0) == rates[i]) cur = i;
    }
    labels[7] = "Type a rate...";
    int c = ui_choose("CAT baud (as set in the radio)", labels, 8, cur);
    if (c < 0) return;
    if (c == 7) {
        edit_int("rig.baud", "CAT baud (0 = auto)", 0, 1000000);
        return;
    }
    cfg_set_int(&ZL.cfg, "rig.baud", rates[c]);
    changed();
}

/* Pick the radio: a profile sets the Hamlib model, CAT baud, PTT over CAT
 * and automatic CAT port / sound card. */
static void e_rig(screen_t *s)
{
    (void)s;
    int nr;
    const radio_t *rs = radio_list(&nr);
    char *labels[40];
    int cur = 0, n = 0;
    labels[n++] = xstrdup("None: tune the radio by hand");
    for (int i = 0; i < nr; i++) {
        labels[n++] = xasprintf("%-24s %g W", rs[i].name, (double)rs[i].max_watts);
        if (cfg_radio(&ZL.cfg) == &rs[i]) cur = n - 1;
    }
    labels[n++] = xstrdup("Other radio: Hamlib model number");
    if (cfg_bool(&ZL.cfg, "rig.enabled") && !cfg_radio(&ZL.cfg)) cur = n - 1;
    int c = ui_choose("Radio (CAT control)", (const char *const *)labels, n, cur);
    for (int i = 0; i < n; i++) free(labels[i]);
    if (c < 0) return;
    if (c == 0) {
        cfg_set_bool(&ZL.cfg, "rig.enabled", 0);
        cfg_set_str(&ZL.cfg, "rig.radio", "");
        if (ptt_in("rigctld", NULL, NULL)) {
            cfg_set_str(&ZL.cfg, "ptt.method", "vox");
            ui_message("PTT switched to VOX because rig control is off.", NULL);
        }
        changed();
        return;
    }
    char tmp[128];
    for (int i = 0; i < SVC_COUNT; i++)
        if (svc_pid(i)) svc_stop(i, tmp, sizeof tmp); /* they would hold the old settings */
    if (c == n - 1) {
        cfg_set_bool(&ZL.cfg, "rig.enabled", 1);
        cfg_set_str(&ZL.cfg, "rig.radio", "");
        edit_int("rig.model", "Hamlib model (rigctl -l)", 1, 999999);
        changed();
        return;
    }
    const radio_t *r = &rs[c - 1];
    cfg_set_bool(&ZL.cfg, "rig.enabled", 1);
    cfg_set_str(&ZL.cfg, "rig.radio", r->id);
    cfg_set_int(&ZL.cfg, "rig.model", r->model);
    cfg_set_int(&ZL.cfg, "rig.baud", 0);
    cfg_set_str(&ZL.cfg, "rig.device", "auto");
    cfg_set_str(&ZL.cfg, "ptt.method", "rigctld");
    cfg_set_str(&ZL.cfg, "audio.capture", "auto");
    cfg_set_str(&ZL.cfg, "audio.playback", "auto");
    zl_save();
    char hl[200] = "";
    if (hamlib_has_model(r->model) == 0) {
        char *v = tool_version("rigctld");
        if (r->fallback)
            snprintf(hl, sizeof hl, "\n\nYour Hamlib (%s) has no model %d, so ZeroLink uses %d until you install Hamlib "
                     HAMLIB_LATEST ": Setup -> Hamlib " HAMLIB_LATEST " (latest).", v ? v : "?", r->model, r->fallback);
        else
            snprintf(hl, sizeof hl, "\n\nYour Hamlib (%s) has no model %d. Install Hamlib " HAMLIB_LATEST
                     ": Setup -> Hamlib " HAMLIB_LATEST " (latest).", v ? v : "?", r->model);
        free(v);
    }
    char *m = xasprintf("%s\n\nZeroLink set: Hamlib model %d, CAT %d baud, PTT over CAT, CAT port and sound card on "
                        "auto, and %s mode before HF connects.%s\n\nModems -> Rig control -> Test radio checks it.",
                        r->notes, r->model, r->baud, strcmp(r->data_mode, "USB") ? "USB-D (data)" : "USB", hl);
    ui_message(m, r->name);
    free(m);
    changed();
}

static void e_datamode(screen_t *s)
{
    (void)s;
    cfg_set_bool(&ZL.cfg, "rig.data_mode", !cfg_bool(&ZL.cfg, "rig.data_mode"));
    changed();
}

static void e_scan(screen_t *s) { (void)s; ui_push(audiodevs_new()); }

static void e_ardbw(screen_t *s) { (void)s; static const long o[] = {200, 500, 1000, 2000}; pick_int("ardop.bandwidth", "ARDOP bandwidth", o, 4); }
static void e_merbw(screen_t *s) { (void)s; static const long o[] = {500, 2300}; pick_int("mercury.bandwidth", "Mercury bandwidth", o, 2); }
static void e_ax25(screen_t *s) { (void)s; static const long o[] = {300, 1200, 9600}; pick_int("ax25.modem", "AX.25 baud", o, 3); }

static void e_stop(screen_t *s)
{
    (void)s;
    cfg_set_bool(&ZL.cfg, "ui.stop_modems_on_exit", !cfg_bool(&ZL.cfg, "ui.stop_modems_on_exit"));
    changed();
}

static void e_layout(screen_t *s)
{
    (void)s;
    static const char *const o[] = {"auto     large when >= 80x20", "compact  always the LCD layout",
                                    "large    sidebar + split panes"};
    static const char *const v[] = {"auto", "compact", "large"};
    int cur = zl_layout_pref();
    int c = ui_choose("Layout", o, 3, cur);
    if (c >= 0) {
        cfg_set_str(&ZL.cfg, "ui.layout", v[c]);
        changed();
    }
}

static void e_lcdfont(screen_t *s)
{
    (void)s;
    static const char *const opts[] = {"Small 6x12 (53x14)", "Normal 8x16 (40x10)"};
    static const char *const vals[] = {"6x12", "8x16"};
    int cur = !strcmp(cfg_str(&ZL.cfg, "ui.lcd_font", "6x12"), "8x16");
    int c = ui_choose("LCD font", opts, 2, cur);
    if (c < 0) return;
    cfg_set_str(&ZL.cfg, "ui.lcd_font", vals[c]);
    cfg_save(&ZL.cfg);
    fbterm_notify_settings(); /* the framebuffer host re-lays out now */
}

static void e_monfont(screen_t *s)
{
    (void)s;
    static const char *const opts[] = {"Auto (fits the screen)", "6x12", "8x16", "12x24", "16x32"};
    static const char *const vals[] = {"auto", "6x12", "8x16", "12x24", "16x32"};
    const char *now = cfg_str(&ZL.cfg, "ui.monitor_font", "auto");
    int cur = 0;
    for (int i = 0; i < 5; i++)
        if (!strcmp(now, vals[i])) cur = i;
    int c = ui_choose("Monitor font (HDMI)", opts, 5, cur);
    if (c < 0) return;
    cfg_set_str(&ZL.cfg, "ui.monitor_font", vals[c]);
    cfg_save(&ZL.cfg);
    fbterm_notify_settings();
}

static void e_adv(screen_t *s)
{
    (void)s;
    ui_push(advanced_new());
}

static void v_about(screen_t *s, char *b, size_t n) { (void)s; about_short(b, n); }
static void e_about(screen_t *s)
{
    (void)s;
    ui_notify("Checking...");
    ui_redraw();
    ui_push(textview_new("About ZeroLink", about_text()));
    ui_notify("%s", "");
}

static const field_t SETTINGS_FIELDS[] = {
    {"Callsign", v_call, e_call, NULL},
    {"Grid", v_grid, e_grid, NULL},
    {"Password", v_pw, e_pw, NULL},
    {"Profile", v_profile, e_profile, NULL},
    {"Audio in", v_in, e_in, NULL},
    {"Audio out", v_out, e_out, NULL},
    {"In level", v_inlvl, e_inlvl, NULL},
    {"Out level", v_outlvl, e_outlvl, NULL},
    {"Audio scan", v_scan, e_scan, NULL},
    {"PTT", v_ptt, e_ptt, NULL},
    {"PTT dev", v_pttdev, e_pttdev, vis_ptt_dev},
    {"CM108 GPIO", v_cm108, e_cm108, vis_cm108},
    {"GPIO pin", v_gpio, e_gpio, vis_gpio},
    {"Radio", v_rig, e_rig, NULL},
    {"Hamlib model", v_rigmodel, e_rigmodel, vis_custom_rig},
    {"CAT port", v_rigdev, e_rigdev, vis_rig},
    {"CAT baud", v_rigbaud, e_rigbaud, vis_rig},
    {"Data mode", v_datamode, e_datamode, vis_rig},
    {"ARDOP bw", v_ardbw, e_ardbw, NULL},
    {"Mercury bw", v_merbw, e_merbw, NULL},
    {"AX.25 baud", v_ax25, e_ax25, NULL},
    {"Connect tries", v_tries, e_tries, NULL},
    {"Busy check", v_busy, e_busy, NULL},
    {"Layout", v_layout, e_layout, NULL},
    {"LCD font", v_lcdfont, e_lcdfont, on_cardputer},
    {"Monitor font", v_monfont, e_monfont, on_cardputer},
    {"Stop on exit", v_stop, e_stop, NULL},
    {"Menu entry", v_menu, e_menu, vis_menu},
    {"Advanced", v_adv, e_adv, NULL},
    {"About", v_about, e_about, NULL},
};
#define NSETTINGS ((int)(sizeof SETTINGS_FIELDS / sizeof SETTINGS_FIELDS[0]))

static void settings_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    settings_t *x = (settings_t *)s;
    form_draw(s, SETTINGS_FIELDS, NSETTINGS, &x->p, w, 0, 0, h, wd);
}

static int settings_key(screen_t *s, int k)
{
    settings_t *x = (settings_t *)s;
    return form_key(s, SETTINGS_FIELDS, NSETTINGS, &x->p, k);
}

static void plain_free(screen_t *s) { free(s); }

screen_t *settings_new(void)
{
    settings_t *x = xcalloc(1, sizeof *x);
    screen_init(&x->s, "Settings", "Enter:edit esc:back (auto-saves)");
    x->s.draw = settings_draw;
    x->s.key = settings_key;
    x->s.destroy = plain_free;
    return &x->s;
}

/* ---- audio devices: scan with filters ------------------------------ */

typedef struct {
    screen_t s;
    listpos_t p;
    dev_opt_t o[2 * DEV_MAX];
    int capture[2 * DEV_MAX];
    int n;
} audiodevs_t;

static const struct {
    int key;
    unsigned bit;
    const char *name;
} SCAN_KEYS[] = {{'u', SCAN_USB, "USB"}, {'b', SCAN_BUILTIN, "built-in"}, {'h', SCAN_HDMI, "HDMI"}, {'s', SCAN_SOFT, "software"}};

static void audiodevs_scan(audiodevs_t *x)
{
    unsigned scan = dev_scan_parse(cfg_str(&ZL.cfg, "audio.scan", "usb"));
    int ni = dev_audio_list(dev_root(), 1, scan, NULL, x->o, DEV_MAX);
    int no = dev_audio_list(dev_root(), 0, scan, NULL, x->o + ni, DEV_MAX);
    for (int i = 0; i < ni + no; i++) x->capture[i] = i < ni;
    x->n = ni + no;
}

static void audiodevs_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    audiodevs_t *x = (audiodevs_t *)s;
    unsigned scan = dev_scan_parse(cfg_str(&ZL.cfg, "audio.scan", "usb"));
    char line[160] = "";
    for (size_t i = 0; i < sizeof SCAN_KEYS / sizeof *SCAN_KEYS; i++) {
        size_t L = strlen(line);
        snprintf(line + L, sizeof line - L, "%s%c[%c]%s", i ? " " : "", SCAN_KEYS[i].key,
                 scan & SCAN_KEYS[i].bit ? 'x' : ' ', SCAN_KEYS[i].name);
    }
    put(w, 0, 0, line, A(C_ACCENT, 0), wd);
    if (!x->n) {
        put(w, 2, 0, "No sound devices of these kinds.", A_NORMAL, wd);
        put(w, 3, 0, "Plug in the radio, or turn on more kinds (u/b/h/s).", A(C_DIM, 0), wd);
        return;
    }
    int rows = h - 1;
    list_fix(&x->p, x->n, rows);
    const char *in = cfg_str(&ZL.cfg, "audio.capture", ""), *out = cfg_str(&ZL.cfg, "audio.playback", "");
    char inr[128] = "", outr[128] = "";
    if (audio_device(&ZL.cfg, 1, inr, sizeof inr) < 0) inr[0] = 0;
    if (audio_device(&ZL.cfg, 0, outr, sizeof outr) < 0) outr[0] = 0;
    for (int r = 0; r < rows && x->p.top + r < x->n; r++) {
        int i = x->p.top + r;
        const dev_opt_t *d = &x->o[i];
        int cap = x->capture[i];
        const char *cfgv = cap ? in : out, *res = cap ? inr : outr;
        const char *right = "";
        if (!strcmp(cfgv, d->value)) right = cap ? "Audio in" : "Audio out";
        else if (!strcmp(res, d->value)) right = cap ? "in (auto)" : "out (auto)";
        char label[200];
        if (ui_large()) snprintf(label, sizeof label, "%-22s %s", d->label, d->desc);
        else snprintf(label, sizeof label, "%s", d->label);
        draw_row(w, 1 + r, 0, wd, label, right, A(C_OK, A_BOLD), i == x->p.sel);
    }
}

static int audiodevs_key(screen_t *s, int k)
{
    audiodevs_t *x = (audiodevs_t *)s;
    for (size_t i = 0; i < sizeof SCAN_KEYS / sizeof *SCAN_KEYS; i++)
        if (k == SCAN_KEYS[i].key) {
            unsigned scan = dev_scan_parse(cfg_str(&ZL.cfg, "audio.scan", "usb")) ^ SCAN_KEYS[i].bit;
            char f[64] = "";
            dev_scan_format(scan, f, sizeof f);
            cfg_set_str(&ZL.cfg, "audio.scan", scan ? f : "usb");
            zl_save();
            audiodevs_scan(x);
            if (!scan) ui_notify("At least one kind: back to USB");
            return 1;
        }
    if (k == 'r') {
        audiodevs_scan(x);
        ui_notify("Found %d sound device%s", x->n, x->n == 1 ? "" : "s");
        return 1;
    }
    if (k == 'a') {
        cfg_set_str(&ZL.cfg, "audio.capture", "auto");
        cfg_set_str(&ZL.cfg, "audio.playback", "auto");
        changed();
        return 1;
    }
    if (list_nav(&x->p, x->n, k, 5)) return 1;
    if (key_enter(k) && x->n) {
        const dev_opt_t *d = &x->o[x->p.sel];
        int cap = x->capture[x->p.sel];
        char card[48], other[128] = "";
        dev_audio_card(d->value, card, sizeof card);
        if (card[0]) {
            snprintf(other, sizeof other, "plughw:CARD=%s,DEV=0", card);
            if (!dev_audio_present(dev_root(), other, !cap)) other[0] = 0;
        }
        const char *opts[3];
        int n = 0;
        opts[n++] = cap ? "Use for Audio in" : "Use for Audio out";
        if (other[0]) opts[n++] = "Use for Audio in and out";
        opts[n++] = "Cancel";
        int c = ui_choose(d->label, opts, n, 0);
        if (c < 0 || !strcmp(opts[c], "Cancel")) return 1;
        cfg_set_str(&ZL.cfg, cap ? "audio.capture" : "audio.playback", d->value);
        if (!strcmp(opts[c], "Use for Audio in and out")) cfg_set_str(&ZL.cfg, cap ? "audio.playback" : "audio.capture", other);
        changed();
        return 1;
    }
    return 0;
}

static void audiodevs_show(screen_t *s) { audiodevs_scan((audiodevs_t *)s); }

screen_t *audiodevs_new(void)
{
    audiodevs_t *x = xcalloc(1, sizeof *x);
    screen_init(&x->s, "Audio devices", "Enter:use u/b/h/s:scan r:rescan a:auto");
    x->s.draw = audiodevs_draw;
    x->s.key = audiodevs_key;
    x->s.show = audiodevs_show;
    x->s.destroy = plain_free;
    audiodevs_scan(x);
    return &x->s;
}

/* ---- advanced ------------------------------------------------------ */

#define PORT_FIELD(fn, key, label)                                                                                  \
    static void v_##fn(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, key, 0)); } \
    static void e_##fn(screen_t *s) { (void)s; edit_int(key, label, 1, 65535); }
#define STR_FIELD(fn, key, label)                                                                \
    static void v_##fn(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, key, "-"); }    \
    static void e_##fn(screen_t *s)                                                              \
    {                                                                                            \
        (void)s;                                                                                 \
        char *v = ui_prompt(label, cfg_str(&ZL.cfg, key, ""), 0);                                \
        if (v) {                                                                                 \
            cfg_set_str(&ZL.cfg, key, str_trim(v));                                              \
            free(v);                                                                             \
            changed();                                                                           \
        }                                                                                        \
    }

PORT_FIELD(ardport, "ardop.port", "ARDOP port")
PORT_FIELD(merport, "mercury.port", "Mercury port")
PORT_FIELD(merbc, "mercury.broadcast_port", "Mercury broadcast port")
PORT_FIELD(agw, "ax25.agw_port", "AGW port")
PORT_FIELD(kiss, "ax25.kiss_port", "KISS port")
PORT_FIELD(rigport, "rig.port", "rigctld port")
STR_FIELD(ardargs, "ardop.extra_args", "Extra ardopcf args")
STR_FIELD(merargs, "mercury.extra_args", "Extra mercury args")
STR_FIELD(dwargs, "ax25.extra_args", "Extra direwolf args")

static const field_t ADV_FIELDS[] = {
    {"ARDOP port", v_ardport, e_ardport, NULL},
    {"Mercury port", v_merport, e_merport, NULL},
    {"Mercury bcast", v_merbc, e_merbc, NULL},
    {"AGW port", v_agw, e_agw, NULL},
    {"KISS port", v_kiss, e_kiss, NULL},
    {"rigctld port", v_rigport, e_rigport, NULL},
    {"ardopcf args", v_ardargs, e_ardargs, NULL},
    {"mercury args", v_merargs, e_merargs, NULL},
    {"direwolf args", v_dwargs, e_dwargs, NULL},
};
#define NADV ((int)(sizeof ADV_FIELDS / sizeof ADV_FIELDS[0]))

static void adv_draw(screen_t *s, WINDOW *w, int h, int wd)
{
    settings_t *x = (settings_t *)s;
    form_draw(s, ADV_FIELDS, NADV, &x->p, w, 0, 0, h, wd);
}

static int adv_key(screen_t *s, int k)
{
    settings_t *x = (settings_t *)s;
    return form_key(s, ADV_FIELDS, NADV, &x->p, k);
}

screen_t *advanced_new(void)
{
    settings_t *x = xcalloc(1, sizeof *x);
    screen_init(&x->s, "Advanced", "Enter:edit esc:back");
    x->s.draw = adv_draw;
    x->s.key = adv_key;
    x->s.destroy = plain_free;
    return &x->s;
}
