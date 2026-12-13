/* `zerolink report`: one text file with what's needed to find a problem
 * (versions, the device, doctor, settings, the install and modem logs), to
 * send to whoever helps. Passwords are left out. */
#define _GNU_SOURCE
#include "report.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "modems.h"
#include "pat.h"
#include "paths.h"
#include "util.h"

#ifndef ZL_VERSION
#define ZL_VERSION "?"
#endif

/* The last `lines` lines of text (all of it if shorter). */
const char *report_tail(const char *text, int lines)
{
    size_t n = strlen(text);
    if (n && text[n - 1] == '\n') n--;
    int seen = 0;
    for (size_t i = n; i > 0; i--)
        if (text[i - 1] == '\n' && ++seen == lines) return text + i;
    return text;
}

/* Blank every string value whose key mentions a password. */
void report_redact(cJSON *j)
{
    cJSON *it;
    cJSON_ArrayForEach(it, j)
    {
        if (cJSON_IsString(it) && it->string && strcasestr(it->string, "password")) {
            if (*it->valuestring) cJSON_SetValuestring(it, "(hidden)");
        } else if (cJSON_IsObject(it) || cJSON_IsArray(it)) {
            report_redact(it);
        }
    }
}

/* Add n bytes without any NULs. The report is handled as a C string, so one
 * NUL would cut off everything after it, and a Raspberry Pi's
 * /proc/device-tree/model ends with one. */
void report_putn(sbuf *b, const char *s, size_t n)
{
    while (n) {
        const char *z = memchr(s, '\0', n);
        size_t len = z ? (size_t)(z - s) : n;
        if (len) sb_putn(b, s, len);
        if (z) len++;
        s += len;
        n -= len;
    }
}

static void section(sbuf *b, const char *title) { sb_printf(b, "\n===== %s =====\n", title); }

static void run(sbuf *b, const char *cmd)
{
    sb_printf(b, "$ %s\n", cmd);
    char *full = xasprintf("{ %s; } 2>&1", cmd);
    FILE *p = popen(full, "r");
    free(full);
    if (!p) {
        sb_puts(b, "(could not run)\n");
        return;
    }
    char buf[1024];
    size_t r, total = 0;
    while ((r = fread(buf, 1, sizeof buf, p)) > 0 && total < 64 * 1024) {
        report_putn(b, buf, r);
        total += r;
    }
    pclose(p);
}

static void file(sbuf *b, const char *path, int lines)
{
    size_t len = 0;
    char *raw = read_file(path, &len), *t = NULL;
    if (raw) {
        sbuf clean;
        sb_init(&clean);
        report_putn(&clean, raw, len);
        t = sb_steal(&clean);
        free(raw);
    }
    sb_printf(b, "\n----- %s%s -----\n", path, t ? "" : " (missing)");
    if (!t) return;
    const char *from = report_tail(t, lines);
    if (from != t) sb_printf(b, "(last %d lines)\n", lines);
    sb_puts(b, from);
    if (*from && from[strlen(from) - 1] != '\n') sb_puts(b, "\n");
    free(t);
}

static int cmp_str(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }

char *report_build(const config_t *c, const char *doctor)
{
    sbuf b;
    sb_init(&b);
    char when[40];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S %Z", localtime(&now));
    sb_printf(&b, "ZeroLink %s problem report, %s\n", ZL_VERSION, when);
    sb_puts(&b, "Passwords are left out. Settings and logs show your callsign.\n");

    section(&b, "device");
    run(&b, "cat /proc/device-tree/model; echo");
    run(&b, "uname -a");
    run(&b, "grep -E '^(PRETTY_NAME|VERSION_CODENAME)=' /etc/os-release");
    run(&b, "dpkg --print-architecture");
    run(&b, "free -m");
    run(&b, "df -h / /var/cache /tmp");
    run(&b, "dpkg-query -W -f='${Package} ${Version}\\n' zerolink pat libhamlib-utils direwolf 2>/dev/null");
    /* A build killed for lack of memory leaves a trace here (may need root). */
    run(&b, "dmesg 2>&1 | grep -iE 'out of memory|oom|killed process|Operation not permitted' | tail -n 20");

    section(&b, "zerolink doctor");
    sb_puts(&b, doctor ? doctor : "(not available)\n");

    section(&b, "settings");
    file(&b, path_config_file(), 400);
    char p[ZL_PATH];
    mercury_ini_path(p, sizeof p);
    file(&b, p, 100);
    direwolf_conf_path(p, sizeof p);
    file(&b, p, 100);
    cJSON *pat = pat_config_load();
    sb_printf(&b, "\n----- %s (passwords hidden) -----\n", path_pat_config());
    if (cJSON_GetArraySize(pat) > 0) {
        report_redact(pat);
        char *js = cJSON_Print(pat);
        sb_printf(&b, "%s\n", js ? js : "");
        free(js);
    } else {
        sb_puts(&b, "(missing or empty)\n");
    }
    cJSON_Delete(pat);

    section(&b, "logs");
    sb_printf(&b, "(from %s)\n", path_log_dir());
    DIR *dir = opendir(path_log_dir());
    strv names;
    sv_init(&names);
    if (dir) {
        struct dirent *e;
        while ((e = readdir(dir)))
            if (e->d_name[0] != '.') sv_push(&names, e->d_name);
        closedir(dir);
    }
    if (names.n) qsort(names.v, (size_t)names.n, sizeof *names.v, cmp_str);
    for (int i = 0; i < names.n; i++) {
        snprintf(p, sizeof p, "%s/%s", path_log_dir(), names.v[i]);
        if (is_file(p)) file(&b, p, starts_with(names.v[i], "install-") ? 800 : 300);
    }
    if (!names.n) sb_puts(&b, "(no logs yet)\n");
    sv_free(&names);
    return sb_steal(&b);
}

int report_save(const config_t *c, const char *doctor, char *out, size_t n)
{
    char when[32];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%Y%m%d-%H%M%S", localtime(&now));
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/zerolink-report-%s.txt", home && *home ? home : ".", when);
    char *r = report_build(c, doctor);
    int rc = write_file(out, r, strlen(r), 0644);
    free(r);
    return rc;
}
