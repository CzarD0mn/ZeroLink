# ZeroLink

A pocket Winlink client for the **M5Stack CardputerZero** (Raspberry Pi CM0,
1.9" 320×170 LCD, 46-key keyboard) running **Debian 13 "trixie"**. It scales
up to bigger screens too: an HDMI monitor on the CardputerZero, or the
**ClockworkPi uConsole** (Raspberry Pi CM4/CM5). ZeroLink is for these ARM
devices only: the package is arm64, and the installers refuse other machines.

ZeroLink sends and receives Winlink email over amateur radio. It is a small
terminal UI written in C on top of **[Pat](https://getpat.io)**, the
Winlink client for Linux, and the soft modems that connect Pat to the radio:

| Mode | Modem | How Pat reaches it | Typical use |
|------|-------|--------------------|-------------|
| ARDOP | [ardopcf](https://github.com/pflarue/ardop) 1.0.4.1.3 | `ardop://` TCP 8515 | HF |
| Mercury | [Mercury](https://github.com/Rhizomatica/mercury) v1.9.27 | `varahf://` TCP 8300 (Mercury speaks the VARA TNC protocol) | HF |
| AX.25 | [Dire Wolf](https://github.com/wb2osz/direwolf) (Debian) | `ax25+agwpe://` AGW TCP 8000 | VHF/UHF packet |
| Telnet | none | `telnet` | Internet testing |

None of the modems are bundled. ZeroLink's **Setup & install** screen runs
helper scripts that install Pat and each modem on the device (see
[scripts/](scripts/)). Versions are pinned in
[scripts/versions.env](scripts/versions.env).

## What ZeroLink does

- **Mail**: Inbox, Outbox, Sent and Archive (Pat's mailbox). Read, reply,
  forward, archive, delete, and save attachments.
- **Compose**: a message editor sized for the small screen. Messages go to
  Pat's outbox with `pat compose`.
- **Connect**: choose ARDOP, Mercury, AX.25 or Telnet, then pick a gateway
  from `pat rmslist` (sorted by distance when your grid square is set) or
  from saved favorites. ZeroLink starts the right modem, runs `pat connect`
  and shows the live transcript. If Pat asks a question, such as an
  unconfirmed Winlink account, ZeroLink shows it as a yes/no dialog.
  Picking a gateway from the list tunes the radio to it at once (with rig
  control on), so you can listen first; nothing transmits until **Connect**.
  **Tries** (default 10) sets how many times it calls a gateway before
  giving up (see [Connect tries](#connect-tries)).
- Listens before calling and waits while other digital signals use the
  frequency (see [Busy check](#busy-check-listening-before-calling)).
- **Modems**: start, stop and view logs for ardopcf, Mercury, Dire Wolf and
  rigctld. Only one sound-card modem runs at a time. Modems run as
  background daemons, so they keep running if the UI is closed (unless
  **Settings → Stop on exit** is on, the default).
- **Settings**: callsign, grid, Winlink password, sound card, PTT and rig
  control. ZeroLink writes these into Pat's `config.json`, a generated
  `mercury.ini` and a generated `direwolf.conf`.
- **PTT methods**: VOX, serial RTS/DTR (Digirig), CM108 GPIO (AIOC), Pi GPIO,
  or CAT through Hamlib `rigctld`. Each one is mapped to the right flag for
  each modem.
- **Radio (CAT control)**: pick your radio and ZeroLink sets up Hamlib for it
  (see below).
- **Audio devices**: scans for sound cards, with filters for what it looks at,
  and sets their input and output levels with a live input meter (see below).
- **Radio profiles**: save each radio's settings under a name and switch
  between them (see below).

## Radios (CAT control)

**Settings → Radio** has profiles for QRP and portable radios. The profiles
come from QSO-Zero, which also gives the CAT and sound-card details:

| Radio | Hamlib model | CAT | Winlink mode | Notes |
|-------|--------------|-----|--------------|-------|
| QRP Labs QMX / QMX+ | 2057 (TS-480 2028 on older Hamlib) | USB, 115200 | USB, 3200 Hz | needs the QMX firmware with SSB |
| Xiegu G90 + Digirig | 3088 | 19200 | USB-D | |
| Xiegu X6100 | 3087 | USB, 19200 | USB-D | |
| Xiegu X6200 | 3091 (X6100 3087 on older Hamlib) | USB, 19200 | USB-D | |
| Icom IC-705 | 3085 | USB, 19200 | USB-D | |
| Yaesu FT-891 + Digirig | 1036 | 9600 | USB-D | 100 W: turn it down |
| Yaesu FT-817 / FT-818 + Digirig | 1020 / 1041 | 4800 | USB-D (DIG, USER-U) | not tried yet |
| Elecraft KX2 / KX3 | 2044 / 2045 | 38400 | USB-D (DATA A) | not tried yet |
| any other radio | the number from `rigctl -l` | you set it | USB-D | |

Picking a radio sets the Hamlib model, the CAT baud, PTT over CAT, and an
automatic CAT port and sound card. The note shown when you pick a radio
lists the settings to make on the radio itself (CAT rate, data input, ...).
After that:

- **Automatic CAT port.** ZeroLink looks for the radio in
  `/dev/serial/by-id` (QMX, Icom, CP2105, CP210x, ...) and saves by-id names,
  so a port that changes from ttyUSB0 to ttyUSB1 still works.
- **The radio must answer.** Starting rigctld, ZeroLink asks the radio for its
  frequency. If it does not answer, ZeroLink tries the profile's fallback
  Hamlib model (Debian 12's Hamlib 4.5 has no QMX or X6200 model), then the
  radio's other serial ports. A fallback that works is saved. Models the
  installed Hamlib doesn't list (`rigctld -l`) are skipped, and once Hamlib
  has the radio's own model ZeroLink switches back to it. Every attempt is
  written to the rigctld log (**Modems → Rig control → View log**).
- **Data mode before each HF connect.** For ARDOP and Mercury, ZeroLink puts
  the radio in USB-D / DATA-U (Hamlib `PKTUSB`) with a 3 kHz filter. A radio
  without a data mode gets USB at the widest filter it accepts (3000, 2900,
  2800, 2700 or 2400 Hz). **Settings → Data mode** turns this off.
- **Modems → Rig control → Test radio** shows the frequency and mode the
  radio reports, and **Set data mode now** sets the mode without connecting.

### Hamlib version

`zerolink install hamlib` installs the Hamlib in your OS's repositories.
`zerolink install hamlib-latest` (**Setup → Hamlib 4.7.2 (latest)**, or
`sudo ./install.sh --hamlib-latest`) installs Hamlib 4.7.2 or newer, and
fails unless that Hamlib has the **QRP Labs QMX (2057)** and **Xiegu X6200
(3091)** models:

1. Debian 13 (trixie): from `trixie-backports` (4.7.2-1~bpo13+1). If apt
   doesn't list backports, `/etc/apt/sources.list.d/zerolink-trixie-backports.sources`
   is added. Backports packages install only when asked for, so nothing else
   on the system is upgraded from there.
2. Newer Debian: the normal archive (forky and sid have 4.7.2).
3. If no repository has it (an older Debian or Raspberry Pi OS): the pinned release
   (`HAMLIB_VERSION`, URL and SHA-256 in `scripts/versions.env`) is built
   into `/opt/zerolink/hamlib-4.7.2` and its tools linked into
   `/usr/local/bin`. That copy keeps its own libhamlib, so Debian's (which
   Dire Wolf uses) is untouched. Expect 30+ minutes on a CM0. `scripts/install-hamlib.sh --remove-source` takes it
   out again; `--source` builds it even when apt has a good one.

The Setup row and `zerolink doctor` show the installed version and whether it
has both models. Debian 13's own Hamlib (4.6.2) already has them too; 4.7.2
adds the QMX's 230400-baud CAT and other fixes.

One `rigctld` serves everything: Pat tunes the radio to the gateway's
frequency through it, the modems key PTT through it, and ZeroLink reads and
sets the mode through it. Only one program can own the CAT port, so ZeroLink
talks to Hamlib this way rather than linking libhamlib itself. rigctld only
listens on 127.0.0.1.

## Audio devices

**Settings → Audio in / Audio out** list the sound devices found, and
**Settings → Audio scan** opens a screen that scans for them. Its first line
picks which kinds to look for:

| Key | Kind | Default |
|-----|------|---------|
| `u` | USB sound cards: radio codecs, Digirig, SignaLink, AIOC | on |
| `b` | built-in: the CardputerZero's ES8388, a Pi's headphone jack | off |
| `h` | HDMI audio (output only) | off |
| `s` | software devices: `default`, `pipewire`, `pulse` | off |

`r` scans again (after plugging something in), Enter uses a device for
input, output or both, and `a` sets both back to `auto`. The choice of kinds
is saved and applies to the Audio in / out pickers too.

`auto` (the default) picks the radio's USB sound card when a modem starts,
using the radio profile's name hints (the QMX's codec is "QMX", the
Digirig's "USB Audio Device"), and the output on the same card as the input.
Devices are saved as `plughw:CARD=<name>,DEV=0`, so they survive USB
renumbering. A modem will not start if its sound card is missing; it says
which one.

### Audio levels

**Settings → In level / Out level** open the **Audio levels** screen:

```
In  Mic        [###########.....]   70%
Out Speaker    [##########......]   60%
Peak -14 dBFS  [###########|....]
```

- **Left / Right** (fn + Z / C) turn the selected level down / up by 5 %,
  **Enter** types a value, **up / down** switch between In and Out, and `a`
  goes back to leaving the card's level alone.
- **In** is the receive audio into the modem. While no modem is running,
  the meter shows the input's peak level live. Aim for peaks of about
  −20 to −10 dBFS on band noise and signals. **CLIP** or a red reading means
  the input is overloaded: turn In down. USB radio interfaces with a CM108/
  CM119 chip (Digirig, many cables) start with the input at 100 % (+23 dB)
  and automatic gain on, which is usually far too hot. Setting In turns
  that automatic gain off.
- **Out** is the transmit audio to the radio. Raise it until the radio's
  ALC just starts to move, and no further. ZeroLink never plays a test tone
  (with VOX that would transmit), so set it while sending a message.
- The levels are applied through ALSA's mixer (`amixer`) each time a sound
  modem starts, so they come back after a reboot or a radio swap. A card
  without a level control (some radios' built-in codecs) says so: use the
  radio's own USB audio level menu then.

## Radio profiles

For an operator with more than one radio. **Settings → Profile** saves the
current radio settings under a name (`+ Save current radio settings as...`),
and switches between saved ones. A profile holds the audio devices and
levels, the PTT method and port, the radio and its CAT settings, the ARDOP
and Mercury bandwidths, the AX.25 speed and the connect tries. The callsign,
password, mail, favorites and display settings belong to the station and
stay the same.

The profile in use follows your changes: change a setting and it is saved in
that profile too. Switching asks to stop running modems, so the next
connection starts them with the other radio's settings. The sidebar of the
large layout shows the radio in use.

## Connect tries

**Tries** on the Connect screen (also **Settings → Connect tries**) is how
many times ZeroLink calls a gateway before giving up. The default is 10;
choose 1 to 30.

| Mode | How |
|------|-----|
| ARDOP | Pat's `connect_requests`: ardopcf sends that many connect requests |
| AX.25 | Dire Wolf's `RETRY` (AX.25 N2) |
| Mercury | Mercury has no such setting, so ZeroLink stops a call that hasn't connected after tries × 30 s (the session's title bar counts down) |

## Busy check: listening before calling

Before every radio call (ARDOP, Mercury and AX.25 packet) ZeroLink tunes the
radio, listens, and calls only after 8 seconds without a data signal. While
the frequency is in use the session shows **BUSY** and nothing is sent.

| Heard | What ZeroLink does |
|-------|--------------------|
| Digital modes (ARDOP, VARA, PACTOR, FT8, RTTY, PSK31, Olivia, packet...) and CW | waits until they have been gone for 8 s |
| Voice | doesn't wait |
| A steady carrier, static, noise | doesn't wait |

- While it listens: **x** stops, **o** calls anyway (it asks first).
- If it can't hear the radio (no sound card, no sound), it says so and asks;
  it never calls unheard by itself.
- **Settings -> Busy check** sets the clear time (6 to 60 s) or turns it off.
  Off leaves only Pat's wait on ardopcf's own detector, which voice trips too.
- `zerolink listen` prints what the check hears and never transmits: use it to
  see how it behaves on your band. Stop the modems first.

Limits: it listens before the call, not during it. Once the modem is calling or
connected it does its own timing, and ZeroLink doesn't cut in. A data signal as
wide as the radio's filter (VARA HF 2300, for example) looks like noise, so it
is noticed when it starts, not if it was already sending and never pauses.
Very weak signals can be missed, and now and then a long vowel is taken for
data, which only makes the wait longer.

## Built for a small computer

ZeroLink is plain C (C11) with libraries the system already has: ncursesw
and cJSON, plus libvterm and zlib for drawing straight to the screen when
the CardputerZero launcher starts it. The main loop sleeps in `poll()` and redraws only when
a key, a modem log line or a timer arrives, so it uses no CPU while idle.

Measured in a 53×14 terminal, against the earlier Python version:

| | C (this version) | Python prototype |
|-|------------------|------------------|
| Memory (RSS) | **2.8 MB** | 22 MB |
| Time to first screen | **5 ms** | 109 ms |
| CPU while idle | **< 0.1 ms/s** (unmeasurable) | 2 ms/s |
| Installed size | 162 KB binary | 110 KB of source + the Python runtime |

(Measured in the development container; on the CM0 expect slower times.
The relative difference should be similar.)

## Screen sizes and external displays

ZeroLink picks a layout from the screen size and switches live when the
size changes:

| Screen | Layout |
|--------|--------|
| 40×10 (LCD, 8×16 font) or 53×14 (LCD, 6×12 font) | **Compact**: title row, one list or page, key-hint row |
| 80×20 and larger (HDMI, uConsole, SSH) | **Large**: a status sidebar (station, mail counts, modem states, display), and split panes: folder list + message preview, compose form + body, session transcript + modem log |

**Settings → Layout** forces `compact` or `large` instead of `auto`.

### On the CardputerZero

`install.sh` adds ZeroLink to the CardputerZero launcher. The launcher starts
apps without a terminal, so ZeroLink then draws on the framebuffer itself and
reads the keyboard directly, the same way QSO-Zero does:

- **Screen.** ZeroLink uses the HDMI/DP monitor when one is connected,
  otherwise the LCD the launcher names. It checks every 2 seconds, so
  plugging in or unplugging a monitor moves ZeroLink to the other screen
  and switches the layout. On a monitor it picks the largest Terminus font
  that still gives at least 100×30 cells (80×24 on small monitors):
  16×32 on 1080p, 12×24 on 720p, doubled on 4K. The text is centred, and a
  portrait panel is drawn turned to landscape.
- **Fonts.** **Settings → LCD font** (6×12 = 53×14, or 8×16 = 40×10) and
  **Settings → Monitor font** (`auto`, or a fixed size) take effect at once.
  These two settings appear only on the CardputerZero. The fonts come from
  Debian's `console-setup-linux` package; if it is missing, ZeroLink falls
  back to a small built-in font.
- **Exit.** Hold **esc** for a second, as in the other launcher apps. A
  short press of esc is still "back".

Over SSH, or on the Linux console, ZeroLink runs as a normal terminal app.
`zerolink --fb` forces framebuffer mode and `zerolink --tty` terminal mode.

**uConsole.** Install the same way. `make install` adds a
`ZeroLink` entry to the desktop's application menu (it opens in a terminal),
and in a terminal window ZeroLink just follows the window size. The `.deb`
(Debian 13 / trixie images) has no menu entry; run `zerolink` in a terminal.
See docs/HARDWARE.md for the uConsole's console and panel sizes. None of the
CardputerZero handling above is installed or used on the uConsole.

## Install

```sh
git clone <this repo> ZeroLink    # or copy the folder over
cd ZeroLink
sudo ./install.sh                 # installs build tools, builds, installs to /usr/local
zerolink                          # first run asks for your callsign
```

`install.sh` installs `build-essential pkg-config libncurses-dev
libcjson-dev libvterm-dev zlib1g-dev alsa-utils` if needed, then runs `make`
and `make install`. Building takes well under a minute.

On the CardputerZero (found by its launcher or its keypad keymap) it also
installs `console-setup-linux` for the fonts, adds the launcher entry and
icon, adds you to the `video` and `input` groups (reboot afterwards), and
restarts the launcher so ZeroLink shows up.

Then open **Setup & install → Install everything**, or install only what you
need. You can also do it from the shell:

```sh
zerolink install all              # = permissions pat hamlib ax25 ardop mercury
zerolink install pat ardop        # just these
zerolink install hamlib-latest    # Hamlib 4.7.2+ with the QMX and X6200 models
sudo ./install.sh --all           # ZeroLink and the whole radio stack in one go
sudo ./install.sh --all --hamlib-latest   # the same, with Hamlib 4.7.2+
```

> **Mercury takes a long time to build on the CM0 (estimated 30+ minutes,
> not yet timed on the device).** The CM0 has 512 MB RAM, so the script runs
> `make -j1` and warns if swap is small. If a build runs out of memory, the
> install says so; see [Problems and logs](#problems-and-logs) for adding swap.

Installing also:
- adds you to the `audio`, `dialout`, `plugdev` and `gpio` groups (log out and
  back in afterwards),
- installs a udev rule so CM108/AIOC HID PTT works without root.

Uninstall with `sudo ./install.sh --uninstall`. That removes ZeroLink only:
Pat, the modems and your settings stay.

Each install keeps its full output in
`~/.local/state/zerolink/logs/install-<component>.log` (for example
`install-ardop.log`), so a failed build can be looked at afterwards. See
[Problems and logs](#problems-and-logs).

### Desktop menu (uConsole, LXDE, GNOME, KDE, Xfce)

On a computer with a desktop, ZeroLink offers once to add itself to the
application menu, so it starts without opening a terminal first. It opens in
the desktop's terminal window. To add or remove it yourself:

```sh
zerolink desktop            # adds ~/.local/share/applications/zerolink.desktop
zerolink desktop remove
```

or use **Settings → Menu entry**. The entry is per user: the package can't
install one for everybody, because the CardputerZero store doesn't allow
files in `/usr/share/applications`. A source install (`install.sh`) adds a
system-wide one.

### Debian package (.deb)

ZeroLink is also a `.deb`, for the CardputerZero AppStore, GitHub releases,
or copying to the device:

```sh
make deb                               # test build -> dist/zerolink_<version>_<arch>.deb
make deb-rc                            # release candidate 0.2.0~rcN
make deb-release                       # release 0.2.0
sudo apt install ./dist/zerolink_*.deb
```

A package is built only when every check passes: a `-Werror` build, the unit
tests, shellcheck, valgrind, a test of the packaged binary, and the
CardputerZero store's rules. The package installs to `/usr`. It carries the
launcher entry and icons. On the CardputerZero it adds you to the `video` and
`input` groups. Publishing to the store goes through `czdev`. See
[docs/PACKAGING.md](docs/PACKAGING.md).

## Keys

ZeroLink binds only letters, digits and real keys, never symbols: on the
CardputerZero `;` `,` `.` `/` and the other symbols are Sym-layer keys.

| Key | Action |
|-----|--------|
| arrows (CardputerZero: fn + F / X / Z / C), or `k` / `j` | move up / down |
| PgUp / PgDn (fn + L / M), or `b` / `space` | page up / down |
| `Enter`, `1`–`9` | open / pick |
| `esc`, `q`, Backspace, ← | back (on the home screen `q` quits and `esc` asks first) |
| hold `esc` 1 s | exit (CardputerZero launcher) |
| Compose: `p` | post to outbox |
| Connect: `c` | connect |
| Message: `r` `f` `a` `d` `s` | reply, forward, archive, delete, save attachments |
| Session: `x` / `i` | abort (press `x` twice to force) / type a line to Pat |
| Editor: `Ctrl-X` or `esc` | finish; `Ctrl-K` cuts a line, `Ctrl-G` help |

**The CardputerZero keyboard.** Its TCA8418 keypad sends each Sym symbol as a
key code of its own (Sym + 6 is code 43, which a US keymap reads as `\`;
here it means `^`). In framebuffer mode ZeroLink reads the stock keymap,
`/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`, and has the same
table built in. It applies it only to the built-in keypad, so a USB keyboard
plugged into the CardputerZero keeps the normal US layout. Over SSH or on
the console the terminal does this translation itself.

**Which version do I have?** **Settings -> About** (the last row) shows the
version, whether it is a test build, release candidate or release, the build
date and commit, this project's address, the installed tools and the device.
`zerolink about` prints the same.

## Command line

```
zerolink                    start the UI
zerolink --demo             UI in a throwaway sandbox with sample mail
zerolink about              version, build, project address, installed tools, device
zerolink version            just the version
zerolink doctor             versions, sound cards, serial ports, radio, displays, keyboards
zerolink report             save a problem report (versions, device, settings, logs) to ~/
zerolink install [...]      run the helper install scripts (uses sudo)
zerolink desktop [remove]   add (or remove) the desktop menu entry
zerolink modem start|stop|status|cmd [ardop|mercury|ax25|rig]
zerolink sync               write ZeroLink settings into Pat's config.json
zerolink --fb[=/dev/fbN]    draw on the framebuffer (the launcher does this)
zerolink --tty              stay in the terminal
```

## Files

| Path | What |
|------|------|
| `~/.config/zerolink/config.json` | ZeroLink settings |
| `~/.config/zerolink/mercury.ini`, `direwolf.conf` | generated modem configs |
| `~/.local/state/zerolink/logs/` | modem logs (`ardop.log`, `mercury.log`, `ax25.log`, `rig.log`), `pat-session.log`, install logs (`install-<component>.log`) |
| `~/zerolink-report-<date>.txt` | a problem report from `zerolink report` |
| `~/.local/share/applications/zerolink.desktop` | the desktop menu entry (`zerolink desktop`) |
| `~/.local/state/zerolink/run/` | modem pid files |
| `~/.config/pat/config.json` | Pat's config (ZeroLink updates only the keys it manages) |
| `~/.local/share/pat/mailbox/<CALL>/` | messages (owned by Pat) |
| `/usr/share/zerolink/scripts/` | helper scripts (`/usr/local/share/...` for a source install) |

## Problems and logs

ZeroLink keeps its logs in `~/.local/state/zerolink/logs/`. To send them to
whoever helps, run

```sh
zerolink report
```

It writes one text file, `~/zerolink-report-<date>.txt`, with the ZeroLink
version, the device (model, Debian version, memory, swap, free disk),
`zerolink doctor`, the settings, the generated modem configs, Pat's config
with the password left out, the end of each log, and any out-of-memory
messages from the kernel. Your callsign is in it. Copy it off the device
with `scp`, or a USB stick.

**A modem build that fails** (`zerolink install ardop`, `mercury`,
`hamlib-latest`): the whole output is in `install-<component>.log`, and
`zerolink report` includes it. To see it on screen:

```sh
less ~/.local/state/zerolink/logs/install-ardop.log
```

The CardputerZero has 512 MB of RAM. When the compiler runs out of memory,
the kernel stops it, and the install says so. Add a temporary 1 GB swap
file, run the install again, then remove it:

```sh
sudo fallocate -l 1G /var/tmp/zerolink.swap && sudo chmod 600 /var/tmp/zerolink.swap
sudo mkswap /var/tmp/zerolink.swap && sudo swapon /var/tmp/zerolink.swap
zerolink install ardop
sudo swapoff /var/tmp/zerolink.swap && sudo rm /var/tmp/zerolink.swap
```

## Developing

```sh
sudo apt install build-essential pkg-config libncurses-dev libcjson-dev \
     libvterm-dev zlib1g-dev console-setup-linux shellcheck
make                 # build/zerolink
make demo            # try the UI with sample mail
make check           # build + unit tests + shellcheck
```

Resize the terminal to 40×10, 53×14 or 80×20+ to see each layout.

Framebuffer mode can be tried without the device. A file stands in for
the framebuffer and a FIFO of `struct input_event` for the keypad:

```sh
mkfifo /tmp/kbd
ZEROLINK_FB_FILE=/tmp/fb.raw:320x170:16 ZEROLINK_INPUT=/tmp/kbd \
  build/zerolink --fb --demo
```

Layout:

```
src/
  main.c            command line and UI startup
  util.c paths.c    strings, files, processes, XDG paths
  config.c          settings (cJSON) + validation
  mailbox.c         B2F message parser and folder operations
  pat.c             Pat config sync, compose, connect URLs, rmslist parsing
  modems.c          modem command lines, generated configs, daemon manager
  proc.c            streaming child process (pat connect)
  sysinfo.c         tool versions, displays, keyboards
  devices.c         serial ports (by-id) and sound cards (/proc/asound), scan filters
  radios.c          QRP radio profiles: Hamlib models, CAT/audio hints, data mode
  rigctl.c          rigctld client: frequency, mode, data-mode fallback
  installer.c       maps components to helper scripts, keeps install logs
  about.c           About screen and `zerolink about`: version, build, tools, device
  report.c          `zerolink report`: versions, device, settings and logs in one file
  mixer.c           sound-card levels (amixer) and the input peak meter (arecord)
  desktop.c         per-user desktop menu entry
  demo.c            sample-mail sandbox
  fbterm.c          framebuffer mode: runs the UI in a pty, draws it with libvterm
  fbdev.c           framebuffer pick (HDMI / launcher LCD), drawing, rotation
  kbd.c             evdev keyboards, CardputerZero Sym keymap, hold-esc
  font.c            PSF console fonts (Terminus) + built-in fallback
  ui.c              ncurses toolkit: event loop, layouts, lists, forms, pager, editor, dialogs
  app.c             home screen, sidebar, shared views
  screens_mail.c    folders, message view, compose
  screens_radio.c   connect, session, modems
  screens_setup.c   setup/install, system check, settings, profiles
  screens_audio.c   audio levels and input meter
scripts/            install helpers (bash, run as root) + pinned versions
share/applaunch/    CardputerZero launcher entry and icons
packaging/          gated .deb build, store checks, Debian control files, store screenshots
app-builder.json    CardputerZero AppStore listing (czdev publish)
tools/              icon and screenshot generators
tests/tests.c       unit tests, with real Pat 1.1.0 fixtures in tests/fixtures/
docs/               hardware and interoperability notes
```

## Status

Verified without the hardware, in a development container and an arm64
Debian 13 system (not on the CardputerZero or uConsole yet):

- The helper scripts install Pat 1.1.0, ardopcf 1.0.4.1.3, Mercury v1.9.27,
  Dire Wolf 1.7 and Hamlib. Running them again is safe.
- Each modem starts through ZeroLink, and Pat connects to it: ARDOP TNC
  initialized, AGWPE (Dire Wolf) initialized, and Mercury answered Pat's
  VARA HF handshake (`MERCURY HF v4.9.0 (Mercury v1.9.27)`).
- The C UI works at 40×10, 53×14 and 120×30, including a live ARDOP session
  (modem auto-start, `pat connect`, abort) and quitting stops the modems.
- Framebuffer mode, driven with a file framebuffer and the real keypad
  keymap: the 320×170 LCD (53×14 and 40×10), a 170×320 portrait panel
  (rotated), and 1920×1080 (16×32 font, 120×33, large layout). Sym keys
  type the right symbols, a USB keyboard keeps US symbols, and holding esc
  exits.
- Rig control against Hamlib 4.5's real rigctld (dummy radio): frequency,
  mode, setting PKTUSB, and the fallback from QMX model 2057 (not in 4.5)
  to the TS-480 backend, with a clear error when nothing answers. The tests
  run the probe, the model fallback and the USB fallback against a fake
  rigctld, and the device scan against a fake QMX + Digirig.
- `install-hamlib.sh --latest` on Debian 13 (a trixie chroot): adds
  trixie-backports and upgrades Hamlib 4.6.2 to 4.7.2-1~bpo13+1 with the
  QMX and X6200 models; Dire Wolf 1.7 from trixie still runs against it. Where no
  repository has 4.7.2 it builds the pinned release instead, checksum
  checked, and `zerolink install hamlib-latest` runs it.
- 352 unit-test checks pass. Valgrind shows no memory errors and no leaks
  in the tests or in a scripted tour of every screen.

Not verified yet: CAT with a real radio (the profiles' Hamlib models and
CAT settings are from QSO-Zero and the radios' manuals); an over-the-air
exchange with an RMS gateway; on the
CardputerZero itself, the launcher entry, the real keypad, the LCD and
HDMI framebuffers and plugging in a monitor while ZeroLink runs; and build
times on the CM0. See
[docs/HARDWARE.md](docs/HARDWARE.md) for the bring-up checklist.

Planned work is listed in [docs/TODO.md](docs/TODO.md).
