# CardputerZero hardware and bring-up notes

## The device

M5Stack CardputerZero (C154), as published by M5Stack and press coverage
in May 2026:

- Raspberry Pi **CM0**: RP3A0 (BCM2837) quad Cortex-A53 @ 1 GHz, **512 MB** RAM,
  2.4 GHz Wi-Fi, Bluetooth
- **1.9" 320×170 LCD**, 46-key keyboard, speaker, mic, 1500 mAh battery
- 3× USB, Fast Ethernet, microSD, HDMI out; camera and IMU (not on the Lite)

What ZeroLink assumes from this:

- **arm64 Debian 13 (trixie)**, which Raspberry Pi OS is based on. The
  scripts also handle armhf.
- The UI fits the **LCD console**: 40×10 characters with the default 8×16
  font, 53×14 with Terminus 6×12 (**Settings → Font size** for now, or
  `scripts/setup-console-font.sh` for boot).
- The radio's sound card and PTT go through **USB** (Digirig, AIOC,
  SignaLink, or a radio with a built-in USB codec).
- **512 MB RAM**: Mercury builds with one job, and only one modem runs at a time.
  ZeroLink itself is a ~160 KB C binary using about 3 MB of RAM.

## Bigger screens

ZeroLink switches to its **large layout** (sidebar and split panes) whenever
the terminal is at least 80×24, and back when it shrinks. **Settings →
Layout** can pin either layout.

| Setup | Console size | What to do |
|-------|--------------|------------|
| CardputerZero LCD, 8×16 font | 40×10 | nothing (compact) |
| CardputerZero LCD, 6×12 font | 53×14 | Settings → Font size → Small |
| CardputerZero + 1080p HDMI | 240×67 (8×16), 160×45 (12×24), 120×33 (16×32) | install **External display helper**; pick a bigger font if the text is too small |
| uConsole (1280×720 panel) | 160×45 (8×16), 106×30 (12×24) | nothing; terminal or console both work |
| SSH / desktop terminal | the window size | nothing |

**External display helper (experimental).** The CardputerZero's text console
stays on the LCD when HDMI is plugged in. `scripts/setup-display.sh`
installs `/usr/local/sbin/zerolink-display` and a udev rule on DRM hotplug
events. The helper finds the framebuffer behind the connected HDMI/DP
connector by matching sysfs device links (not driver names, which we have
not seen on the real board yet) and moves ttys 1–6 there with `con2fbmap`,
then back to the LCD on unplug. `zerolink-display status` shows what it
detects. If it guesses wrong, set `LCD_FB=` / `EXT_FB=` in
`/etc/default/zerolink-display`. Remove it with
`setup-display.sh --remove`.

ZeroLink's sidebar and `zerolink doctor` list connected displays from
`/sys/class/drm/*/status`, whether or not the helper is installed.

## Radio interfaces and PTT settings

| Interface | Audio in/out | ZeroLink PTT setting |
|-----------|--------------|----------------------|
| Digirig Mobile | USB codec (`plughw:N,0`) | `rts`, device `/dev/ttyUSB0` (or `rigctld` for CAT) |
| AIOC (All-In-One Cable) | USB codec | `cm108`, device `/dev/hidrawN`, GPIO 3 |
| SignaLink USB | USB codec | `vox` |
| Radio with USB CAT and audio (IC-7300, FT-991A, ...) | its USB codec | `rigctld` + rig model, or `rts` on the CAT port |
| Pi GPIO driving a transistor | USB codec | `gpio`, BCM pin (default 17) |

How each PTT method is passed to each modem:

| PTT | ardopcf | Mercury (`mercury.ini`) | Dire Wolf |
|-----|---------|-------------------------|-----------|
| vox | (none) | `method = none` | (none) |
| rts | `-p DEV` | `method = serial`, `line = rts` | `PTT DEV RTS` |
| dtr | not supported | `method = serial`, `line = dtr` | `PTT DEV DTR` |
| cm108 | `-p DEV` | `method = cm108`, `cm108_gpio` | `PTT CM108 DEV` |
| gpio | `-g PIN` | `method = gpio`, `gpio_line` | `PTT GPIO PIN` |
| rigctld | Pat keys PTT (`ptt_ctrl`) | `method = hamlib`, model 2 → rigctld | `PTT RIG 2 localhost:4532` |

When rig control is on, Pat also gets a `zerolink` entry in `hamlib_rigs`,
so gateway frequencies (`?freq=`) tune the radio. With rig control off,
ZeroLink drops `freq=` from the connect URL and you tune the radio yourself
(the dial frequency is shown on the Connect screen).

## Interoperability notes (Pat 1.1.0)

- **Mercury through VARA.** Pat has no Mercury transport. Mercury implements
  the VARA TCP TNC protocol, so ZeroLink uses Pat's `varahf` transport
  pointed at Mercury's port 8300. Tested: Pat sends `MYCALL`, `BW2300`,
  `WINLINK SESSION` and `CONNECT`, and Mercury accepts them. Pat 1.1.0's
  `rmslist -m mercury` already prints `varahf:///` URLs for Mercury gateways.
- **Account prompt.** If Pat cannot confirm your Winlink account online,
  it waits on stdin for `c(ontinue)` / `a(bort)`. ZeroLink detects this and
  shows a yes/no dialog. Create the account and set the password first
  (Settings → Password) to avoid an over-the-air activation.
- **Dire Wolf from Debian.** The Debian package can enable a `direwolf`
  system service. `install-ax25.sh` disables it, because ZeroLink runs
  Dire Wolf itself with its own config.

## Bring-up checklist on the real device

1. Flash the M5Stack image (or Raspberry Pi OS Lite trixie arm64). Boot it
   and connect to Wi-Fi.
2. `sudo ./install.sh`, then run `zerolink` and enter your callsign.
3. **Setup → Device permissions**, then log out and back in.
4. **Settings → Font size → Small 6×12**, if 40×10 feels cramped (and
   **Setup → Boot console font** to make it the boot default).
5. Check the keyboard: do the arrow, Esc and Ctrl keys arrive? (If not,
   `j`/`k`, `` ` `` and the digit shortcuts still work. Note what the
   keyboard driver sends so the key maps can be tuned.)
6. **Setup → Install everything** (Mercury takes a long time).
7. Plug in the radio interface. **Setup → System check** should list it.
   **Settings → Audio in/out and PTT**.
8. **Modems → ARDOP → Start**, then **View log**: it should show the sound
   card opened.
9. Key test: **Modems → Show command** lets you run the modem by hand.
   `mercury -Q` keys PTT for one second.
10. **Connect → Telnet** first, to prove the account and password. Then
    **Connect → ARDOP / Mercury / AX.25 → Find gateway**.
11. Optional: **Setup → External display helper**, then plug in HDMI. Check
    `zerolink-display status` and `ls /sys/class/graphics/` and note the
    framebuffer names, so the helper's detection can be confirmed.
