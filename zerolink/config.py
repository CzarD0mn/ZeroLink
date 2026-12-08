"""ZeroLink settings, stored as JSON in ~/.config/zerolink/config.json.

Settings are a nested dict merged over DEFAULTS, so files written by an
older ZeroLink keep working when new keys are added.
"""

from __future__ import annotations

import copy
import json
import os
import re
from pathlib import Path
from typing import Any

from . import paths

# PTT methods understood by ZeroLink. Each modem maps these to its own flags.
PTT_METHODS = ("vox", "rts", "dtr", "cm108", "gpio", "rigctld")

PTT_HELP = {
    "vox": "Radio/interface keys itself (VOX, SignaLink)",
    "rts": "Serial RTS line (Digirig, most cables)",
    "dtr": "Serial DTR line",
    "cm108": "CM108/CM119 sound chip GPIO (AIOC)",
    "gpio": "Pi GPIO pin (BCM numbering)",
    "rigctld": "CAT via Hamlib rigctld",
}

MODEMS = ("ardop", "mercury", "ax25")

DEFAULTS: dict[str, Any] = {
    "station": {
        "callsign": "",
        "locator": "",
    },
    "audio": {
        # ALSA device names. "plughw:" lets ALSA resample for the modems.
        "capture": "plughw:1,0",
        "playback": "plughw:1,0",
    },
    "ptt": {
        "method": "vox",
        "device": "/dev/ttyUSB0",  # serial port, hidraw device, or rig port
        "gpio_pin": 17,
        "cm108_gpio": 3,
    },
    "rig": {
        # Hamlib rigctld, used for CAT PTT and for ?freq= QSY in Pat.
        "enabled": False,
        "model": 1,  # 1 = Hamlib dummy rig
        "device": "/dev/ttyUSB0",
        "baud": 0,  # 0 = Hamlib default for the model
        "port": 4532,
    },
    "ardop": {
        "port": 8515,
        "bandwidth": 500,  # 200, 500, 1000 or 2000
        "extra_args": "",
    },
    "mercury": {
        "port": 8300,
        "broadcast_port": 8100,
        "bandwidth": 2300,  # 500 or 2300 (VARA-style BW command)
        "extra_args": "",
    },
    "ax25": {
        "modem": 1200,  # Dire Wolf MODEM speed: 300, 1200 or 9600
        "agw_port": 8000,
        "kiss_port": 8001,
        "extra_args": "",
    },
    "ui": {
        "stop_modems_on_exit": True,
        "last_transport": "ardop",
    },
    "favorites": [
        # {"name": "Local RMS", "url": "ax25:///N0CALL-10"}
    ],
}

CALLSIGN_RE = re.compile(r"^[A-Z0-9]{1,3}[0-9][A-Z0-9]{0,4}(-([0-9]|1[0-5]))?$")
LOCATOR_RE = re.compile(r"^[A-R]{2}[0-9]{2}([A-X]{2}([0-9]{2})?)?$", re.IGNORECASE)


def deep_merge(base: dict, override: dict) -> dict:
    """Return base updated recursively with override (neither is modified)."""
    out = copy.deepcopy(base)
    for key, value in override.items():
        if isinstance(value, dict) and isinstance(out.get(key), dict):
            out[key] = deep_merge(out[key], value)
        else:
            out[key] = copy.deepcopy(value)
    return out


def valid_callsign(call: str) -> bool:
    return bool(CALLSIGN_RE.match(call.strip().upper()))


def valid_locator(loc: str) -> bool:
    return loc == "" or bool(LOCATOR_RE.match(loc.strip()))


class Config:
    """Loaded ZeroLink settings with dotted-path get/set helpers."""

    def __init__(self, data: dict | None = None, path: Path | None = None):
        self.path = path or paths.config_file()
        self.data = deep_merge(DEFAULTS, data or {})

    @classmethod
    def load(cls, path: Path | None = None) -> "Config":
        path = path or paths.config_file()
        data: dict = {}
        if path.is_file():
            try:
                data = json.loads(path.read_text())
            except (OSError, ValueError):
                # Keep the broken file for inspection; start from defaults.
                path.rename(path.with_suffix(".json.bad"))
                data = {}
        return cls(data, path)

    def save(self) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.path.with_suffix(".json.tmp")
        tmp.write_text(json.dumps(self.data, indent=2) + "\n")
        os.replace(tmp, self.path)

    def get(self, dotted: str, default: Any = None) -> Any:
        node: Any = self.data
        for part in dotted.split("."):
            if not isinstance(node, dict) or part not in node:
                return default
            node = node[part]
        return node

    def set(self, dotted: str, value: Any) -> None:
        parts = dotted.split(".")
        node = self.data
        for part in parts[:-1]:
            node = node.setdefault(part, {})
        node[parts[-1]] = value

    @property
    def callsign(self) -> str:
        return str(self.get("station.callsign", "")).strip().upper()

    def problems(self) -> list[str]:
        """Human-readable list of settings that block normal operation."""
        out = []
        if not self.callsign:
            out.append("Callsign not set")
        elif not valid_callsign(self.callsign):
            out.append(f"Callsign '{self.callsign}' looks invalid")
        if not valid_locator(str(self.get("station.locator", ""))):
            out.append("Grid locator looks invalid")
        if self.get("ptt.method") not in PTT_METHODS:
            out.append(f"Unknown PTT method {self.get('ptt.method')!r}")
        if self.get("ptt.method") == "rigctld" and not self.get("rig.enabled"):
            out.append("PTT is rigctld but rig control is disabled")
        return out
