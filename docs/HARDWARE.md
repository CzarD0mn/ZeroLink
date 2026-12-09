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
  scripts also handle armhf; other architectures (PCs) are not supported.
- ZeroLink starts from the **launcher** and draws on the LCD framebuffer
  itself: 53×14 cells with Terminus 6×12 (default) or 40×10 with 8×16
  (**Settings → LCD font**). Over SSH it is a normal terminal app.
- The **keyboard** is the TCA8418 keypad, read through evdev. Its Sym symbols
  have key codes of their own, defined by the stock keymap
  `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` (see below).
- The radio's sound card and PTT go through **USB** (Digirig, AIOC,
  SignaLink, or a radio with a built-in USB codec).
- **512 MB RAM**: Mercury builds with one job, and only one modem runs at a time.
  ZeroLink itself is a ~160 KB C binary using about 3 MB of RAM.

## Bigger screens

ZeroLink switches to its **large layout** (sidebar and split panes) whenever
the screen is at least 80×20 cells, and back when it shrinks. **Settings →
Layout** can pin either layout.

| Setup | Cells | What to do |
|-------|-------|------------|
| CardputerZero LCD, 6×12 font | 53×14 | nothing (compact) |
| CardputerZero LCD, 8×16 font | 40×10 | Settings → LCD font → 8x16 |
| CardputerZero + 1080p HDMI | 120×33 (16×32 font, auto) | plug it in; Settings → Monitor font for another size |
| CardputerZero + 720p HDMI | 106×30 (12×24 font, auto) | plug it in |
| uConsole console, 8×16 font (1280×720) | 160×45 | nothing |
| uConsole console, 12×24 font | 106×30 | nothing |
| uConsole console, 16×32 font | 80×22 | nothing (large layout from 80×20) |
| uConsole desktop terminal | the window size | below 80 columns (half a screen) it is the compact layout |
| SSH | the window size | nothing |

**How the CardputerZero picks a screen** (the same rules as QSO-Zero):

1. If an HDMI or DP connector in `/sys/class/drm/*/status` says
   `connected`, use the large framebuffer (wider or taller than 480 px).
2. Otherwise use the LCD named by `APPLAUNCH_LINUX_FBDEV_DEVICE` (set by
   the launcher), or else the smallest framebuffer.
3. Check again every 2 seconds and move when that changes.

On a monitor the font is the largest Terminus size that still gives at
least 100×30 cells, or 80×24 when nothing does. A font is doubled on very
large screens, and the cells are centred. A framebuffer taller than it is
wide (a portrait panel) is drawn rotated 90° clockwise.

**uConsole (CM4 / CM5).** ZeroLink runs as a terminal app there: on the Linux
console, in a terminal window, or over SSH. Nothing CardputerZero-specific is
installed or used. `zerolink --fb` also works on its 720×1280 panel: like the
console's `fbcon=rotate:1`, ZeroLink turns it 90° clockwise and gets 106×30
cells (12×24 font). A connected HDMI monitor gives 120×33 (1080p).
The target is Debian 13 (trixie) with ak-rex's uConsole kernel, the same
Debian release as the CardputerZero, so the arm64 `.deb` installs as it is.
It needs glibc 2.38; on an older Bookworm image, build from source with
`install.sh`. The `.deb` has no desktop-menu entry because the store doesn't
allow one; start `zerolink` from a terminal.

These sizes were checked without hardware. Run the terminal sizes in tmux
(`tmux new -x 80 -y 22 'build/zerolink --tty --demo'`) and the panel with
`FBSHOT_BPP=32 tools/fbshot.py OUT 720x1280 'shot:home'`.

`zerolink doctor` lists the framebuffers, their sizes, and the keyboards it
found.

Nothing about the console is changed: no `con2fbmap`, no `setfont`, no udev
rules. ZeroLink draws only while it runs.

## The CardputerZero keyboard

The TCA8418 keypad driver sends real key codes for the fn layer: fn + F / X /
Z / C are the arrow keys and fn + L / M are PgUp / PgDn. The Sym layer is
different. Each symbol has a key code of its own, and the stock console
keymap gives them their meaning. For example, code 43 is `^` (US layout:
`\`), 53 is `(`, 92 is `/`, 27 is `@`. A program that reads evdev with a
US table types the wrong symbols.

ZeroLink's framebuffer mode reads that keymap file (32 entries on the
current image) and has the same table built in for when the file is
missing. It applies the table only to the built-in keypad: a device named
like `tca8418` / `m5stack` / `cardputer`, or, if the keypad reports no name,
any nameless keyboard on a system that has the keymap file. USB keyboards
keep the US layout. Shift, Ctrl and Alt work on both.

Because those symbols are Sym chords, ZeroLink never binds a command to `;`
`,` `.` `/` `` ` `` or any other symbol key. It uses letters, digits, the
arrows, esc, Enter and Ctrl.

**Exit.** As in the other launcher apps, holding esc for one second exits.
While esc is down ZeroLink shows "Hold esc to exit". A shorter press is
delivered as esc (back) when the key is released.

**Permissions.** The launcher runs apps as the logged-in user. Drawing on
`/dev/fb*` needs the `video` group, and reading `/dev/input/event*` needs
`input`. `install.sh` and **Setup → Device permissions** add both, on the
CardputerZero only.

## Radio interfaces and PTT settings

| Interface | Audio in/out | ZeroLink PTT setting |
|-----------|--------------|----------------------|
| Digirig Mobile | USB codec (`plughw:CARD=Device`) | `rigctld` (CAT) with a radio profile, or `rts` on its port |
| AIOC (All-In-One Cable) | USB codec | `cm108`, device `/dev/hidrawN`, GPIO 3 |
| SignaLink USB | USB codec | `vox` |
| Radio with USB CAT and audio (QMX, IC-705, X6100, ...) | its USB codec | **Settings → Radio**: CAT, PTT and audio set up for you |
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

Don't key PTT with RTS/DTR on the same serial port rigctld uses for CAT:
two programs would fight over the port. Use PTT `rigctld` instead
(ZeroLink warns about this in System check).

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
3. **Setup → Device permissions**, then reboot. ZeroLink should be in the
   launcher.
4. Open it from the launcher. Check the keyboard: arrows (fn + F/X/Z/C),
   Sym symbols in a text field (Compose → To: `Sym` keys such as `@` `/`),
   and holding esc to exit. `zerolink doctor` lists the keyboards; the
   keypad should say "Sym layer". If a key is wrong, note its code from
   `evtest`.
5. **Settings → LCD font → 8x16** if 53×14 is too small to read.
6. **Setup → Install everything** (Mercury takes a long time).
   For a QMX or X6200, also **Setup → Hamlib 4.7.2 (latest)** (from
   trixie-backports, a minute or two). The System check should then say
   "Hamlib has the QMX and X6200 models" and rigctld 4.7.2.
7. Plug in the radio. **Settings → Radio** and pick it; read the note it
   shows and make those settings on the radio. **Setup → System check**
   should list its serial port and sound card, and say which ones ZeroLink
   uses. **Modems → Rig control → Test radio** should show the radio's
   frequency (this does not transmit).
8. **Modems → ARDOP → Start**, then **View log**: it should show the sound
   card opened.
9. Key test: **Modems → Show command** lets you run the modem by hand.
   `mercury -Q` keys PTT for one second. **This transmits**: use a dummy
   load or a clear frequency.
10. **Connect → Telnet** first, to prove the account and password. Then
    **Connect → ARDOP / Mercury / AX.25 → Find gateway**.
11. Plug in an HDMI monitor while ZeroLink runs: within 2 seconds it should
    move to the monitor in the large layout, and back to the LCD on unplug.
    If not, note `ls /sys/class/graphics/`, `cat /sys/class/graphics/fb*/name`
    and `cat /sys/class/drm/*/status`.
