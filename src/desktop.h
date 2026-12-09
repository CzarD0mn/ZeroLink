/* A menu entry for desktops with a freedesktop menu (LXDE, GNOME, KDE,
 * Xfce, the uConsole's desktop...), per user in
 * ~/.local/share/applications: the CardputerZero store doesn't let the
 * package install one in /usr/share/applications. It opens ZeroLink in the
 * desktop's terminal (Terminal=true). */
#ifndef ZL_DESKTOP_H
#define ZL_DESKTOP_H

#include <stddef.h>

char *desktop_entry_text(const char *exe, const char *icon);
void desktop_entry_path(char *out, size_t n);  /* the per-user file */
int desktop_entry_present(void);                /* per-user or system-wide */
int desktop_entry_install(char *msg, size_t n); /* 0, or -1 with the reason */
int desktop_entry_remove(char *msg, size_t n);
int desktop_session(void); /* running under X11 or Wayland */

#endif
