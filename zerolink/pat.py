"""Integration with Pat, the Winlink client for Linux (https://getpat.io).

ZeroLink does not reimplement Winlink: Pat does the B2F protocol, CMS login
and message storage. ZeroLink
  * keeps Pat's config.json in step with ZeroLink's settings,
  * posts messages with `pat compose` (body on stdin),
  * runs `pat connect <url>` and shows its output,
  * lists gateways with `pat rmslist`.

Tested against Pat v1.1.0. Mercury is reached through Pat's VARA HF
transport, because Mercury speaks the VARA TCP TNC protocol.
"""

from __future__ import annotations

import json
import os
import re
import subprocess
from dataclasses import dataclass
from pathlib import Path
from urllib.parse import parse_qsl, urlencode, urlsplit

from . import paths, system
from .config import Config

RIG_NAME = "zerolink"

# ZeroLink transport -> (Pat URL scheme, `pat rmslist -m` mode filter)
TRANSPORTS = {
    "ardop": ("ardop", "ardop"),
    "mercury": ("varahf", "mercury"),
    "ax25": ("ax25+agwpe", "packet"),
    "telnet": ("telnet", None),
}

TRANSPORT_TITLES = {
    "ardop": "ARDOP (HF)",
    "mercury": "Mercury (HF)",
    "ax25": "AX.25 packet (VHF/UHF)",
    "telnet": "Telnet (internet)",
}

# Which modem service a transport needs running.
TRANSPORT_SERVICE = {"ardop": "ardop", "mercury": "mercury", "ax25": "ax25", "telnet": None}

# Pat asks this on stdin when it cannot confirm the Winlink account exists.
ACCOUNT_PROMPT_RE = re.compile(r"Answer \[(.+?)\]:\s*$")


def pat_binary() -> str | None:
    return system.which("pat")


# --------------------------------------------------------------------------
# Pat config.json
# --------------------------------------------------------------------------

def load_pat_config(path: Path | None = None) -> dict:
    path = path or paths.pat_config_file()
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return {}


def save_pat_config(data: dict, path: Path | None = None) -> None:
    path = path or paths.pat_config_file()
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(data, indent=2) + "\n")
    os.chmod(tmp, 0o600)  # holds the Winlink password
    os.replace(tmp, path)


def ensure_pat_config(path: Path | None = None) -> dict:
    """Load Pat's config, asking Pat to write its defaults first if missing."""
    path = path or paths.pat_config_file()
    if not path.is_file() and pat_binary():
        # Any Pat command writes a default config on first run.
        system.run([pat_binary(), "--config", str(path), "version"], timeout=10)
    return load_pat_config(path)


def apply_settings(pat_cfg: dict, cfg: Config) -> dict:
    """Return Pat config updated from ZeroLink settings (other keys untouched)."""
    out = json.loads(json.dumps(pat_cfg))  # deep copy
    out["mycall"] = cfg.callsign
    out["locator"] = str(cfg.get("station.locator", "")).upper()

    rig_on = bool(cfg.get("rig.enabled"))
    rigs = out.get("hamlib_rigs") or {}
    if rig_on:
        rigs[RIG_NAME] = {"address": f"localhost:{cfg.get('rig.port')}", "network": "tcp"}
    else:
        rigs.pop(RIG_NAME, None)
    out["hamlib_rigs"] = rigs
    rig = RIG_NAME if rig_on else ""
    pat_keys_ptt = cfg.get("ptt.method") == "rigctld" and rig_on

    ardop = out.setdefault("ardop", {})
    ardop["addr"] = f"localhost:{cfg.get('ardop.port')}"
    bw = ardop.setdefault("arq_bandwidth", {"Forced": False, "Max": 500})
    bw["Max"] = int(cfg.get("ardop.bandwidth"))
    ardop["rig"] = rig
    # ardopcf has no CAT PTT of its own here; Pat keys the rig through rigctld.
    ardop["ptt_ctrl"] = pat_keys_ptt

    vara = out.setdefault("varahf", {})
    vara["addr"] = f"localhost:{cfg.get('mercury.port')}"
    vara["bandwidth"] = int(cfg.get("mercury.bandwidth"))
    vara["rig"] = rig
    vara["ptt_ctrl"] = False  # Mercury keys PTT itself (see mercury.ini)

    ax25 = out.setdefault("ax25", {})
    ax25["engine"] = "agwpe"
    ax25["rig"] = rig
    agw = out.setdefault("agwpe", {})
    agw["addr"] = f"localhost:{cfg.get('ax25.agw_port')}"
    agw.setdefault("radio_port", 0)
    return out


def sync_config(cfg: Config) -> None:
    save_pat_config(apply_settings(ensure_pat_config(), cfg))


def get_password() -> str:
    return str(load_pat_config().get("secure_login_password", ""))


def set_password(password: str) -> None:
    data = ensure_pat_config()
    data["secure_login_password"] = password
    save_pat_config(data)


# --------------------------------------------------------------------------
# Connect URLs and gateway lists
# --------------------------------------------------------------------------

def connect_url(transport: str, target: str, cfg: Config,
                freq: str = "", bandwidth: int | None = None) -> str:
    """Build a `pat connect` URL for a ZeroLink transport."""
    if transport == "telnet":
        return "telnet"  # Pat's built-in alias for the CMS over the internet
    scheme = TRANSPORTS[transport][0]
    params = {}
    if transport == "ardop":
        params["bw"] = f"{bandwidth or cfg.get('ardop.bandwidth')}MAX"
    elif transport == "mercury":
        params["bw"] = str(bandwidth or cfg.get("mercury.bandwidth"))
    if freq and cfg.get("rig.enabled"):
        params["freq"] = freq
    url = f"{scheme}:///{target.strip().upper()}"
    if params:
        url += "?" + urlencode(params)
    return url


def url_freq(url: str) -> str:
    for k, v in parse_qsl(urlsplit(url).query):
        if k == "freq":
            return v
    return ""


@dataclass
class Gateway:
    callsign: str
    grid: str
    distance: str
    mode: str
    dial: str
    url: str

    def label(self, width: int = 40) -> str:
        text = f"{self.callsign:<10}{self.dial:>9} {self.distance:>5} {self.mode}"
        return text[:width]


_RMS_RE = re.compile(
    r"^(?P<call>\S+)\s+\[(?P<grid>[^\]]*)\]\s+(?P<dist>\d+)\s+(?P<az>\d+)\s+"
    r"(?P<mode>.+?)\s+(?P<dial>[\d.]+)\s+MHz\s+(?P<center>[\d.]+)\s+MHz\s+"
    r"(?P<qual>\S+)\s+(?P<url>\S+://\S*)\s*$")


def _mhz_to_khz(dotted: str) -> str:
    # Pat prints 7.050.30 MHz meaning 7050.30 kHz.
    parts = dotted.split(".")
    if len(parts) == 3:
        return f"{int(parts[0]) * 1000 + int(parts[1])}.{parts[2].rstrip('0') or '0'}"
    return dotted


def parse_rmslist(text: str) -> list[Gateway]:
    out = []
    for line in text.splitlines():
        m = _RMS_RE.match(line.strip())
        if m:
            out.append(Gateway(m["call"], m["grid"], m["dist"], m["mode"].strip(),
                               _mhz_to_khz(m["dial"]), m["url"]))
            continue
        tokens = line.split()
        if len(tokens) >= 2 and "://" in tokens[-1] and tokens[0] != "callsign":
            out.append(Gateway(tokens[0], "", "", "", url_freq(tokens[-1]), tokens[-1]))
    return out


def rmslist(transport: str, cfg: Config, band: str = "", force: bool = False,
            timeout: float = 60) -> tuple[list[Gateway], str]:
    """Return (gateways, raw output). Pat caches the list after one download."""
    binary = pat_binary()
    mode = TRANSPORTS.get(transport, (None, None))[1]
    if not binary or not mode:
        return [], "pat not installed" if not binary else "no gateway list for telnet"
    argv = [binary, "rmslist", "-m", mode]
    if band:
        argv += ["-b", band]
    if cfg.get("station.locator"):
        argv.append("-s")
    if force:
        argv.append("-d")
    _, text = system.run(argv, timeout=timeout)
    return parse_rmslist(text), text


# --------------------------------------------------------------------------
# Messages
# --------------------------------------------------------------------------

def split_addresses(text: str) -> list[str]:
    return [a for a in re.split(r"[\s,;]+", text.strip()) if a]


def compose(to: list[str], subject: str, body: str, cc: list[str] | None = None,
            attachments: list[str] | None = None, p2p_only: bool = False) -> tuple[bool, str]:
    """Post a message to Pat's outbox. It is sent on the next connect."""
    binary = pat_binary()
    if not binary:
        return False, "pat is not installed"
    if not to:
        return False, "No recipient"
    argv = [binary, "compose", "--subject", subject or "(no subject)"]
    for c in cc or []:
        argv += ["--cc", c]
    for a in attachments or []:
        argv += ["--attachment", a]
    if p2p_only:
        argv.append("--p2p-only")
    argv += to
    try:
        p = subprocess.run(argv, input=body if body.endswith("\n") else body + "\n",
                           text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=30)
    except subprocess.TimeoutExpired:
        return False, "pat compose timed out"
    ok = p.returncode == 0
    msg = p.stdout.strip().splitlines()[-1] if p.stdout.strip() else ""
    return ok, msg or ("Message posted" if ok else f"pat exited {p.returncode}")


def connect_argv(url: str, ignore_busy: bool = False, send_only: bool = False) -> list[str]:
    argv = [pat_binary() or "pat"]
    if ignore_busy:
        argv.append("--ignore-busy")
    if send_only:
        argv.append("--send-only")
    return argv + ["connect", url]
