#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "installer.h"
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
        char *v = tool_version(COMPONENTS[i].binary);
        sb_printf(&b, "  %-9s %s\n", COMPONENTS[i].binary, v ? v : "MISSING");
        free(v);
    }
    audiodev_t *devs;
    int n = capture_devices(&devs);
    sb_puts(&b, "\nCapture devices:\n");
    char alsa[32];
    for (int i = 0; i < n; i++) {
        audiodev_alsa(&devs[i], alsa, sizeof alsa);
        sb_printf(&b, "  %s  %s\n", alsa, devs[i].name);
    }
    if (!n) sb_puts(&b, "  none found (arecord -l)\n");
    free(devs);
    strv ports;
    sv_init(&ports);
    sb_puts(&b, "Serial ports:\n");
    serial_ports(&ports);
    for (int i = 0; i < ports.n; i++) sb_printf(&b, "  %s\n", ports.v[i]);
    if (!ports.n) sb_puts(&b, "  none\n");
    sv_clear(&ports);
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
} setup_t;

#define SETUP_ROWS (COMPONENT_COUNT + 2) /* all + components + check */

static void setup_show(screen_t *s)
{
    setup_t *x = (setup_t *)s;
    for (int i = 0; i < COMPONENT_COUNT; i++) {
        free(x->versions[i]);
        x->versions[i] = COMPONENTS[i].binary ? tool_version(COMPONENTS[i].binary) : NULL;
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
                ra = x->versions[c] ? A(C_OK, 0) : A(C_BAD, 0);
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
        put(w, rows + 1, 0, note, A(C_DIM, 0), wd);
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
static void v_in(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "audio.capture", "-"); }
static void v_out(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "audio.playback", "-"); }
static void v_ptt(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "ptt.method", "vox"); }
static void v_pttdev(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "ptt.device", "-"); }
static void v_cm108(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, "ptt.cm108_gpio", 3)); }
static void v_gpio(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, "ptt.gpio_pin", 17)); }
static void v_rig(screen_t *s, char *b, size_t n) { (void)s; scopy(b, n, cfg_bool(&ZL.cfg, "rig.enabled") ? "on" : "off"); }
static void v_rigmodel(screen_t *s, char *b, size_t n) { (void)s; snprintf(b, n, "%ld", cfg_int(&ZL.cfg, "rig.model", 1)); }
static void v_rigdev(screen_t *s, char *b, size_t n) { (void)s; show_str(b, n, "rig.device", "-"); }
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
    if (v) snprintf(b, n, "%ld", v);
    else scopy(b, n, "default");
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
    audiodev_t *devs;
    int n = capture ? capture_devices(&devs) : playback_devices(&devs);
    char **labels = xcalloc((size_t)n + 2, sizeof(char *));
    char alsa[32];
    for (int i = 0; i < n; i++) {
        audiodev_alsa(&devs[i], alsa, sizeof alsa);
        labels[i] = xasprintf("%s  %s", alsa, devs[i].name);
    }
    labels[n] = xstrdup("default");
    labels[n + 1] = xstrdup("Type a device name...");
    int c = ui_choose(capture ? "Audio input" : "Audio output", (const char *const *)labels, n + 2, 0);
    char *value = NULL;
    if (c >= 0 && c < n) {
        audiodev_alsa(&devs[c], alsa, sizeof alsa);
        value = xstrdup(alsa);
    } else if (c == n) {
        value = xstrdup("default");
    } else if (c == n + 1) {
        value = ui_prompt("ALSA device", cfg_str(&ZL.cfg, which_key, ""), 0);
    }
    for (int i = 0; i < n + 2; i++) free(labels[i]);
    free(labels);
    free(devs);
    if (!value || !*value) {
        free(value);
        return;
    }
    cfg_set_str(&ZL.cfg, which_key, str_trim(value));
    const char *other = capture ? "audio.playback" : "audio.capture";
    if (c < n && ui_confirm(capture ? "Use the same device for output?" : "Use the same device for input?", NULL))
        cfg_set_str(&ZL.cfg, other, str_trim(value));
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

static void pick_device(const char *key, const char *title, int hid)
{
    strv devs;
    sv_init(&devs);
    if (hid) hidraw_devices(&devs);
    else serial_ports(&devs);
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
}

static void e_pttdev(screen_t *s) { (void)s; pick_device("ptt.device", "PTT device", ptt_in("cm108", NULL, NULL)); }
static void e_rigdev(screen_t *s) { (void)s; pick_device("rig.device", "Rig CAT port", 0); }
static void e_cm108(screen_t *s) { (void)s; edit_int("ptt.cm108_gpio", "CM108 GPIO pin (1-4)", 1, 4); }
static void e_gpio(screen_t *s) { (void)s; edit_int("ptt.gpio_pin", "BCM GPIO pin", 0, 53); }
static void e_rigmodel(screen_t *s) { (void)s; edit_int("rig.model", "Hamlib model (rigctl -l)", 1, 999999); }
static void e_rigbaud(screen_t *s) { (void)s; edit_int("rig.baud", "Baud (0 = default)", 0, 1000000); }

static void e_rig(screen_t *s)
{
    (void)s;
    int on = !cfg_bool(&ZL.cfg, "rig.enabled");
    cfg_set_bool(&ZL.cfg, "rig.enabled", on);
    if (!on && ptt_in("rigctld", NULL, NULL)) {
        cfg_set_str(&ZL.cfg, "ptt.method", "vox");
        ui_message("PTT switched to VOX because rig control is off.", NULL);
    }
    changed();
}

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
    static const char *const o[] = {"auto     large when >= 80x24", "compact  always the LCD layout",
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

static const field_t SETTINGS_FIELDS[] = {
    {"Callsign", v_call, e_call, NULL},
    {"Grid", v_grid, e_grid, NULL},
    {"Password", v_pw, e_pw, NULL},
    {"Audio in", v_in, e_in, NULL},
    {"Audio out", v_out, e_out, NULL},
    {"PTT", v_ptt, e_ptt, NULL},
    {"PTT dev", v_pttdev, e_pttdev, vis_ptt_dev},
    {"CM108 GPIO", v_cm108, e_cm108, vis_cm108},
    {"GPIO pin", v_gpio, e_gpio, vis_gpio},
    {"Rig ctl", v_rig, e_rig, NULL},
    {"Rig model", v_rigmodel, e_rigmodel, vis_rig},
    {"Rig port", v_rigdev, e_rigdev, vis_rig},
    {"Rig baud", v_rigbaud, e_rigbaud, vis_rig},
    {"ARDOP bw", v_ardbw, e_ardbw, NULL},
    {"Mercury bw", v_merbw, e_merbw, NULL},
    {"AX.25 baud", v_ax25, e_ax25, NULL},
    {"Layout", v_layout, e_layout, NULL},
    {"LCD font", v_lcdfont, e_lcdfont, on_cardputer},
    {"Monitor font", v_monfont, e_monfont, on_cardputer},
    {"Stop on exit", v_stop, e_stop, NULL},
    {"Advanced", v_adv, e_adv, NULL},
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
