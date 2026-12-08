#define _GNU_SOURCE
#include "sysinfo.h"

#include "kbd.h"

#include <dirent.h>
#include <glob.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int parse_aplay_list(const char *text, audiodev_t **out)
{
    int n = 0, cap = 0;
    *out = NULL;
    char *copy = xstrdup(text);
    char *save = NULL;
    for (char *l = strtok_r(copy, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        audiodev_t d;
        char cardname[64] = "", devname[64] = "";
        /* card 1: Device [USB Audio Device], device 0: USB Audio [USB Audio] */
        if (sscanf(l, "card %d: %*[^[][%63[^]]], device %d: %*[^[][%63[^]]]", &d.card, cardname, &d.dev,
                   devname) != 4)
            continue;
        snprintf(d.name, sizeof d.name, "%s / %s", cardname, devname);
        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            *out = xrealloc(*out, (size_t)cap * sizeof(audiodev_t));
        }
        (*out)[n++] = d;
    }
    free(copy);
    return n;
}

static int list_devices(const char *tool, audiodev_t **out)
{
    char *argv[] = {(char *)tool, "-l", NULL};
    char *text = NULL;
    *out = NULL;
    int rc = run_capture(argv, NULL, &text, 5000);
    int n = rc == 0 ? parse_aplay_list(text, out) : 0;
    free(text);
    return n;
}

int capture_devices(audiodev_t **out) { return list_devices("arecord", out); }
int playback_devices(audiodev_t **out) { return list_devices("aplay", out); }

void audiodev_alsa(const audiodev_t *d, char *out, size_t n) { snprintf(out, n, "plughw:%d,%d", d->card, d->dev); }

static int add_glob(const char *pattern, strv *out)
{
    glob_t g;
    int n = 0;
    if (glob(pattern, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++, n++) sv_push(out, g.gl_pathv[i]);
        globfree(&g);
    }
    return n;
}

int serial_ports(strv *out)
{
    return add_glob("/dev/serial/by-id/*", out) + add_glob("/dev/ttyUSB*", out) + add_glob("/dev/ttyACM*", out);
}

int hidraw_devices(strv *out) { return add_glob("/dev/hidraw*", out); }

char *tool_version(const char *name)
{
    char *path = which(name);
    if (!path) return NULL;
    const char *arg = "--version", *re = "([0-9]+(\\.[0-9]+)+)";
    if (!strcmp(name, "pat")) arg = "version";
    else if (!strcmp(name, "ardopcf")) arg = "-h", re = "Version ([0-9.]+)";
    else if (!strcmp(name, "mercury")) arg = "-V", re = "Version ([0-9.]+)";
    else if (!strcmp(name, "direwolf")) arg = "-u", re = "version ([0-9.A-Za-z-]+)";
    else if (!strcmp(name, "rigctld")) re = "Hamlib ([0-9.~A-Za-z-]+)";
    char *argv[] = {path, (char *)arg, NULL};
    char *text = NULL;
    run_capture(argv, NULL, &text, 5000);
    free(path);
    regex_t rx;
    char *out = xstrdup("installed");
    if (text && regcomp(&rx, re, REG_EXTENDED | REG_ICASE) == 0) {
        regmatch_t m[2];
        if (regexec(&rx, text, 2, m, 0) == 0) {
            free(out);
            out = xstrndup(text + m[1].rm_so, (size_t)(m[1].rm_eo - m[1].rm_so));
        }
        regfree(&rx);
    }
    free(text);
    return out;
}

int external_displays(char *names, size_t n)
{
    DIR *d = opendir("/sys/class/drm");
    int count = 0;
    if (names && n) names[0] = 0;
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        /* card0-HDMI-A-1, card1-DP-1, card0-Composite-1 (not DSI/SPI panels) */
        const char *dash = strchr(e->d_name, '-');
        if (!dash || !(strstr(dash, "HDMI") || strstr(dash, "DP-") || strstr(dash, "Composite"))) continue;
        char path[512];
        snprintf(path, sizeof path, "/sys/class/drm/%s/status", e->d_name);
        char *st = read_file(path, NULL);
        if (st && starts_with(st, "connected")) {
            count++;
            if (names && strlen(names) + strlen(dash + 1) + 2 < n) {
                if (*names) strcat(names, " ");
                strcat(names, dash + 1);
            }
        }
        free(st);
    }
    closedir(d);
    return count;
}

int framebuffers(strv *out)
{
    int before = out->n;
    for (int i = 0; i < 8; i++) {
        char p[96], name[64] = "", size[32] = "", bpp[8] = "";
        snprintf(p, sizeof p, "/sys/class/graphics/fb%d", i);
        if (!is_dir(p)) continue;
        char f[128], *v;
        snprintf(f, sizeof f, "%s/name", p);
        if ((v = read_file(f, NULL))) scopy(name, sizeof name, str_trim(v)), free(v);
        snprintf(f, sizeof f, "%s/virtual_size", p);
        if ((v = read_file(f, NULL))) scopy(size, sizeof size, str_trim(v)), free(v);
        snprintf(f, sizeof f, "%s/bits_per_pixel", p);
        if ((v = read_file(f, NULL))) scopy(bpp, sizeof bpp, str_trim(v)), free(v);
        for (char *c = size; *c; c++)
            if (*c == ',') *c = 'x';
        sv_pushf(out, "/dev/fb%d  %s  %s  %s bpp", i, name, size, bpp);
    }
    return out->n - before;
}

int keyboards(strv *out)
{
    int before = out->n;
    char *text = read_file("/proc/bus/input/devices", NULL);
    if (!text) return 0;
    char name[128] = "";
    char *save = NULL;
    for (char *l = strtok_r(text, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        if (starts_with(l, "N: Name=")) {
            scopy(name, sizeof name, l + 8);
            size_t len = strlen(name);
            if (len && name[len - 1] == '"') name[len - 1] = 0;
            if (name[0] == '"') memmove(name, name + 1, strlen(name));
        } else if (starts_with(l, "H: Handlers=") && strstr(l, "kbd") && name[0]) {
            sv_pushf(out, "%s%s", name, kbd_is_builtin_name(name) ? "  (CardputerZero keypad: Sym layer)" : "");
            name[0] = 0;
        }
    }
    free(text);
    return out->n - before;
}
