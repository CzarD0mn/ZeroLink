/* A small client for Hamlib's rigctld (its TCP "extended response"
 * protocol). ZeroLink runs rigctld as one of its services (modems.c) so
 * that Pat, ardopcf, Mercury, Dire Wolf and ZeroLink itself share the one
 * CAT port; this is how ZeroLink reads the VFO and sets the data mode.
 * Adapted from QSO-Zero's rig/rigctl.c (same owner, GPL-3.0-or-later). */
#ifndef ZL_RIGCTL_H
#define ZL_RIGCTL_H

#include <stddef.h>

/* Connect to rigctld on 127.0.0.1:port, retrying for up to wait_ms while
 * it starts. 0 on success. */
int rig_open(int port, int wait_ms);
void rig_close(void);
int rig_connected(void);
const char *rig_error(void);

/* Reply timeout (default 1500 ms; 0 = back to the default). */
void rig_set_timeout(int ms);

/* One command ("f", "M USB 3000", ...): 0 on RPRT 0, else the Hamlib
 * error (or -1). The first value ("Frequency: 14074000" -> "14074000")
 * goes into reply. */
int rig_cmd(const char *cmd, char *reply, size_t rsz);

long long rig_get_freq(void); /* Hz, -1 on error */
int rig_set_freq(long long hz);
int rig_get_mode(char *mode, size_t msz, int *passband);
int rig_set_mode(const char *mode, int passband);
int rig_ptt_off(void);
int rig_ptt_get(void); /* 1 = transmitting, 0 = not, -1 = the radio can't say */

/* Put the radio in its data mode: `want` (PKTUSB or USB) at `passband` Hz
 * (0 = 3000), read it back, and fall back to USB at the widest passband
 * the radio accepts (3000, 2900, 2800, 2700, 2400 Hz, its default). Writes
 * what it did into out ("PKTUSB 3000 Hz", "USB 2700 Hz (no data mode)").
 * 0 on success. */
int rig_data_mode(const char *want, int passband, char *out, size_t n);

/* The radio answers if "f" works: 0 and the frequency in *hz. */
int rig_probe(long long *hz);

#endif
