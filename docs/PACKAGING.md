# Packaging and the CardputerZero store

ZeroLink ships as one Debian package, `zerolink`, built by
`packaging/build-deb.sh`. The same arm64 `.deb` installs on the CardputerZero
(from a file, a GitHub release or the CardputerZero AppStore) and on the
uConsole (Debian 13). ZeroLink is for these ARM devices only: there are no
packages for other architectures, and `build-deb.sh` refuses to run on one.

## The rule: no package without a clean test run

`build-deb.sh` builds a `.deb` only when every check passes with no errors.
If anything fails, it stops and writes nothing:

1. **rc / release:** the git tree is clean, so the package is exactly one
   commit.
2. **Compile with `-Werror`:** a compiler warning counts as an error.
3. **Unit tests** (`tests/tests.c`): every check passes (`N checks, 0 failed`).
4. **shellcheck** on every script, including the package's postinst.
5. **valgrind** on the unit tests: no memory errors and no leaks.
6. **Smoke test** of the packaged binary:
   - `zerolink version` reports the package version;
   - the helper scripts are found in `/usr/share/zerolink/scripts`;
   - `zerolink doctor` runs;
   - the launcher entry runs `/usr/bin/zerolink`.
7. **Store rules** (`packaging/store-check.py`): the CardputerZero AppStore's
   rules for install paths, the launcher `.desktop` and icon, maintainer
   scripts, setuid files, the Maintainer field, and `app-builder.json`.
   - When online, it also runs the store's own policy scripts, the ones
     `czdev publish` and the store's CI run.
   - A release candidate or release must pass them online.

Only a test build may skip a step: `--offline` skips 7's online part, and
`--no-valgrind` skips 5. Packages are arm64 only: `build-deb.sh` runs on the
CardputerZero, the uConsole or another arm64 Debian 13 machine (GitHub's
arm64 runner), and refuses anything else. Each `.deb` comes with a `.sha256` and a `.build-info.txt`
recording what passed.

## Channels and versions

| Command | Version | For |
|---|---|---|
| `make deb` / `packaging/build-deb.sh test` | `0.2.0~git20261208.1624.d65fc83` | trying a change on the device |
| `make deb-rc` / `packaging/build-deb.sh rc [N]` | `0.2.0~rc1` (next after the `v0.2.0-rc*` tags) | a release candidate |
| `make deb-release` / `packaging/build-deb.sh release` | `0.2.0` | the release |

Debian orders these test < rc < release, so installing a candidate replaces
a test build and the release replaces the candidates. The base version is
`VERSION` in the Makefile; `"version"` in `app-builder.json` must match it,
and the build checks that.

Building needs arm64 Debian 13: the CardputerZero or uConsole itself, or
another arm64 trixie machine:

```sh
sudo apt install build-essential pkg-config dpkg-dev libncurses-dev libcjson-dev \
  libvterm-dev zlib1g-dev shellcheck valgrind python3
make deb                     # -> dist/zerolink_<version>_<arch>.deb (+ .sha256, .build-info.txt)
```

`make deb` runs `make clean` first, so it rebuilds `build/` from scratch.

## Installing a .deb

```sh
scp dist/zerolink_*_arm64.deb pi@cardputer.local:/tmp/
ssh pi@cardputer.local sudo apt install /tmp/zerolink_*_arm64.deb
```

`apt` pulls in the libraries it needs (libncursesw6, libcjson1). libvterm is
built into ZeroLink (`VTERM_STATIC` in the Makefile), so the package doesn't
need `libvterm0`: some CardputerZero images can't install it, and the build
fails if a package would depend on it.
On the CardputerZero the package's postinst adds the device's users to the
`video` and `input` groups, so ZeroLink can draw on the LCD and read the
keypad when the launcher starts it. Reboot once afterwards. Pat, the modems
and Hamlib still come from **Setup & install** in ZeroLink.

Two things differ from `install.sh`:
- The package installs to `/usr`; `install.sh` installs to `/usr/local`.
  Remove an older source install first (in that checkout:
  `sudo make uninstall PREFIX=/usr/local APPLAUNCH=`). The postinst warns if
  it finds one, and `install.sh` refuses to run over the package.
- The package has only the CardputerZero launcher entry. The store rejects
  the freedesktop one (`/usr/share/applications`), so desktop menus don't
  list ZeroLink; run `zerolink` in a terminal.

`sudo apt remove zerolink` removes it. Settings in `~/.config/zerolink` and
Pat's mailbox stay.

## GitHub builds (.github/workflows/deb.yml)

| Event | Result |
|---|---|
| push to a branch, pull request | an arm64 test build, as a run artifact |
| tag `v0.2.0-rc1` | release candidate `0.2.0~rc1`, a GitHub **pre-release** with the `.deb` |
| tag `v0.2.0` | release `0.2.0`, a **draft** GitHub release (publish it by hand) |

- The package is built natively on GitHub's arm64 runner
  (`ubuntu-24.04-arm`, available to private repositories), in a Debian 13
  container, with every check including valgrind.
- A tag must match `VERSION` in the Makefile, or the run fails.
- The repository is private, so its artifacts and releases are downloadable
  only by people with access to it.

## Publishing to the CardputerZero AppStore

The store takes `.deb` packages through **czdev**, the CLI in
[CardputerZero AppBuilder](https://github.com/m5stack/CardputerZero-AppBuilder)
(or the web portal, dev.cardputer.cc). czdev uploads the `.deb` to a release
in your fork of
[CardputerZero/packages](https://github.com/CardputerZero/packages) and opens a
pull request there with the listing. The store's CI checks it again, and a
maintainer merges it.

The listing is the `store` section of [`app-builder.json`](../app-builder.json):

| Field | ZeroLink |
|---|---|
| title (`app_name`) | ZeroLink |
| summary / description | Winlink email over ham radio, with Pat and the three modems |
| categories | Radio & Comms |
| screenshots | `packaging/store/screenshots/*.png`, six 320×170 PNGs (`tools/store-screenshots.sh` makes them; they show the demo station K1ABC) |
| icon | `share/applaunch/icon-256.png` (256×256). The launcher's own icons are `share/applaunch/zerolink*.png`, inside the package |
| license | GPL-3.0-or-later |
| share code | `ZLNK` (users type it in the store to find the app; it was free on 2026-12-08) |
| permissions | microphone (radio audio in), network (gateways list, telnet, installs), additional hardware (radio, CAT, USB sound card), background service (the modems run as background processes), external display (HDMI) |
| locales | zh-CN and ja titles and summaries |

Steps, after the release candidate or release has been tested on the device:

```sh
git clone https://github.com/m5stack/CardputerZero-AppBuilder.git ~/AppBuilder
~/AppBuilder/czdev login                 # once: GitHub device-flow login
cd ZeroLink                              # czdev reads app-builder.json from here
make deb-release                         # on the CardputerZero (arm64); or take the CI's arm64 .deb
python3 packaging/store-check.py dist/zerolink_0.2.0_arm64.deb --require-online
~/AppBuilder/czdev publish --deb dist/zerolink_0.2.0_arm64.deb
```

- **The first release** of an app is reviewed by hand. Post a short video of
  ZeroLink running on a real CardputerZero in the pull request's comments; a
  maintainer merges it after watching.
- **Later versions** merge automatically once the checks pass. The store
  keeps only the highest version, so a release replaces its candidates.
- **Listing changes only** (text, screenshots, icon):
  `czdev publish --meta-only`.
- Package names are first come, first served: whoever publishes `zerolink`
  first owns it.

Before the first submission:

- [ ] Make the source public, or drop `source_repo` from `app-builder.json`
      (it points at the private repository). As GPL software, the source has
      to be available to people who get the package.
- [ ] Confirm the license (GPL-3.0-or-later, as in `LICENSE` and the source
      files adapted from QSO-Zero).
- [ ] Check `author.display_name` in `app-builder.json` and the Maintainer in
      `packaging/debian/maintainer`; both are what the store shows.
- [ ] Record the device video.

## Files

| File | What |
|---|---|
| `packaging/build-deb.sh` | the gated build (`make deb`, `deb-rc`, `deb-release`) |
| `packaging/store-check.py` | the store rules, offline and with the store's own scripts |
| `packaging/debian/control.in` | package metadata; Depends comes from `dpkg-shlibdeps` |
| `packaging/debian/postinst` | CardputerZero only: `video` and `input` groups for the launcher |
| `packaging/debian/copyright`, `LICENSE` | GPL-3.0-or-later |
| `packaging/debian/maintainer` | the Maintainer field (`ZEROLINK_MAINTAINER` overrides it) |
| `app-builder.json` | the store listing czdev publishes |
| `packaging/store/screenshots/` | 320×170 store screenshots |
| `tools/fbshot.py`, `tools/store-screenshots.sh` | screenshots without hardware |
| `.github/workflows/deb.yml` | test builds, candidates and releases on GitHub |
