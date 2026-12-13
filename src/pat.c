#define _GNU_SOURCE
#include "pat.h"

#include <ctype.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "modems.h"
#include "paths.h"

const transport_t TRANSPORTS[TR_COUNT] = {
    {"ardop", "ARDOP (HF)", "ardop", "ardop", SVC_ARDOP},
    {"mercury", "Mercury (HF)", "varahf", "mercury", SVC_MERCURY},
    {"ax25", "AX.25 packet (VHF/UHF)", "ax25+agwpe", "packet", SVC_AX25},
    {"telnet", "Telnet (internet)", "telnet", NULL, -1},
};

int transport_by_name(const char *name)
{
    for (int i = 0; i < TR_COUNT; i++)
        if (!strcmp(name, TRANSPORTS[i].name)) return i;
    return -1;
}

static char *pat_path;
static int pat_looked;

const char *pat_binary(void)
{
    if (!pat_looked) {
        pat_path = which("pat");
        pat_looked = 1;
    }
    return pat_path;
}

void pat_binary_reset(void)
{
    free(pat_path);
    pat_path = NULL;
    pat_looked = 0;
}

/* ---- config.json --------------------------------------------------- */

cJSON *pat_config_load(void)
{
    char *data = read_file(path_pat_config(), NULL);
    cJSON *j = data ? cJSON_Parse(data) : NULL;
    free(data);
    if (!cJSON_IsObject(j)) {
        cJSON_Delete(j);
        j = cJSON_CreateObject();
    }
    return j;
}

int pat_config_save(const cJSON *pat)
{
    char *text = cJSON_Print(pat);
    if (!text) return -1;
    char *nl = xasprintf("%s\n", text);
    cJSON_free(text);
    int rc = write_file_atomic(path_pat_config(), nl, strlen(nl), 0600);
    free(nl);
    return rc;
}

cJSON *pat_config_ensure(void)
{
    if (!is_file(path_pat_config()) && pat_binary()) {
        /* Any Pat command writes a default config on first run. */
        char *argv[] = {(char *)pat_binary(), "--config", (char *)path_pat_config(), "version", NULL};
        run_capture(argv, NULL, NULL, 10000);
    }
    return pat_config_load();
}

static cJSON *obj(cJSON *parent, const char *key)
{
    cJSON *o = cJSON_GetObjectItemCaseSensitive(parent, key);
    if (!cJSON_IsObject(o)) {
        if (o) cJSON_DeleteItemFromObjectCaseSensitive(parent, key);
        o = cJSON_AddObjectToObject(parent, key);
    }
    return o;
}

static void set(cJSON *parent, const char *key, cJSON *v)
{
    if (cJSON_GetObjectItemCaseSensitive(parent, key)) cJSON_ReplaceItemInObjectCaseSensitive(parent, key, v);
    else cJSON_AddItemToObject(parent, key, v);
}

static void set_str(cJSON *p, const char *k, const char *v) { set(p, k, cJSON_CreateString(v)); }
static void set_num(cJSON *p, const char *k, long v) { set(p, k, cJSON_CreateNumber((double)v)); }
static void set_bool(cJSON *p, const char *k, int v) { set(p, k, cJSON_CreateBool(v)); }

int connect_tries(const config_t *c)
{
    long t = cfg_int(c, "connect.tries", 10);
    return t < 1 ? 1 : t > CONNECT_TRIES_MAX ? CONNECT_TRIES_MAX : (int)t;
}

int connect_time_limit(const config_t *c, int transport)
{
    return transport == TR_MERCURY ? connect_tries(c) * MERCURY_TRY_SECONDS : 0;
}

int pat_line_connected(const char *line)
{
    const char *p = strcasestr(line, "connected to ");
    return p && (p == line || (p[-1] != 's' && p[-1] != 'S')); /* not "disconnected" */
}

void pat_apply_settings(cJSON *pat, const config_t *c)
{
    char buf[64], loc[16];
    set_str(pat, "mycall", cfg_callsign(c));
    scopy(loc, sizeof loc, cfg_str(c, "station.locator", ""));
    str_upper(loc);
    set_str(pat, "locator", loc);

    int rig_on = cfg_bool(c, "rig.enabled");
    cJSON *rigs = obj(pat, "hamlib_rigs");
    cJSON_DeleteItemFromObjectCaseSensitive(rigs, PAT_RIG_NAME);
    if (rig_on) {
        cJSON *r = cJSON_AddObjectToObject(rigs, PAT_RIG_NAME);
        snprintf(buf, sizeof buf, "localhost:%ld", cfg_int(c, "rig.port", 4532));
        cJSON_AddStringToObject(r, "address", buf);
        cJSON_AddStringToObject(r, "network", "tcp");
    }
    const char *rig = rig_on ? PAT_RIG_NAME : "";
    int pat_keys_ptt = rig_on && !strcmp(cfg_str(c, "ptt.method", ""), "rigctld");

    cJSON *ardop = obj(pat, "ardop");
    snprintf(buf, sizeof buf, "localhost:%ld", cfg_int(c, "ardop.port", 8515));
    set_str(ardop, "addr", buf);
    cJSON *bw = cJSON_GetObjectItemCaseSensitive(ardop, "arq_bandwidth");
    if (!cJSON_IsObject(bw)) {
        bw = obj(ardop, "arq_bandwidth");
        set_bool(bw, "Forced", 0);
    }
    set_num(bw, "Max", cfg_int(c, "ardop.bandwidth", 500));
    set_num(ardop, "connect_requests", connect_tries(c));
    set_str(ardop, "rig", rig);
    set_bool(ardop, "ptt_ctrl", pat_keys_ptt); /* ardopcf has no CAT PTT here */

    cJSON *vara = obj(pat, "varahf"); /* Mercury */
    snprintf(buf, sizeof buf, "localhost:%ld", cfg_int(c, "mercury.port", 8300));
    set_str(vara, "addr", buf);
    set_num(vara, "bandwidth", cfg_int(c, "mercury.bandwidth", 2300));
    set_str(vara, "rig", rig);
    set_bool(vara, "ptt_ctrl", 0); /* Mercury keys PTT itself (mercury.ini) */

    cJSON *ax25 = obj(pat, "ax25");
    set_str(ax25, "engine", "agwpe");
    set_str(ax25, "rig", rig);
    cJSON *agw = obj(pat, "agwpe");
    snprintf(buf, sizeof buf, "localhost:%ld", cfg_int(c, "ax25.agw_port", 8000));
    set_str(agw, "addr", buf);
    if (!cJSON_GetObjectItemCaseSensitive(agw, "radio_port")) set_num(agw, "radio_port", 0);
}

int pat_sync(const config_t *c)
{
    cJSON *pat = pat_config_ensure();
    pat_apply_settings(pat, c);
    int rc = pat_config_save(pat);
    cJSON_Delete(pat);
    return rc;
}

char *pat_get_password(void)
{
    cJSON *pat = pat_config_load();
    cJSON *pw = cJSON_GetObjectItemCaseSensitive(pat, "secure_login_password");
    char *out = xstrdup(cJSON_IsString(pw) ? pw->valuestring : "");
    cJSON_Delete(pat);
    return out;
}

int pat_set_password(const char *pw)
{
    cJSON *pat = pat_config_ensure();
    set_str(pat, "secure_login_password", pw);
    int rc = pat_config_save(pat);
    cJSON_Delete(pat);
    return rc;
}

/* ---- connect ------------------------------------------------------- */

void pat_connect_url(int t, const char *target, const config_t *c, const char *freq, char *out, size_t n)
{
    if (t == TR_TELNET) { /* Pat's built-in alias for the CMS over the internet */
        scopy(out, n, "telnet");
        return;
    }
    char call[32];
    scopy(call, sizeof call, target);
    char *tc = str_trim(call);
    str_upper(tc);
    sbuf b;
    sb_init(&b);
    sb_printf(&b, "%s:///%s", TRANSPORTS[t].scheme, tc);
    char sep = '?';
    if (t == TR_ARDOP) {
        sb_printf(&b, "?bw=%ldMAX", cfg_int(c, "ardop.bandwidth", 500));
        sep = '&';
    } else if (t == TR_MERCURY) {
        sb_printf(&b, "?bw=%ld", cfg_int(c, "mercury.bandwidth", 2300));
        sep = '&';
    }
    /* Without rig control Pat cannot QSY, so the operator tunes by hand. */
    if (freq && *freq && cfg_bool(c, "rig.enabled")) sb_printf(&b, "%cfreq=%s", sep, freq);
    scopy(out, n, b.s);
    sb_free(&b);
}

int url_freq(const char *url, char *out, size_t n)
{
    const char *q = strchr(url, '?');
    out[0] = 0;
    while (q) {
        q++;
        if (starts_with(q, "freq=")) {
            q += 5;
            size_t l = strcspn(q, "&");
            if (l >= n) l = n - 1;
            memcpy(out, q, l);
            out[l] = 0;
            return 1;
        }
        q = strchr(q, '&');
    }
    return 0;
}

void pat_connect_argv(const char *url, int send_only, int ignore_busy, strv *out)
{
    sv_push(out, pat_binary() ? pat_binary() : "pat");
    if (send_only) sv_push(out, "--send-only");
    if (ignore_busy) sv_push(out, "--ignore-busy");
    sv_push(out, "connect");
    sv_push(out, url);
}

int pat_account_prompt(const char *partial)
{
    const char *a = strstr(partial, "Answer [");
    if (!a) return 0;
    const char *end = strrchr(a, ':');
    if (!end || !strchr(a, ']')) return 0;
    for (end++; *end; end++)
        if (!isspace((unsigned char)*end)) return 0;
    return 1;
}

/* ---- rmslist ------------------------------------------------------- */

/* Pat prints 7.050.30 MHz meaning 7050.30 kHz. */
static void mhz_to_khz(const char *dotted, char *out, size_t n)
{
    int a, b;
    char frac[8];
    if (sscanf(dotted, "%d.%d.%7[0-9]", &a, &b, frac) == 3) {
        size_t l = strlen(frac);
        while (l > 1 && frac[l - 1] == '0') frac[--l] = 0;
        snprintf(out, n, "%d.%s", a * 1000 + b, frac);
    } else {
        scopy(out, n, dotted);
    }
}

int parse_rmslist(const char *text, gateway_t **out)
{
    regex_t re;
    const char *pat =
        "^([^ ]+) +\\[([^]]*)\\] +([0-9]+) +([0-9]+) +(.+[^ ]) +([0-9.]+) +MHz +([0-9.]+) +MHz +"
        "([^ ]+) +([a-z0-9+]+://[^ ]*) *$";
    if (regcomp(&re, pat, REG_EXTENDED) != 0) return 0;
    int n = 0, cap = 0;
    *out = NULL;
    char *copy = xstrdup(text);
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *l = str_trim(line);
        regmatch_t m[10];
        gateway_t g;
        memset(&g, 0, sizeof g);
#define GRAB(i, f) snprintf(f, sizeof f, "%.*s", (int)(m[i].rm_eo - m[i].rm_so), l + m[i].rm_so)
        if (regexec(&re, l, 10, m, 0) == 0) {
            char dial[32];
            GRAB(1, g.call);
            GRAB(2, g.grid);
            GRAB(3, g.dist);
            GRAB(5, g.mode);
            GRAB(6, dial);
            GRAB(9, g.url);
            mhz_to_khz(dial, g.dial, sizeof g.dial);
        } else {
            /* Fallback: first token is the call, last is a URL. */
            char *last = strrchr(l, ' ');
            if (!last || !strstr(last, "://") || starts_with(l, "callsign")) continue;
            snprintf(g.call, sizeof g.call, "%.*s", (int)strcspn(l, " "), l);
            scopy(g.url, sizeof g.url, last + 1);
            url_freq(g.url, g.dial, sizeof g.dial);
        }
#undef GRAB
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            *out = xrealloc(*out, (size_t)cap * sizeof(gateway_t));
        }
        (*out)[n++] = g;
    }
    free(copy);
    regfree(&re);
    return n;
}

void gateway_label(const gateway_t *g, char *out, size_t n)
{
    snprintf(out, n, "%-10s%9s %5s %s", g->call, g->dial, g->dist, g->mode);
}

int pat_rmslist(int t, const config_t *c, const char *band, gateway_t **out, char **raw)
{
    *out = NULL;
    *raw = NULL;
    if (!pat_binary()) {
        *raw = xstrdup("pat is not installed");
        return 0;
    }
    if (!TRANSPORTS[t].mode) {
        *raw = xstrdup("no gateway list for this mode");
        return 0;
    }
    strv a;
    sv_init(&a);
    sv_push(&a, pat_binary());
    sv_push(&a, "rmslist");
    sv_push(&a, "-m");
    sv_push(&a, TRANSPORTS[t].mode);
    if (band && *band) {
        sv_push(&a, "-b");
        sv_push(&a, band);
    }
    if (*cfg_str(c, "station.locator", "")) sv_push(&a, "-s");
    run_capture(a.v, NULL, raw, 60000);
    sv_free(&a);
    return parse_rmslist(*raw, out);
}

/* ---- compose ------------------------------------------------------- */

int pat_compose(const strv *to, const char *subject, const char *body, const strv *cc, int p2p,
                char *msg, size_t n)
{
    if (!pat_binary()) {
        scopy(msg, n, "pat is not installed");
        return -1;
    }
    if (!to->n) {
        scopy(msg, n, "No recipient");
        return -1;
    }
    strv a;
    sv_init(&a);
    sv_push(&a, pat_binary());
    sv_push(&a, "compose");
    sv_push(&a, "--subject");
    sv_push(&a, subject && *subject ? subject : "(no subject)");
    for (int i = 0; cc && i < cc->n; i++) {
        sv_push(&a, "--cc");
        sv_push(&a, cc->v[i]);
    }
    if (p2p) sv_push(&a, "--p2p-only");
    for (int i = 0; i < to->n; i++) sv_push(&a, to->v[i]);
    /* With options given, Pat reads the body from stdin like mail(1). */
    char *input = (*body && body[strlen(body) - 1] == '\n') ? xstrdup(body) : xasprintf("%s\n", body);
    char *out = NULL;
    int rc = run_capture(a.v, input, &out, 30000);
    sv_free(&a);
    free(input);
    char *last = out ? str_trim(out) : NULL;
    if (last) {
        char *nl = strrchr(last, '\n');
        if (nl) last = nl + 1;
    }
    if (last && *last) scopy(msg, n, last);
    else snprintf(msg, n, rc == 0 ? "Message posted" : "pat exited %d", rc);
    free(out);
    return rc == 0 ? 0 : -1;
}
