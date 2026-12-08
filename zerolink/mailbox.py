"""Read Pat's on-disk mailbox (Winlink B2F message files).

Pat keeps messages at ~/.local/share/pat/mailbox/<CALL>/{in,out,sent,archive}
as <MID>.b2f files: RFC-822-like headers (CRLF line endings), a blank line,
then `Body:` bytes of text followed by each `File:` attachment's bytes.
"""

from __future__ import annotations

import os
import re
import shutil
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path

from . import paths

FOLDERS = ("in", "out", "sent", "archive")
FOLDER_TITLES = {"in": "Inbox", "out": "Outbox", "sent": "Sent", "archive": "Archive"}


@dataclass
class Attachment:
    name: str
    size: int
    data: bytes = b""


@dataclass
class Message:
    path: Path
    headers: list[tuple[str, str]] = field(default_factory=list)
    body: str = ""
    attachments: list[Attachment] = field(default_factory=list)

    def header(self, name: str, default: str = "") -> str:
        for k, v in self.headers:
            if k.lower() == name.lower():
                return v
        return default

    def header_all(self, name: str) -> list[str]:
        return [v for k, v in self.headers if k.lower() == name.lower()]

    @property
    def mid(self) -> str:
        return self.header("Mid", self.path.stem)

    @property
    def subject(self) -> str:
        return self.header("Subject", "(no subject)")

    @property
    def sender(self) -> str:
        return strip_smtp(self.header("From"))

    @property
    def to(self) -> list[str]:
        return [strip_smtp(v) for v in self.header_all("To")]

    @property
    def cc(self) -> list[str]:
        return [strip_smtp(v) for v in self.header_all("Cc")]

    @property
    def date(self) -> datetime | None:
        raw = self.header("Date")
        for fmt in ("%Y/%m/%d %H:%M", "%Y/%m/%d %H:%M:%S"):
            try:
                return datetime.strptime(raw, fmt)
            except ValueError:
                pass
        return None

    @property
    def date_short(self) -> str:
        d = self.date
        return d.strftime("%m/%d %H:%M") if d else "--/-- --:--"


def strip_smtp(addr: str) -> str:
    addr = addr.strip()
    return addr[5:] if addr.upper().startswith("SMTP:") else addr


_CHARSET_RE = re.compile(r"charset=\"?([A-Za-z0-9_\-]+)", re.IGNORECASE)


def _decode(data: bytes, content_type: str) -> str:
    m = _CHARSET_RE.search(content_type or "")
    for enc in ([m.group(1)] if m else []) + ["utf-8", "latin-1"]:
        try:
            return data.decode(enc)
        except (LookupError, UnicodeDecodeError):
            continue
    return data.decode("latin-1", errors="replace")


def parse_b2f(raw: bytes, path: Path | None = None) -> Message:
    """Parse the bytes of a B2F message file."""
    sep = raw.find(b"\r\n\r\n")
    sep_len = 4
    if sep < 0:  # tolerate LF-only files written by hand
        sep = raw.find(b"\n\n")
        sep_len = 2
    if sep < 0:
        head, rest = raw, b""
    else:
        head, rest = raw[:sep], raw[sep + sep_len:]

    headers: list[tuple[str, str]] = []
    for line in head.decode("latin-1").splitlines():
        if not line.strip():
            continue
        if line[0] in " \t" and headers:  # folded header continuation
            k, v = headers[-1]
            headers[-1] = (k, v + " " + line.strip())
            continue
        if ":" in line:
            k, v = line.split(":", 1)
            headers.append((k.strip(), v.strip()))

    msg = Message(path=path or Path("unknown.b2f"), headers=headers)
    try:
        body_len = int(msg.header("Body", str(len(rest))))
    except ValueError:
        body_len = len(rest)
    body_bytes = rest[:body_len]
    msg.body = _decode(body_bytes, msg.header("Content-Type")).replace("\r\n", "\n")

    pos = body_len
    for spec in msg.header_all("File"):
        parts = spec.split(" ", 1)
        try:
            size = int(parts[0])
        except ValueError:
            continue
        name = parts[1] if len(parts) > 1 else "attachment"
        if rest[pos:pos + 2] == b"\r\n":
            pos += 2
        msg.attachments.append(Attachment(name=name, size=size, data=rest[pos:pos + size]))
        pos += size
    return msg


def read_message(path: Path) -> Message:
    return parse_b2f(path.read_bytes(), path)


class Mailbox:
    """A callsign's Pat mailbox."""

    def __init__(self, callsign: str, root: Path | None = None):
        self.callsign = callsign.upper()
        self.root = (root or paths.pat_mailbox_root()) / self.callsign

    def folder_path(self, folder: str) -> Path:
        return self.root / folder

    def count(self, folder: str) -> int:
        p = self.folder_path(folder)
        if not p.is_dir():
            return 0
        return sum(1 for f in p.iterdir() if f.suffix == ".b2f")

    def list(self, folder: str) -> list[Message]:
        p = self.folder_path(folder)
        if not p.is_dir():
            return []
        msgs = []
        for f in p.iterdir():
            if f.suffix != ".b2f":
                continue
            try:
                msgs.append(read_message(f))
            except OSError:
                continue
        msgs.sort(key=lambda m: (m.date or datetime.min, m.mid), reverse=True)
        return msgs

    def move(self, msg: Message, folder: str) -> Path:
        dest_dir = self.folder_path(folder)
        dest_dir.mkdir(parents=True, exist_ok=True)
        dest = dest_dir / msg.path.name
        shutil.move(str(msg.path), dest)
        msg.path = dest
        return dest

    def delete(self, msg: Message) -> None:
        os.remove(msg.path)


def quote_body(msg: Message) -> str:
    """Body text for a reply, quoting the original message."""
    when = msg.header("Date")
    lines = [f"On {when}, {msg.sender} wrote:"]
    lines += ["> " + line for line in msg.body.splitlines()]
    return "\n\n" + "\n".join(lines) + "\n"
