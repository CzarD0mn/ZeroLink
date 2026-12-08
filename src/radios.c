#include "radios.h"

#include <string.h>

/*
 * Hamlib model numbers (RIG_MAKE_MODEL(mfg, n) = mfg*1000 + n), checked
 * against `rigctl -l`:
 *   Yaesu FT-817 1020   FT-891 1036   FT-818 1041
 *   Kenwood TS-480 2028   Elecraft KX2 2044   KX3 2045   QRP Labs QMX 2057
 *   Icom IC-705 3085   Xiegu X6100 3087   G90 3088   X6200 3091
 * QMX and X6200 need Hamlib >= 4.6; on older Hamlib ZeroLink falls back to
 * the TS-480 / X6100 backends, which speak the same protocol.
 *
 * The QMX, QMX+, G90, X6100, X6200, IC-705 and FT-891 entries come from
 * QSO-Zero, where the QMX and the FT-891 + Digirig DR-891 were used on the
 * owner's radios. The FT-817/818 and KX2/KX3 entries are new here, with
 * settings from their manuals; they have not been tried with ZeroLink.
 *
 * RULE FOR EVERY RADIO: Winlink modes run in the radio's DATA / USB-Digital
 * mode. data_mode is "PKTUSB" (Hamlib's name for USB-D / DATA-U / PKT-U).
 * If the radio refuses it, ZeroLink falls back to USB at the widest
 * passband the radio accepts (rig_data_mode() in rigctl.c). Use "USB" here
 * only for a radio known to need it, and say why.
 *
 * QMX / QMX+: "USB" on purpose. ARDOP and Mercury send several tones at
 * once; the QMX's Digi mode transmits one tone at a time, so they need its
 * SSB (USB) mode, which needs QMX firmware with SSB. Set SSB "Filter RX"
 * to 3200 Hz on the radio (CAT can't). The QDX/QCX (Hamlib 2052) are
 * single-tone only and are left out for the same reason.
 *
 * FT-891: the radio's own CP2105 (Enhanced port, interface 0) carries CAT;
 * the Digirig DR-891 passes it through. PTT over CAT (no RTS line on that
 * path), as on the owner's FT-891 + DR-891.
 */
static const radio_t RADIOS[] = {
    {"qmx", "QRP Labs QMX / QMX+", 2057, 2028, 115200, "QMX|QRP_Labs", "/dev/ttyACM0", "QMX|QRP", "USB", 3200, 5.0f,
     "One USB cable: CAT + audio. ZeroLink uses USB (SSB) mode: ARDOP and Mercury need the QMX firmware with SSB. "
     "On the radio set SSB > Filter RX 3200 Hz."},
    {"g90", "Xiegu G90 + Digirig", 3088, 0, 19200, "CP210", "/dev/ttyUSB0", "Device|C-Media|USB Audio", "PKTUSB", 0,
     20.0f, "Digirig CAT cable to the G90's COMM port, audio to the head. Turn the power down for long Winlink sessions."},
    {"x6100", "Xiegu X6100", 3087, 0, 19200, "1a86|USB_Dual_Serial|CH34|CP210|@if02", "/dev/ttyACM1",
     "X6100|CODEC|USB Audio", "PKTUSB", 0, 10.0f, "Built-in USB CAT + audio. CI-V address 0xA4; set CAT baud 19200 in the radio."},
    {"x6200", "Xiegu X6200", 3091, 3087, 19200, "1a86|USB_Dual_Serial|CH34|CP210|@if02", "/dev/ttyACM1",
     "X6200|CODEC|USB Audio", "PKTUSB", 0, 8.0f, "Built-in USB CAT + audio (Hamlib X6200 backend, X6100 on older Hamlib). CAT baud 19200."},
    {"ic705", "Icom IC-705", 3085, 0, 19200, "Icom|IC-705|IC705", "/dev/ttyACM0", "CODEC|Burr-Brown|IC-705|IC705", "PKTUSB",
     0, 10.0f,
     "One USB cable to the micro-USB port: CAT (Serial Port A, if00) + audio. On the radio: SET > Connectors > MOD Input > "
     "DATA MOD = USB; CI-V address A4h; CI-V USB Echo Back OFF. 10 W on 13.8 V, 5 W on the battery."},
    {"ft891", "Yaesu FT-891 + Digirig", 1036, 0, 9600, "CP2105|CP210", "/dev/ttyUSB0", "Device|C-Media|USB Audio", "PKTUSB",
     0, 100.0f,
     "CAT through the radio's own USB port (CP2105, Enhanced port), PTT over CAT. Menu: 05-06 CAT RATE 9600, 05-08 CAT RTS "
     "DISABLE, 08-09 DATA IN SELECT REAR, 08-12 DATA BFO USB. Turn the power down for QRP."},
    {"ft817", "Yaesu FT-817 + Digirig", 1020, 0, 4800, "CP210|FTDI|FT232|CH34", "/dev/ttyUSB0", "Device|C-Media|USB Audio",
     "PKTUSB", 0, 5.0f,
     "CAT cable to the ACC jack, audio to the DATA jack. Menu 14 CAT RATE 4800, menu 26 DIG MODE USER-U. "
     "Not yet tried with ZeroLink."},
    {"ft818", "Yaesu FT-818 + Digirig", 1041, 1020, 4800, "CP210|FTDI|FT232|CH34", "/dev/ttyUSB0", "Device|C-Media|USB Audio",
     "PKTUSB", 0, 6.0f,
     "CAT cable to the ACC jack, audio to the DATA jack. Menu 14 CAT RATE 4800, menu 26 DIG MODE USER-U. "
     "Not yet tried with ZeroLink."},
    {"kx2", "Elecraft KX2", 2044, 0, 38400, "FTDI|FT232|KXUSB|CP210", "/dev/ttyUSB0", "Device|C-Media|USB Audio", "PKTUSB",
     0, 10.0f,
     "KXUSB cable for CAT, a USB sound card (or Digirig) for audio. Set the RS232 menu to 38400 and DATA MD to DATA A. "
     "Not yet tried with ZeroLink."},
    {"kx3", "Elecraft KX3", 2045, 0, 38400, "FTDI|FT232|KXUSB|CP210", "/dev/ttyUSB0", "Device|C-Media|USB Audio", "PKTUSB",
     0, 15.0f,
     "KXUSB cable for CAT, a USB sound card (or Digirig) for audio. Set the RS232 menu to 38400 and DATA MD to DATA A. "
     "Not yet tried with ZeroLink."},
};

const radio_t *radio_find(const char *id)
{
    if (!id || !*id) return NULL;
    for (size_t i = 0; i < sizeof RADIOS / sizeof *RADIOS; ++i)
        if (!strcmp(RADIOS[i].id, id)) return &RADIOS[i];
    return NULL;
}

const radio_t *radio_list(int *count)
{
    *count = (int)(sizeof RADIOS / sizeof *RADIOS);
    return RADIOS;
}
