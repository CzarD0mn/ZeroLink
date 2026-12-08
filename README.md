# ZeroLink

A pocket Winlink client for the **M5Stack CardputerZero** (Raspberry Pi CM0,
1.9" 320×170 LCD, 46-key keyboard) running **Debian 13 "trixie"**. It scales
up to bigger screens too: an HDMI monitor on the CardputerZero, or another
cyberdeck such as the **ClockworkPi uConsole** (Raspberry Pi CM4/CM5).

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

## Built for a small computer

ZeroLink is plain C (C11) with two libraries the system already has:
ncursesw and cJSON. The main loop sleeps in `poll()` and redraws only when
a key, a modem log line or a timer arrives, so it uses no CPU while idle.

Measured in a 53×14 terminal, against the earlier Python version:

| | C (this version) | Python prototype |
|-|------------------|------------------|
| Memory (RSS) | **2.8 MB** | 22 MB |
| Time to first screen | **5 ms** | 109 ms |
| CPU while idle | **< 0.1 ms/s** (unmeasurable) | 2 ms/s |
| Installed size | 162 KB binary | 110 KB of source + the Python runtime |

(x86-64 container figures; on the CM0 expect slower times. The relative
difference should be similar.)

## Screen sizes and external displays

ZeroLink picks a layout from the terminal size and switches live when the
size changes:

| Terminal | Layout |
|----------|--------|
| 40×10 (LCD, 8×16 font) or 53×14 (LCD, Terminus 6×12) | **Compact**: title row, one list or page, key-hint row |
| 80×24 and larger (HDMI, uConsole, SSH, desktop) | **Large**: a status sidebar (station, mail counts, modem states, display), and split panes: folder list + message preview, compose form + body, session transcript + modem log |

**Settings → Layout** forces `compact` or `large` instead of `auto`.

**Settings → Font size** (on the Linux console only) changes the console
font right away with `setfont`: 6×12 / 8×16 for the LCD, 12×24 / 16×32 to
make the large layout readable on a TV or monitor. ZeroLink restores your
choice every time it starts. **Setup → Boot console font** makes it the
system default instead.

**External display on the CardputerZero.** ZeroLink shows connected HDMI/DP
displays in its sidebar and in `zerolink doctor`. To move the console
itself to HDMI when you plug in a screen, install **Setup → External
display helper** (`scripts/setup-display.sh`, **experimental**). It adds a
udev rule that runs `con2fbmap` on display hotplug, to move the text
consoles to the HDMI framebuffer and back to the LCD when the display is
unplugged. ZeroLink then sees the bigger terminal and switches to the large
layout on its own.

**uConsole and other desktops.** Install the same way. `make install` also
adds a `ZeroLink` entry to the desktop's application menu (it opens in a
terminal). In a terminal window ZeroLink just follows the window size.

## Install

```sh
git clone <this repo> ZeroLink    # or copy the folder over
cd ZeroLink
sudo ./install.sh                 # installs build tools, builds, installs to /usr/local
zerolink                          # first run asks for your callsign
```

`install.sh` installs `build-essential pkg-config libncurses-dev
libcjson-dev alsa-utils` if needed, then runs `make` and `make install`.
Building takes well under a minute.

Then open **Setup & install → Install everything**, or install only what you
need. You can also do it from the shell:

```sh
zerolink install all              # = permissions pat hamlib ax25 ardop mercury
zerolink install pat ardop        # just these
zerolink install font display     # optional extras
sudo ./install.sh --all           # ZeroLink and the whole radio stack in one go
```

> **Mercury takes a long time to build on the CM0 (estimated 30+ minutes,
> not yet timed on the device).** The CM0 has 512 MB RAM, so the script runs
> `make -j1` and warns if swap is small. Enlarge swap first if the build
> runs out of memory (`CONF_SWAPSIZE=1024` in `/etc/dphys-swapfile`).

Installing also:
- adds you to the `audio`, `dialout`, `plugdev` and `gpio` groups (log out and
  back in afterwards),
- installs a udev rule so CM108/AIOC HID PTT works without root.

Uninstall with `sudo ./install.sh --uninstall`. That removes ZeroLink only:
Pat, the modems and your settings stay.

## Keys

Every list also works without arrow keys:

| Key | Action |
|-----|--------|
| `j` / `k`, `.` / `;`, arrows | move down / up |
| `space` / `b` (`/` / `,`) | page down / up |
| `Enter`, `1`–`9` | open / pick |
| `` ` ``, `Esc`, `q`, Backspace | back (on the home screen `q` quits; `` ` ``/`Esc` ask first) |
| Compose: `p` | post to outbox |
| Connect: `c` | connect |
| Message: `r` `f` `a` `d` `s` | reply, forward, archive, delete, save attachments |
| Session: `x` / `i` | abort (press `x` twice to force) / type a line to Pat |
| Editor: `Ctrl-X` or `Esc` | finish; `Ctrl-K` cuts a line, `Ctrl-G` help |

## Command line

```
zerolink                    start the UI
zerolink --demo             UI in a throwaway sandbox with sample mail
zerolink doctor             installed versions, sound cards, serial/HID ports, displays, problems
zerolink install [...]      run the helper install scripts (uses sudo)
zerolink modem start|stop|status|cmd [ardop|mercury|ax25|rig]
zerolink sync               write ZeroLink settings into Pat's config.json
```

## Files

| Path | What |
|------|------|
| `~/.config/zerolink/config.json` | ZeroLink settings |
| `~/.config/zerolink/mercury.ini`, `direwolf.conf` | generated modem configs |
| `~/.local/state/zerolink/logs/` | modem logs and `pat-session.log` |
| `~/.local/state/zerolink/run/` | modem pid files |
| `~/.config/pat/config.json` | Pat's config (ZeroLink updates only the keys it manages) |
| `~/.local/share/pat/mailbox/<CALL>/` | messages (owned by Pat) |
| `/usr/local/share/zerolink/scripts/` | installed helper scripts |

## Developing

```sh
sudo apt install build-essential pkg-config libncurses-dev libcjson-dev shellcheck
make                 # build/zerolink
make demo            # try the UI with sample mail
make check           # build + unit tests + shellcheck
```

Resize the terminal to 40×10, 53×14 or 80×24+ to see each layout.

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
  sysinfo.c         sound cards, ports, displays, console font
  installer.c       maps components to helper scripts
  demo.c            sample-mail sandbox
  ui.c              ncurses toolkit: event loop, layouts, lists, forms, pager, editor, dialogs
  app.c             home screen, sidebar, shared views
  screens_mail.c    folders, message view, compose
  screens_radio.c   connect, session, modems
  screens_setup.c   setup/install, system check, settings
scripts/            install helpers (bash, run as root) + pinned versions
tests/tests.c       unit tests, with real Pat 1.1.0 fixtures in tests/fixtures/
docs/               hardware and interoperability notes
```

## Status

Verified in a cloud container (x86-64, not on the CardputerZero yet):

- The helper scripts install Pat 1.1.0, ardopcf 1.0.4.1.3, Mercury v1.9.27,
  Dire Wolf 1.7 and Hamlib. Running them again is safe.
- Each modem starts through ZeroLink, and Pat connects to it: ARDOP TNC
  initialized, AGWPE (Dire Wolf) initialized, and Mercury answered Pat's
  VARA HF handshake (`MERCURY HF v4.9.0 (Mercury v1.9.27)`).
- The C UI works at 40×10, 53×14 and 120×30, including a live ARDOP session
  (modem auto-start, `pat connect`, abort) and quitting stops the modems.
- 167 unit-test checks pass. Valgrind shows no memory errors and no leaks
  in the tests or in a scripted tour of every screen.

Not verified yet: an over-the-air exchange with an RMS gateway, the
CardputerZero's own keyboard key codes, LCD console and HDMI framebuffer
layout (for the display helper), and build times on the CM0. See
[docs/HARDWARE.md](docs/HARDWARE.md) for the bring-up checklist.
