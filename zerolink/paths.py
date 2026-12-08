"""Filesystem locations used by ZeroLink (XDG base directory layout)."""

from __future__ import annotations

import os
from pathlib import Path


def _xdg(var: str, default: str) -> Path:
    value = os.environ.get(var)
    if value:
        return Path(value)
    return Path.home() / default


def config_dir() -> Path:
    return _xdg("XDG_CONFIG_HOME", ".config") / "zerolink"


def state_dir() -> Path:
    return _xdg("XDG_STATE_HOME", ".local/state") / "zerolink"


def config_file() -> Path:
    return config_dir() / "config.json"


def log_dir() -> Path:
    return state_dir() / "logs"


def run_dir() -> Path:
    return state_dir() / "run"


def pat_config_file() -> Path:
    override = os.environ.get("ZEROLINK_PAT_CONFIG")
    if override:
        return Path(override)
    return _xdg("XDG_CONFIG_HOME", ".config") / "pat" / "config.json"


def pat_mailbox_root() -> Path:
    override = os.environ.get("ZEROLINK_PAT_MBOX")
    if override:
        return Path(override)
    return _xdg("XDG_DATA_HOME", ".local/share") / "pat" / "mailbox"


def scripts_dir() -> Path:
    """Locate the helper install scripts.

    Order: $ZEROLINK_SCRIPTS, the source checkout (../scripts next to this
    package), then the system install location.
    """
    override = os.environ.get("ZEROLINK_SCRIPTS")
    candidates = []
    if override:
        candidates.append(Path(override))
    candidates.append(Path(__file__).resolve().parent.parent / "scripts")
    candidates.append(Path("/opt/zerolink/scripts"))
    candidates.append(Path("/usr/share/zerolink/scripts"))
    for c in candidates:
        if (c / "lib" / "common.sh").is_file():
            return c
    return candidates[0]


def ensure_dirs() -> None:
    for d in (config_dir(), log_dir(), run_dir()):
        d.mkdir(parents=True, exist_ok=True)
