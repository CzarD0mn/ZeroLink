"""Install Pat and the modems through the helper scripts in scripts/.

The scripts need root (apt, /usr/local). ZeroLink runs them in the real
terminal, outside the curses UI, so sudo can ask for a password and the
build output scrolls normally.
"""

from __future__ import annotations

import os
import shutil
import subprocess
from dataclasses import dataclass

from . import paths, system


@dataclass
class Component:
    key: str
    title: str
    script: str
    binaries: tuple[str, ...]
    note: str


COMPONENTS: dict[str, Component] = {c.key: c for c in (
    Component("pat", "Pat (Winlink client)", "install-pat.sh", ("pat",),
              "Downloads the official .deb from GitHub"),
    Component("ardop", "ARDOP modem (ardopcf)", "install-ardop.sh", ("ardopcf",),
              "Builds ardopcf from source (~5 min)"),
    Component("mercury", "Mercury HF modem", "install-mercury.sh", ("mercury",),
              "Builds Mercury from source (30+ min on CM0)"),
    Component("ax25", "AX.25 (Dire Wolf)", "install-ax25.sh", ("direwolf",),
              "Dire Wolf + ax25-tools from Debian"),
    Component("hamlib", "Hamlib rig control", "install-hamlib.sh", ("rigctld",),
              "rigctld from Debian, for CAT PTT and QSY"),
    Component("permissions", "Device permissions", "setup-permissions.sh", (),
              "Adds you to audio/dialout/gpio groups + CM108 udev rule"),
    Component("font", "Small console font", "setup-console-font.sh", (),
              "Terminus 6x12 so more text fits the 1.9in LCD"),
)}

ALL_ORDER = ("permissions", "pat", "hamlib", "ax25", "ardop", "mercury")


def script_path(component: str) -> str:
    return str(paths.scripts_dir() / COMPONENTS[component].script)


def installed(component: str) -> bool | None:
    """True/False for tool components, None for setup steps with no binary."""
    c = COMPONENTS[component]
    if not c.binaries:
        return None
    return all(system.which(b) for b in c.binaries)


def version(component: str) -> str | None:
    c = COMPONENTS[component]
    return system.tool_version(c.binaries[0]) if c.binaries else None


def install_argv(components: list[str]) -> list[str]:
    """Command that runs the scripts for the given components, as root."""
    if components == ["all"]:
        argv = ["bash", str(paths.scripts_dir() / "install-all.sh")]
    elif len(components) == 1:
        argv = ["bash", script_path(components[0])]
    else:
        argv = ["bash", str(paths.scripts_dir() / "install-all.sh"), *components]
    if os.geteuid() != 0:
        sudo = shutil.which("sudo")
        if sudo:
            # Keep the invoking user known to the scripts (SUDO_USER).
            argv = [sudo, "--preserve-env=ZEROLINK_VERSIONS_FILE", *argv]
    return argv


def run_in_terminal(components: list[str]) -> int:
    """Run install scripts attached to the current terminal. Returns exit code."""
    argv = install_argv(components)
    print("\n$ " + " ".join(argv) + "\n", flush=True)
    try:
        return subprocess.call(argv)
    except KeyboardInterrupt:
        return 130
    except FileNotFoundError as e:
        print(f"Cannot run installer: {e}")
        return 127
