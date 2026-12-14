#define _GNU_SOURCE
#include "about.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sysinfo.h"
#include "util.h"

/* The Makefile passes these; packaging/build-deb.sh sets the channel. */
#ifndef ZL_VERSION
#define ZL_VERSION "?"
#endif
#ifndef ZL_CHANNEL
#define ZL_CHANNEL ""
#endif
#ifndef ZL_COMMIT
#define ZL_COMMIT ""
#endif
#ifndef ZL_BUILT
#define ZL_BUILT ""
#endif

const char *about_channel(const char *channel)
{
    if (!strcmp(channel, "test")) return "test build";
    if (!strcmp(channel, "rc")) return "release candidate";
    if (!strcmp(channel, "release")) return "release";
    return "built from source";
}

void about_base_version(const char *version, char *out, size_t n)
{
    snprintf(out, n, "%.*s", (int)strcspn(version, "~"), version);
}

void about_short(char *out, size_t n)
{
    char base[32];
    about_base_version(ZL_VERSION, base, sizeof base);
    snprintf(out, n, "%s, %s", base, about_channel(ZL_CHANNEL));
}

static const char *or_unknown(const char *s) { return *s ? s : "unknown"; }

/* Lines stay within 40 columns where they can: the CardputerZero's LCD. */
char *about_text(void)
{
    static const struct {
        const char *title, *binary;
    } tools[] = {{"Pat", "pat"}, {"Hamlib", "rigctld"}, {"ardopcf", "ardopcf"}, {"Mercury", "mercury"},
                 {"Dire Wolf", "direwolf"}};
    sbuf b;
    sb_init(&b);
    char s[64];
    about_short(s, sizeof s);
    sb_printf(&b, "ZeroLink %s\n", s);
    sb_puts(&b, "A pocket Winlink client\n\n");
    sb_puts(&b, ZL_REPO "\n");
    sb_puts(&b, "License: GPL-3.0-or-later\n\n");
    sb_printf(&b, "Build:\n  %s\n", ZL_VERSION);
    sb_printf(&b, "  commit %s\n", or_unknown(ZL_COMMIT));
    sb_printf(&b, "  built  %s\n\n", or_unknown(ZL_BUILT));

    sb_puts(&b, "Installed tools:\n");
    for (size_t i = 0; i < sizeof tools / sizeof *tools; i++) {
        char *v = tool_version(tools[i].binary);
        sb_printf(&b, "  %-9s %s\n", tools[i].title, v ? v : "not installed");
        free(v);
    }

    sb_puts(&b, "\nDevice:\n");
    char *model = read_file("/proc/device-tree/model", NULL); /* ends in a NUL */
    sb_printf(&b, "  %s\n", model && *model ? str_trim(model) : "unknown model");
    free(model);
    char *os = read_file("/etc/os-release", NULL), *p = os ? strstr(os, "PRETTY_NAME=") : NULL;
    if (p) {
        p += strlen("PRETTY_NAME=");
        p[strcspn(p, "\n")] = 0;
        if (*p == '"') p++;
        p[strcspn(p, "\"")] = 0;
    }
    sb_printf(&b, "  %s\n", p && *p ? p : "unknown system");
    free(os);
    return sb_steal(&b);
}
