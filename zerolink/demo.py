"""A throwaway sandbox with sample settings and mail, for trying the UI
on a desktop or for screenshots, without touching real Pat data."""

from __future__ import annotations

import os
import tempfile
from pathlib import Path

SAMPLES = [
    ("in", "DEMO00000001", "W1AW", "Welcome to Winlink", "2026/12/07 18:02",
     "This is a sample message shown in ZeroLink's demo mode.\n\n"
     "Real mail arrives when you connect to a gateway with ARDOP, Mercury "
     "or AX.25 packet.\n\n73!"),
    ("in", "DEMO00000002", "SERVICE", "Daily propagation report", "2026/12/08 06:00",
     "SFI 142  A 8  K 2\n40m: good day/night\n20m: good day\n80m: fair night"),
    ("out", "DEMO00000003", "N0CALL", "Checking in from the field", "2026/12/08 09:41",
     "Net control,\n\nN0CALL checking in via the CardputerZero.\nAll well."),
]


def make_b2f(mid: str, sender: str, to: str, subject: str, date: str, body: str) -> bytes:
    body_bytes = body.replace("\n", "\r\n").encode("latin-1") + b"\r\n"
    headers = [
        f"Mid: {mid}", f"Body: {len(body_bytes)}",
        "Content-Transfer-Encoding: 8bit",
        "Content-Type: text/plain; charset=ISO-8859-1",
        f"Date: {date}", f"From: {sender}", f"Mbo: {sender}",
        f"Subject: {subject}", f"To: {to}", "Type: Private",
    ]
    return ("\r\n".join(headers) + "\r\n\r\n").encode("latin-1") + body_bytes


def setup_sandbox(callsign: str = "N0CALL") -> Path:
    root = Path(tempfile.mkdtemp(prefix="zerolink-demo-"))
    os.environ["XDG_CONFIG_HOME"] = str(root / "config")
    os.environ["XDG_STATE_HOME"] = str(root / "state")
    os.environ["XDG_DATA_HOME"] = str(root / "data")
    mbox = root / "data" / "pat" / "mailbox" / callsign
    for folder, mid, sender, subject, date, body in SAMPLES:
        d = mbox / folder
        d.mkdir(parents=True, exist_ok=True)
        to = "W1AW" if folder == "out" else callsign
        (d / f"{mid}.b2f").write_bytes(make_b2f(mid, sender, to, subject, date, body))
    cfg_dir = root / "config" / "zerolink"
    cfg_dir.mkdir(parents=True, exist_ok=True)
    (cfg_dir / "config.json").write_text(
        '{"station": {"callsign": "%s", "locator": "FN31pr"}}\n' % callsign)
    return root
