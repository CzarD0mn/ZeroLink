# ZeroLink

A pocket Winlink client for the **M5Stack CardputerZero** (Raspberry Pi CM0,
1.9" 320×170 LCD, 46-key keyboard) running **Debian 13 "trixie"**.

ZeroLink sends and receives Winlink email over amateur radio. It is a small
terminal UI on top of **[Pat](https://getpat.io)**, the Winlink client for
Linux, and the soft modems that connect Pat to the radio:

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

- **Mail**: Inbox, Outbox, Sent and Archive (Pat's mailbox), read, reply,
  forward, archive, delete, and save attachments.
- **Compose**: message editor sized for the small screen. Messages go to Pat's
  outbox with `pat compose`.
- **Connect**: choose ARDOP, Mercury, AX.25 or Telnet, then pick a gateway
  from `pat rmslist` (sorted by distance when your grid square is set) or
  save favorites. ZeroLink starts the right modem, runs `pat connect`
  and shows the live transcript. If Pat asks a question, such as an
  unconfirmed Winlink account, ZeroLink shows it as a yes/no dialog.
- **Modems**: start, stop and view logs for ardopcf, Mercury, Dire Wolf and
  rigctld. Only one sound-card modem runs at a time.
- **Settings**: callsign, grid, Winlink password, sound card, PTT and rig
  control. ZeroLink writes these into Pat's `config.json`, a generated
  `mercury.ini` and a generated `direwolf.conf`.
- **PTT methods**: VOX, serial RTS/DTR (Digirig), CM108 GPIO (AIOC), Pi GPIO,
  or CAT through Hamlib `rigctld`. Each one is mapped to the right flag for
  each modem.

## Install on the CardputerZero

```sh
git clone <this repo> ZeroLink    # or copy the folder over
cd ZeroLink
sudo ./install.sh                 # installs the `zerolink` command (pure Python, no pip)
zerolink                          # first run asks for your callsign
```

Then open **Setup & install → Install everything**, or install only what you
need. You can also do it from the shell:

```sh
zerolink install all              # = permissions pat hamlib ax25 ardop mercury
zerolink install pat ardop        # just these
sudo ./install.sh --all           # install ZeroLink and everything in one go
```

> **Mercury takes a long time to build on the CM0 (estimated 30+ minutes,
> not yet timed on the device).** It has 512 MB RAM, so the script runs
> `make -j1` and warns if swap is small. Enlarge swap first if the build
> runs out of memory (`CONF_SWAPSIZE=1024` in `/etc/dphys-swapfile`).

Installing also:
- adds you to the `audio`, `dialout`, `plugdev` and `gpio` groups (log out and
  back in afterwards),
- installs a udev rule so CM108/AIOC HID PTT works without root,
- can switch the console to Terminus 6×12 (**Setup → Small console font**),
  which fits 53×14 characters on the LCD instead of 40×10.

## Keys

The UI fits a 40×10 screen. Every list also works without arrow keys:

| Key | Action |
|-----|--------|
| `j` / `k`, `.` / `;`, arrows | move down / up |
| `space` / `b` (`/` / `,`) | page down / up |
| `Enter`, `1`–`9` | open / pick |
| `` ` ``, `Esc`, `q`, Backspace | back |
| Compose: `p` | post to outbox |
| Connect: `c` | connect |
| Message: `r` `f` `a` `s` | reply, forward, archive, save attachments |
| Session: `x` / `i` | abort / type a line to Pat |
| Editor: `Ctrl-X` or `Esc` | finish; `Ctrl-K` cuts a line, `Ctrl-G` help |

## Command line

```
zerolink                    start the UI
zerolink --demo             UI in a throwaway sandbox with sample mail
zerolink doctor             installed versions, sound cards, serial/HID ports, problems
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
| `~/.config/pat/config.json` | Pat's config (ZeroLink updates only the keys it manages) |
| `~/.local/share/pat/mailbox/<CALL>/` | messages (owned by Pat) |

## Developing on a desktop

ZeroLink is Python 3.11+ with only the standard library, so it runs on any
Linux box:

```sh
python3 -m zerolink --demo                  # try the UI
python3 -m unittest discover -s tests -t .  # unit tests
make check                                  # tests + pyflakes + shellcheck, if installed
```

To preview the LCD size, use a terminal sized 40×10 or 53×14.

Layout:

```
zerolink/
  __main__.py   CLI entry point
  config.py     settings + validation
  pat.py        Pat config sync, compose, connect URLs, rmslist parsing
  mailbox.py    B2F message parser and folder operations
  modems.py     modem command lines, generated configs, process manager
  installer.py  maps components to helper scripts
  system.py     devices, TCP checks, streaming subprocess
  tui/ui.py     curses toolkit (menus, forms, pager, editor, dialogs)
  tui/screens.py  the app's screens
scripts/        install helpers (bash, run as root) + pinned versions
tests/          unit tests with real Pat 1.1.0 fixtures
docs/           hardware and interoperability notes
```

## Status

Verified in a cloud container (x86-64, not on the CardputerZero yet):

- The helper scripts install Pat 1.1.0, ardopcf 1.0.4.1.3, Mercury v1.9.27,
  Dire Wolf 1.7 and Hamlib. Running them again is safe.
- Each modem starts through ZeroLink, and Pat connects to it: ARDOP TNC
  initialized, AGWPE (Dire Wolf) initialized, and Mercury answered Pat's
  VARA HF handshake (`MERCURY HF v4.9.0 (Mercury v1.9.27)`).
- The UI renders and works at 40×10 and 53×14, including a live session.

Not verified yet: an actual over-the-air exchange with an RMS gateway, the
CardputerZero's own keyboard key codes and LCD console, and build times on
the CM0. See [docs/HARDWARE.md](docs/HARDWARE.md) for the bring-up checklist.
