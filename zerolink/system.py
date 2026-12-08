"""Small OS helpers: binaries, devices, TCP checks and streaming subprocesses."""

from __future__ import annotations

import glob
import os
import re
import shutil
import socket
import subprocess
import threading
from dataclasses import dataclass
from pathlib import Path


def which(name: str) -> str | None:
    found = shutil.which(name)
    if found:
        return found
    # Helper scripts install source builds here; it may be missing from PATH
    # when ZeroLink is started from a minimal session.
    for d in ("/usr/local/bin", "/usr/bin", "/opt/zerolink/bin"):
        p = Path(d) / name
        if p.is_file() and os.access(p, os.X_OK):
            return str(p)
    return None


def run(argv: list[str], timeout: float = 10) -> tuple[int, str]:
    """Run a command, returning (exit code, combined output)."""
    try:
        p = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL, timeout=timeout, text=True,
                           errors="replace")
        return p.returncode, p.stdout
    except FileNotFoundError:
        return 127, f"{argv[0]}: not found"
    except subprocess.TimeoutExpired as e:
        out = e.stdout if isinstance(e.stdout, str) else ""
        return 124, out or "timed out"


def tool_version(name: str) -> str | None:
    """Best-effort version string for an installed tool, None if missing."""
    path = which(name)
    if not path:
        return None
    probes = {
        "pat": ([path, "version"], r"v?(\d+\.\d+\.\d+)"),
        "ardopcf": ([path, "-h"], r"Version\s+([\d.]+)"),
        "mercury": ([path, "-V"], r"v?(\d+\.\d+\.\d+)"),
        "direwolf": ([path, "-u"], r"version\s+([\d.A-Za-z-]+)"),
        "rigctld": ([path, "--version"], r"Hamlib\s+([\d.~A-Za-z-]+)"),
    }
    argv, pattern = probes.get(name, ([path, "--version"], r"(\d+(?:\.\d+)+)"))
    _, out = run(argv, timeout=5)
    m = re.search(pattern, out, re.IGNORECASE)
    return m.group(1) if m else "installed"


@dataclass
class AudioDevice:
    card: int
    device: int
    name: str

    @property
    def alsa(self) -> str:
        return f"plughw:{self.card},{self.device}"

    def __str__(self) -> str:
        return f"{self.alsa}  {self.name}"


_CARD_RE = re.compile(r"^card (\d+): [^\[]*\[([^\]]*)\], device (\d+): [^\[]*\[([^\]]*)\]")


def parse_aplay_list(text: str) -> list[AudioDevice]:
    out = []
    for line in text.splitlines():
        m = _CARD_RE.match(line)
        if m:
            out.append(AudioDevice(int(m.group(1)), int(m.group(3)),
                                   f"{m.group(2)} / {m.group(4)}"))
    return out


def capture_devices() -> list[AudioDevice]:
    rc, out = run(["arecord", "-l"])
    return parse_aplay_list(out) if rc == 0 else []


def playback_devices() -> list[AudioDevice]:
    rc, out = run(["aplay", "-l"])
    return parse_aplay_list(out) if rc == 0 else []


def serial_ports() -> list[str]:
    ports = sorted(glob.glob("/dev/serial/by-id/*"))
    ports += sorted(glob.glob("/dev/ttyUSB*") + glob.glob("/dev/ttyACM*"))
    return ports


def hidraw_devices() -> list[str]:
    return sorted(glob.glob("/dev/hidraw*"))


def port_open(port: int, host: str = "127.0.0.1", timeout: float = 0.3) -> bool:
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


class StreamingProcess:
    """Run a child process and collect its output without blocking the UI.

    Output is read in raw chunks (not lines) so prompts that do not end in a
    newline, such as Pat's "Answer [c(ontinue), a(bort)]:", are visible.
    """

    def __init__(self, argv: list[str], env: dict | None = None,
                 log_path: Path | None = None, max_lines: int = 2000):
        self.argv = argv
        self.lines: list[str] = []
        self.partial = ""
        self.max_lines = max_lines
        self._lock = threading.Lock()
        self._log = open(log_path, "a", encoding="utf-8") if log_path else None
        self.proc = subprocess.Popen(
            argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, env=env, start_new_session=True)
        self._thread = threading.Thread(target=self._reader, daemon=True)
        self._thread.start()

    def _reader(self) -> None:
        assert self.proc.stdout is not None
        fd = self.proc.stdout.fileno()
        while True:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                break
            if not chunk:
                break
            self._feed(chunk.decode("utf-8", errors="replace"))
        with self._lock:
            if self.partial:
                self.lines.append(self.partial)
                self.partial = ""

    def _feed(self, text: str) -> None:
        text = text.replace("\r\n", "\n").replace("\r", "\n")
        if self._log:
            self._log.write(text)
            self._log.flush()
        with self._lock:
            parts = (self.partial + text).split("\n")
            self.partial = parts.pop()
            self.lines.extend(parts)
            if len(self.lines) > self.max_lines:
                del self.lines[: len(self.lines) - self.max_lines]

    def snapshot(self) -> tuple[list[str], str]:
        with self._lock:
            return list(self.lines), self.partial

    def send(self, text: str) -> None:
        if self.proc.stdin and self.running:
            try:
                self.proc.stdin.write(text.encode())
                self.proc.stdin.flush()
            except (BrokenPipeError, OSError):
                pass
            # Echo what we typed so the transcript reads naturally.
            self._feed(text if text.endswith("\n") else text + "\n")

    @property
    def running(self) -> bool:
        return self.proc.poll() is None

    @property
    def returncode(self) -> int | None:
        return self.proc.poll()

    def interrupt(self) -> None:
        """Ask the child to stop (Ctrl-C equivalent), as Pat expects."""
        if self.running:
            try:
                os.killpg(self.proc.pid, 2)
            except (ProcessLookupError, PermissionError):
                pass

    def kill(self) -> None:
        if self.running:
            try:
                os.killpg(self.proc.pid, 9)
            except (ProcessLookupError, PermissionError):
                pass

    def close(self) -> None:
        if self._log:
            self._log.close()
            self._log = None
