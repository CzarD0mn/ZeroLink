#define _GNU_SOURCE
#include "desktop.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "util.h"

char *desktop_entry_text(const char *exe, const char *icon)
{
    int quote = strpbrk(exe, " \t\"'\\$`") != NULL;
    return xasprintf("[Desktop Entry]\n"
                     "Type=Application\n"
                     "Name=ZeroLink\n"
                     "GenericName=Winlink client\n"
                     "Comment=Winlink email over radio with Pat, ARDOP, Mercury and AX.25\n"
                     "Exec=%s%s%s\n"
                     "Terminal=true\n"
                     "Icon=%s\n"
                     "Categories=Network;Email;HamRadio;\n"
                     "Keywords=winlink;pat;ardop;mercury;ax25;packet;ham;radio;\n"
                     "X-ZeroLink-Generated=true\n",
                     quote ? "\"" : "", exe, quote ? "\"" : "", icon);
}

void desktop_entry_path(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (x && *x == '/') snprintf(out, n, "%s/applications/zerolink.desktop", x);
    else snprintf(out, n, "%s/.local/share/applications/zerolink.desktop", home && *home ? home : ".");
}

int desktop_entry_present(void)
{
    char p[ZL_PATH];
    desktop_entry_path(p, sizeof p);
    return is_file(p) || is_file("/usr/share/applications/zerolink.desktop") ||
           is_file("/usr/local/share/applications/zerolink.desktop");
}

int desktop_session(void)
{
    const char *d = getenv("DISPLAY"), *w = getenv("WAYLAND_DISPLAY");
    return (d && *d) || (w && *w);
}

/* The icon installed next to the scripts (PREFIX/share/zerolink), or the
 * one in a source tree; else a stock theme icon. */
static void find_icon(const char *exe, char *out, size_t n)
{
    char dir[ZL_PATH];
    scopy(dir, sizeof dir, exe);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0;
    const char *rel[] = {"../share/zerolink/zerolink.png", "../share/applaunch/icon-256.png", NULL};
    for (int i = 0; rel[i]; i++) {
        char p[ZL_PATH * 2];
        snprintf(p, sizeof p, "%s/%s", dir, rel[i]);
        char *real = realpath(p, NULL);
        if (real && is_file(real)) {
            scopy(out, n, real);
            free(real);
            return;
        }
        free(real);
    }
    scopy(out, n, "mail-send-receive");
}

int desktop_entry_install(char *msg, size_t n)
{
    char exe[ZL_PATH], icon[ZL_PATH], path[ZL_PATH];
    ssize_t l = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (l <= 0) {
        snprintf(msg, n, "can't tell where zerolink is installed");
        return -1;
    }
    exe[l] = 0;
    find_icon(exe, icon, sizeof icon);
    desktop_entry_path(path, sizeof path);
    char dir[ZL_PATH];
    scopy(dir, sizeof dir, path);
    *strrchr(dir, '/') = 0;
    mkdirs(dir, 0755);
    char *t = desktop_entry_text(exe, icon);
    int rc = write_file(path, t, strlen(t), 0644);
    free(t);
    if (rc) {
        snprintf(msg, n, "can't write %s: %s", path, strerror(errno));
        return -1;
    }
    /* Most menus watch the folder; this refreshes the rest. */
    char *upd = which("update-desktop-database");
    if (upd) {
        char *argv[] = {upd, "-q", dir, NULL};
        char *out = NULL;
        run_capture(argv, NULL, &out, 10000);
        free(out);
        free(upd);
    }
    snprintf(msg, n, "Added ZeroLink to the menu (%s)", path);
    return 0;
}

int desktop_entry_remove(char *msg, size_t n)
{
    char path[ZL_PATH];
    desktop_entry_path(path, sizeof path);
    if (!is_file(path)) {
        snprintf(msg, n, "No menu entry of yours at %s", path);
        return 0;
    }
    if (unlink(path) < 0) {
        snprintf(msg, n, "can't remove %s: %s", path, strerror(errno));
        return -1;
    }
    snprintf(msg, n, "Removed %s", path);
    return 0;
}
