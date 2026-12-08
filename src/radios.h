/* Radio profiles for CAT control through Hamlib's rigctld, aimed at QRP and
 * portable radios. Adapted from QSO-Zero's rig/radios.c (same owner,
 * GPL-3.0-or-later): Hamlib model numbers, fallbacks for older Hamlib, CAT
 * port and sound card hints, and the data-mode rule. */
#ifndef ZL_RADIOS_H
#define ZL_RADIOS_H

typedef struct {
    const char *id;          /* config value (rig.radio) */
    const char *name;        /* display name */
    int model;               /* Hamlib model (rigctl -l) */
    int fallback;            /* for older Hamlib (Debian 12 has 4.5), 0 = none */
    int baud;                /* CAT baud the radio is set to by default */
    const char *serial_hint; /* substrings of /dev/serial/by-id names, '|'; "@ifNN" = CAT interface */
    const char *serial_default;
    const char *audio_hint; /* substrings of the sound card's name, '|' */
    const char *data_mode;  /* Hamlib mode for Winlink: PKTUSB (USB-D / DATA-U), USB if it has none */
    int passband;           /* Hz asked for in data mode (0 = 3000) */
    float max_watts;
    const char *notes; /* radio-side settings, shown when it is picked */
} radio_t;

const radio_t *radio_find(const char *id);
const radio_t *radio_list(int *count);

#endif
