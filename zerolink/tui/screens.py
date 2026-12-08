"""ZeroLink's screens: home, mailbox, compose, connect, modems, setup, settings."""

from __future__ import annotations

import curses
import time
from pathlib import Path

from .. import installer, mailbox, modems, pat, system
from ..config import PTT_HELP, PTT_METHODS, Config, valid_callsign, valid_locator
from .ui import (BACK_KEYS, C_BAD, C_DIM, C_OK, C_WARN, App, Editor, Field,
                 FormScreen, MenuItem, MenuScreen, TextScreen, attr, put)

STATUS_COLOR = {"ready": C_OK, "starting": C_WARN, "stopped": C_DIM, "not installed": C_BAD}


class ZeroLink:
    """Shared state handed to every screen."""

    def __init__(self, app: App, cfg: Config):
        self.app = app
        self.cfg = cfg
        self.services = modems.ServiceManager(cfg)

    def mailbox(self) -> mailbox.Mailbox:
        return mailbox.Mailbox(self.cfg.callsign or "NOCALL")

    def save(self) -> None:
        """Persist settings and push them to Pat and the modem configs."""
        self.cfg.save()
        modems.write_generated_configs(self.cfg)
        if pat.pat_binary() and self.cfg.callsign:
            try:
                pat.sync_config(self.cfg)
            except OSError as e:
                self.app.notify(f"Pat config not updated: {e}")

    def active_modem(self) -> str:
        for name in modems.AUDIO_MODEMS:
            if self.services.running(name):
                return name
        return ""

    def header(self) -> str:
        call = self.cfg.callsign or "NOCALL"
        m = self.active_modem()
        return f"{call} {m.upper()}" if m else call


# --------------------------------------------------------------------------
# Home
# --------------------------------------------------------------------------

class HomeScreen(MenuScreen):
    hint = "Enter/1-9:open  q:quit"

    def __init__(self, zl: ZeroLink):
        super().__init__(zl.app, "ZeroLink")
        self.zl = zl
        mb = zl.mailbox
        self.items = [
            MenuItem("Inbox", lambda: self.app.push(FolderScreen(zl, "in")),
                     lambda: str(mb().count("in"))),
            MenuItem("Outbox", lambda: self.app.push(FolderScreen(zl, "out")),
                     lambda: str(mb().count("out"))),
            MenuItem("Compose", lambda: self.app.push(ComposeScreen(zl))),
            MenuItem("Connect (send/receive)", lambda: self.app.push(ConnectScreen(zl))),
            MenuItem("Modems", lambda: self.app.push(ModemsScreen(zl)),
                     lambda: zl.active_modem() or "off"),
            MenuItem("Sent & archive", self.folders),
            MenuItem("Settings", lambda: self.app.push(SettingsScreen(zl))),
            MenuItem("Setup & install", lambda: self.app.push(SetupScreen(zl))),
            MenuItem("Quit", self.app.quit),
        ]

    def folders(self) -> None:
        choice = self.app.choose("Folder", ["Sent", "Archive"])
        if choice is not None:
            self.app.push(FolderScreen(self.zl, ("sent", "archive")[choice]))

    def handle(self, key: int) -> None:
        if key in (ord("q"), ord("`"), 27):
            self.app.quit()
        else:
            super().handle(key)


# --------------------------------------------------------------------------
# Mailbox
# --------------------------------------------------------------------------

class FolderScreen(MenuScreen):
    hint = "Enter:read d:del a:archive `:back"

    def __init__(self, zl: ZeroLink, folder: str):
        super().__init__(zl.app, mailbox.FOLDER_TITLES[folder])
        self.zl = zl
        self.folder = folder
        self.numbered = False
        self.messages: list[mailbox.Message] = []

    def on_show(self) -> None:
        self.reload()

    def reload(self) -> None:
        self.messages = self.zl.mailbox().list(self.folder)
        outgoing = self.folder in ("out", "sent")
        self.items = []
        for m in self.messages:
            who = ",".join(m.to) if outgoing else m.sender
            self.items.append(MenuItem(
                f"{who[:10]:<10} {m.subject}",
                lambda m=m: self.app.push(MessageScreen(self.zl, m, self.folder)),
                lambda m=m: m.date_short[:5]))

    def title_right(self) -> str:
        return f"{len(self.messages)} msg"

    def draw(self, win, h: int, w: int) -> None:
        if not self.messages:
            put(win, 1, 1, "No messages.", attr(C_DIM))
            if self.folder == "in":
                put(win, 2, 1, "Use Connect to fetch mail.", attr(C_DIM))
            return
        super().draw(win, h, w)

    def handle(self, key: int) -> None:
        if self.messages and key in (ord("d"), ord("a")):
            msg = self.messages[self.sel]
            if key == ord("d"):
                if self.app.confirm(f"Delete '{msg.subject}'?"):
                    self.zl.mailbox().delete(msg)
                    self.app.notify("Deleted")
            elif self.folder != "archive":
                self.zl.mailbox().move(msg, "archive")
                self.app.notify("Archived")
            self.reload()
        else:
            super().handle(key)


class MessageScreen(TextScreen):
    hint = "r:reply f:fwd a:arch s:save `:back"

    def __init__(self, zl: ZeroLink, msg: mailbox.Message, folder: str):
        super().__init__(zl.app, msg.subject[:30])
        self.zl = zl
        self.msg = msg
        self.folder = folder
        self._text = self.render()

    def render(self) -> str:
        m = self.msg
        lines = [f"From: {m.sender}", f"To: {', '.join(m.to)}"]
        if m.cc:
            lines.append(f"Cc: {', '.join(m.cc)}")
        lines += [f"Date: {m.header('Date')}", f"Subj: {m.subject}", "-" * 20, m.body.rstrip()]
        if m.attachments:
            lines += ["", "Attachments:"]
            lines += [f"  {a.name} ({a.size} B)" for a in m.attachments]
        return "\n".join(lines)

    def handle(self, key: int) -> None:
        m = self.msg
        if key == ord("r"):
            subj = m.subject if m.subject.lower().startswith("re:") else f"Re: {m.subject}"
            self.app.push(ComposeScreen(self.zl, to=m.sender, subject=subj,
                                        body=mailbox.quote_body(m)))
        elif key == ord("f"):
            subj = f"Fwd: {m.subject}"
            body = "\n\n---- Forwarded message ----\n" + self.render() + "\n"
            self.app.push(ComposeScreen(self.zl, subject=subj, body=body))
        elif key == ord("a") and self.folder != "archive":
            self.zl.mailbox().move(m, "archive")
            self.app.notify("Archived")
            self.app.pop()
        elif key == ord("s") and m.attachments:
            dest = Path.home() / "zerolink-attachments" / m.mid
            dest.mkdir(parents=True, exist_ok=True)
            for a in m.attachments:
                (dest / Path(a.name).name).write_bytes(a.data)
            self.app.message(f"Saved {len(m.attachments)} file(s) to {dest}")
        else:
            super().handle(key)


# --------------------------------------------------------------------------
# Compose
# --------------------------------------------------------------------------

class ComposeScreen(FormScreen):
    title = "Compose"
    hint = "Enter:edit  p:post  `:back"

    def __init__(self, zl: ZeroLink, to: str = "", subject: str = "", body: str = ""):
        super().__init__(zl.app, "Compose")
        self.zl = zl
        self.to, self.cc, self.subject, self.body = to, "", subject, body
        self.p2p = False
        self.all_fields = [
            Field("To", lambda: self.to or "<required>", lambda: self._edit("to", "To (call or email)")),
            Field("Cc", lambda: self.cc, lambda: self._edit("cc", "Cc")),
            Field("Subj", lambda: self.subject, lambda: self._edit("subject", "Subject")),
            Field("Body", self._body_preview, self._edit_body),
            Field("P2P only", lambda: "yes" if self.p2p else "no", self._toggle_p2p),
            Field(">> Post to outbox", lambda: "", self.post),
        ]

    def _body_preview(self) -> str:
        first = self.body.strip().split("\n", 1)[0] if self.body.strip() else "<empty>"
        return f"{len(self.body)}ch {first}"

    def _edit(self, attr_name: str, label: str) -> None:
        val = self.app.prompt(label, getattr(self, attr_name))
        if val is not None:
            setattr(self, attr_name, val.strip())

    def _edit_body(self) -> None:
        text = Editor(self.app, "Message body", self.body).run()
        if text is not None:
            self.body = text

    def _toggle_p2p(self) -> None:
        self.p2p = not self.p2p

    def post(self) -> None:
        to = pat.split_addresses(self.to)
        if not to:
            self.app.message("Add at least one recipient.")
            return
        if not self.body.strip() and not self.app.confirm("Body is empty. Post anyway?"):
            return
        self.zl.save()  # make sure Pat posts as the current callsign
        ok, msg = pat.compose(to, self.subject, self.body, cc=pat.split_addresses(self.cc),
                              p2p_only=self.p2p)
        if ok:
            self.app.notify("Posted to outbox. Connect to send.")
            self.app.pop()
        else:
            self.app.message(msg, "Compose failed")

    def handle(self, key: int) -> None:
        if key == ord("p"):
            self.post()
        elif key in BACK_KEYS and (self.body or self.subject) and key != curses.KEY_LEFT:
            if self.app.confirm("Discard this message?"):
                self.app.pop()
        else:
            super().handle(key)


# --------------------------------------------------------------------------
# Connect
# --------------------------------------------------------------------------

TRANSPORT_ORDER = ("ardop", "mercury", "ax25", "telnet")


class ConnectScreen(FormScreen):
    hint = "Enter:edit c:connect `:back"

    def __init__(self, zl: ZeroLink):
        super().__init__(zl.app, "Connect")
        self.zl = zl
        cfg = zl.cfg
        last = cfg.get("ui.last_transport", "ardop")
        self.transport = last if last in TRANSPORT_ORDER else "ardop"
        self.target = cfg.get(f"ui.last_target_{self.transport}", "") or ""
        self.freq = ""
        self.send_only = False
        self.all_fields = [
            Field("Mode", lambda: pat.TRANSPORT_TITLES[self.transport], self.pick_transport),
            Field("Gateway", lambda: self.target or "<pick or type>", self.edit_target,
                  lambda: self.transport != "telnet"),
            Field("Find gateway", lambda: "(pat rmslist)", self.find_gateway,
                  lambda: self.transport != "telnet"),
            Field("Dial kHz", self._freq_label, self.edit_freq,
                  lambda: self.transport != "telnet"),
            Field("Favorites", lambda: f"{len(cfg.get('favorites') or [])} saved", self.favorites),
            Field("Send only", lambda: "yes" if self.send_only else "no", self.toggle_send_only),
            Field(">> Connect", lambda: "", self.connect),
        ]

    def _freq_label(self) -> str:
        if not self.freq:
            return "-"
        return self.freq + ("" if self.zl.cfg.get("rig.enabled") else " (tune radio)")

    def pick_transport(self) -> None:
        opts = [pat.TRANSPORT_TITLES[t] for t in TRANSPORT_ORDER]
        idx = self.app.choose("Mode", opts, TRANSPORT_ORDER.index(self.transport))
        if idx is not None and TRANSPORT_ORDER[idx] != self.transport:
            self.transport = TRANSPORT_ORDER[idx]
            self.target = self.zl.cfg.get(f"ui.last_target_{self.transport}", "") or ""
            self.freq = ""

    def edit_target(self) -> None:
        val = self.app.prompt("Gateway callsign", self.target, upper=True)
        if val is not None:
            self.target = val.strip().upper()

    def edit_freq(self) -> None:
        val = self.app.prompt("Dial frequency kHz", self.freq)
        if val is not None:
            self.freq = val.strip()

    def toggle_send_only(self) -> None:
        self.send_only = not self.send_only

    def find_gateway(self) -> None:
        if not pat.pat_binary():
            self.app.message("Pat is not installed. Use Setup & install.")
            return
        band = ""
        if self.transport in ("ardop", "mercury"):
            bands = ["any", "80m", "60m", "40m", "30m", "20m", "17m", "15m", "10m"]
            b = self.app.choose("Band", bands)
            if b is None:
                return
            band = "" if b == 0 else bands[b]
        self.app.notify("Fetching gateway list...", 30)
        self.app.draw()
        gws, raw = pat.rmslist(self.transport, self.zl.cfg, band=band)
        self.app.notify("")
        if not gws:
            self.app.message(raw.strip()[-300:] or "No gateways found.", "rmslist")
            return
        w = self.app.scr.getmaxyx()[1] - 4
        idx = self.app.choose(f"{len(gws)} gateways", [g.label(w) for g in gws])
        if idx is None:
            return
        g = gws[idx]
        self.target = g.callsign
        self.freq = pat.url_freq(g.url) or g.dial

    def favorites(self) -> None:
        favs = list(self.zl.cfg.get("favorites") or [])
        opts = [f"{f['name']}  {f['url']}" for f in favs] + ["+ Save current as favorite"]
        idx = self.app.choose("Favorites", opts)
        if idx is None:
            return
        if idx == len(favs):
            if self.transport != "telnet" and not self.target:
                self.app.message("Set a gateway first.")
                return
            name = self.app.prompt("Favorite name", self.target or "Telnet CMS")
            if not name:
                return
            favs.append({"name": name, "transport": self.transport, "target": self.target,
                         "freq": self.freq})
            self.zl.cfg.set("favorites", favs)
            self.zl.cfg.save()
            self.app.notify("Saved")
            return
        fav = favs[idx]
        action = self.app.choose(fav["name"], ["Use", "Delete"])
        if action == 0:
            self.transport = fav.get("transport", "ardop")
            self.target = fav.get("target", "")
            self.freq = fav.get("freq", "")
        elif action == 1:
            del favs[idx]
            self.zl.cfg.set("favorites", favs)
            self.zl.cfg.save()

    def connect(self) -> None:
        zl, cfg = self.zl, self.zl.cfg
        if not pat.pat_binary():
            self.app.message("Pat is not installed. Use Setup & install.")
            return
        problems = cfg.problems()
        if problems:
            self.app.message("Fix in Settings:\n" + "\n".join(problems))
            return
        if self.transport != "telnet" and not self.target:
            self.app.message("Choose a gateway first.")
            return
        cfg.set("ui.last_transport", self.transport)
        cfg.set(f"ui.last_target_{self.transport}", self.target)
        zl.save()
        url = pat.connect_url(self.transport, self.target, cfg, freq=self.freq)
        self.app.push(SessionScreen(zl, url, pat.TRANSPORT_SERVICE[self.transport],
                                    send_only=self.send_only))

    def handle(self, key: int) -> None:
        if key == ord("c"):
            self.connect()
        else:
            super().handle(key)


class SessionScreen(TextScreen):
    """Runs `pat connect` and shows its transcript live."""

    hint = "x:abort i:input `:back"

    def __init__(self, zl: ZeroLink, url: str, service: str | None, send_only: bool = False):
        super().__init__(zl.app, "Session", self._transcript, follow=True)
        self.zl = zl
        self.url = url
        self.service = service
        self.send_only = send_only
        self.proc: system.StreamingProcess | None = None
        self.preamble: list[str] = []
        self.started = False
        self.answered_prompt = ""

    def _transcript(self) -> str:
        lines = list(self.preamble)
        if self.proc:
            out, partial = self.proc.snapshot()
            lines += out
            if partial:
                lines.append(partial)
            rc = self.proc.returncode
            if rc is not None:
                lines.append(f"-- pat exited ({rc}) --" if rc else "-- session complete --")
        return "\n".join(lines)

    def title_right(self) -> str:
        if not self.proc:
            return "failed" if self.started and len(self.preamble) > 1 else "starting"
        return "live" if self.proc.running else "done"

    def on_show(self) -> None:
        if not self.started:
            self.started = True
            self.app.draw()
            self.start()

    def start(self) -> None:
        sm = self.zl.services
        if self.service:
            if not sm.installed(self.service):
                self.preamble.append(f"{modems.SERVICES[self.service].title} is not installed.")
                self.preamble.append("Install it from Setup & install.")
                return
            if not sm.ready(self.service):
                self.preamble.append(f"Starting {modems.SERVICES[self.service].title}...")
                self.app.draw()
                ok, msg = sm.start(self.service)
                if not ok or not sm.wait_ready(self.service, timeout=15):
                    self.preamble.append(f"Modem failed: {msg}")
                    self.preamble += sm.tail(self.service, 8)
                    return
                self.preamble.append("Modem ready.")
        self.preamble.append(f"$ pat connect {self.url}")
        log = modems.paths.log_dir() / "pat-session.log"
        argv = pat.connect_argv(self.url, send_only=self.send_only)
        self.proc = system.StreamingProcess(argv, log_path=log)

    def on_tick(self) -> None:
        if not self.proc or not self.proc.running:
            return
        _, partial = self.proc.snapshot()
        m = pat.ACCOUNT_PROMPT_RE.search(partial)
        if m and partial != self.answered_prompt:
            self.answered_prompt = partial
            out, _ = self.proc.snapshot()
            context = "\n".join(out[-4:])
            if "account" in context.lower():
                yes = self.app.confirm(
                    "Pat could not confirm your Winlink account. Continuing starts "
                    "an over-the-air account activation and a new password will be "
                    "mailed to you. Continue?", "Winlink account")
            else:
                yes = self.app.confirm(f"{context}\n{partial}", "Pat asks")
            self.proc.send("c\n" if yes else "a\n")

    def handle(self, key: int) -> None:
        if key == ord("x") and self.proc and self.proc.running:
            self.proc.interrupt()
            self.app.notify("Aborting (sent Ctrl-C to pat)...")
        elif key == ord("i") and self.proc and self.proc.running:
            text = self.app.prompt("Send to pat")
            if text is not None:
                self.proc.send(text + "\n")
        elif key in BACK_KEYS:
            if self.proc and self.proc.running:
                if not self.app.confirm("Session still running. Abort it?"):
                    return
                self.proc.interrupt()
                for _ in range(30):
                    if not self.proc.running:
                        break
                    time.sleep(0.1)
                self.proc.kill()
            if self.proc:
                self.proc.close()
            self.app.pop()
        else:
            super().handle(key)


# --------------------------------------------------------------------------
# Modems
# --------------------------------------------------------------------------

class ModemsScreen(MenuScreen):
    hint = "Enter:actions `:back"

    def __init__(self, zl: ZeroLink):
        super().__init__(zl.app, "Modems")
        self.zl = zl
        sm = zl.services
        self.items = [
            MenuItem(modems.SERVICES[n].title, lambda n=n: self.actions(n),
                     lambda n=n: sm.status(n),
                     lambda n=n: attr(STATUS_COLOR.get(sm.status(n), C_DIM)))
            for n in ("ardop", "mercury", "ax25", "rig")
        ]

    def actions(self, name: str) -> None:
        sm = self.zl.services
        spec = modems.SERVICES[name]
        if not sm.installed(name):
            if self.app.confirm(f"{spec.title} is not installed. Install now?"):
                SetupScreen.install(self.zl, [spec.install_component])
            return
        running = sm.running(name)
        opts = (["Stop", "Restart"] if running else ["Start"]) + ["View log", "Show command"]
        idx = self.app.choose(spec.title, opts)
        if idx is None:
            return
        choice = opts[idx]
        if choice in ("Stop", "Restart"):
            self.app.notify(sm.stop(name))
        if choice in ("Start", "Restart"):
            self.zl.save()
            ok, msg = sm.start(name)
            self.app.notify(msg)
            if not ok:
                self.app.push(TextScreen(self.app, f"{name} log",
                                         lambda: "\n".join(sm.tail(name)), follow=True))
        elif choice == "View log":
            self.app.push(TextScreen(self.app, f"{name} log",
                                     lambda: "\n".join(sm.tail(name)) or "(empty)", follow=True))
        elif choice == "Show command":
            modems.write_generated_configs(self.zl.cfg)
            argv = modems.build_argv(name, self.zl.cfg)
            extra = ""
            if name == "mercury":
                extra = "\n\n" + modems.mercury_ini(self.zl.cfg)
            elif name == "ax25":
                extra = "\n\n" + modems.direwolf_conf(self.zl.cfg)
            self.app.push(TextScreen(self.app, "Command", " ".join(argv) + extra))


# --------------------------------------------------------------------------
# Setup / install
# --------------------------------------------------------------------------

class SetupScreen(MenuScreen):
    hint = "Enter:install/update `:back"

    def __init__(self, zl: ZeroLink):
        super().__init__(zl.app, "Setup & install")
        self.zl = zl
        self._versions: dict[str, str] = {}
        self.items = [MenuItem("Install everything", self.install_all)]
        for key, comp in installer.COMPONENTS.items():
            self.items.append(MenuItem(comp.title, lambda k=key: self.one(k),
                                       lambda k=key: self._state(k),
                                       lambda k=key: attr(self._color(k))))
        self.items.append(MenuItem("System check", self.doctor))

    def on_show(self) -> None:
        self._versions = {}
        for key in installer.COMPONENTS:
            v = installer.version(key)
            self._versions[key] = v or ""

    def _state(self, key: str) -> str:
        state = installer.installed(key)
        if state is None:
            return ""
        return (self._versions.get(key) or "ok") if state else "missing"

    def _color(self, key: str) -> int:
        state = installer.installed(key)
        return C_DIM if state is None else (C_OK if state else C_BAD)

    @staticmethod
    def install(zl: ZeroLink, components: list[str]) -> None:
        zl.services.stop_all()  # builds need RAM; modems must not hold files
        rc = zl.app.run_external(lambda: installer.run_in_terminal(components))
        zl.app.notify("Install finished" if rc == 0 else f"Install failed (exit {rc})")
        if rc == 0 and ("pat" in components or components == ["all"]):
            zl.save()

    def install_all(self) -> None:
        if self.app.confirm("Install Pat, Hamlib, Dire Wolf, ardopcf and Mercury? "
                            "Needs internet and sudo. Mercury takes a long time to build."):
            self.install(self.zl, ["all"])
            self.on_show()

    def one(self, key: str) -> None:
        comp = installer.COMPONENTS[key]
        verb = "Reinstall" if installer.installed(key) else "Install"
        if self.app.confirm(f"{verb} {comp.title}? {comp.note}."):
            self.install(self.zl, [key])
            self.on_show()

    def doctor(self) -> None:
        self.app.push(TextScreen(self.app, "System check", doctor_report(self.zl.cfg)))


def doctor_report(cfg: Config) -> str:
    lines = ["Tools:"]
    for key, comp in installer.COMPONENTS.items():
        if comp.binaries:
            v = installer.version(key)
            lines.append(f"  {comp.binaries[0]:<9} {v or 'MISSING'}")
    lines.append("")
    lines.append("Capture devices:")
    caps = system.capture_devices()
    lines += [f"  {d}" for d in caps] or ["  none found (arecord -l)"]
    lines.append("Serial ports:")
    lines += [f"  {p}" for p in system.serial_ports()] or ["  none"]
    lines.append("HID (CM108):")
    lines += [f"  {p}" for p in system.hidraw_devices()] or ["  none"]
    lines.append("")
    problems = cfg.problems()
    lines.append("Settings: " + ("OK" if not problems else ""))
    lines += [f"  ! {p}" for p in problems]
    pc = pat.load_pat_config()
    lines.append(f"Pat config: {'found' if pc else 'missing'}"
                 + (f", mycall={pc.get('mycall') or '-'}" if pc else ""))
    if pc and not pc.get("secure_login_password"):
        lines.append("  ! Winlink password not set")
    return "\n".join(lines)


# --------------------------------------------------------------------------
# Settings
# --------------------------------------------------------------------------

class SettingsScreen(FormScreen):
    hint = "Enter:edit `:back (auto-saves)"

    def __init__(self, zl: ZeroLink):
        super().__init__(zl.app, "Settings")
        self.zl = zl
        c = zl.cfg
        ptt = lambda *methods: (lambda: c.get("ptt.method") in methods)  # noqa: E731
        rig_on = lambda: bool(c.get("rig.enabled"))  # noqa: E731
        self.all_fields = [
            Field("Callsign", lambda: c.callsign or "<required>", self.edit_call),
            Field("Grid", lambda: c.get("station.locator") or "-", self.edit_grid),
            Field("Password", self._pw_label, self.edit_password),
            Field("Audio in", lambda: c.get("audio.capture"), lambda: self.pick_audio("capture")),
            Field("Audio out", lambda: c.get("audio.playback"), lambda: self.pick_audio("playback")),
            Field("PTT", lambda: c.get("ptt.method"), self.pick_ptt),
            Field("PTT dev", lambda: c.get("ptt.device"), self.pick_ptt_device,
                  ptt("rts", "dtr", "cm108")),
            Field("CM108 GPIO", lambda: str(c.get("ptt.cm108_gpio")),
                  lambda: self.edit_int("ptt.cm108_gpio", "CM108 GPIO pin (1-4)"), ptt("cm108")),
            Field("GPIO pin", lambda: str(c.get("ptt.gpio_pin")),
                  lambda: self.edit_int("ptt.gpio_pin", "BCM GPIO pin"), ptt("gpio")),
            Field("Rig ctl", lambda: "on" if rig_on() else "off", self.toggle_rig),
            Field("Rig model", lambda: str(c.get("rig.model")),
                  lambda: self.edit_int("rig.model", "Hamlib model (rigctl -l)"), rig_on),
            Field("Rig port", lambda: c.get("rig.device"), self.pick_rig_device, rig_on),
            Field("Rig baud", lambda: str(c.get("rig.baud") or "default"),
                  lambda: self.edit_int("rig.baud", "Baud (0=default)"), rig_on),
            Field("ARDOP bw", lambda: f"{c.get('ardop.bandwidth')} Hz",
                  lambda: self.pick_int("ardop.bandwidth", [200, 500, 1000, 2000])),
            Field("Mercury bw", lambda: f"{c.get('mercury.bandwidth')} Hz",
                  lambda: self.pick_int("mercury.bandwidth", [500, 2300])),
            Field("AX.25 baud", lambda: str(c.get("ax25.modem")),
                  lambda: self.pick_int("ax25.modem", [300, 1200, 9600])),
            Field("Stop on exit", lambda: "yes" if c.get("ui.stop_modems_on_exit") else "no",
                  self.toggle_stop),
            Field("Advanced", lambda: "ports, extra args", lambda: self.app.push(AdvancedScreen(zl))),
        ]

    def _pw_label(self) -> str:
        if not pat.pat_binary():
            return "(install Pat first)"
        return "set" if pat.get_password() else "<not set>"

    def changed(self) -> None:
        self.zl.save()
        self.app.notify("Saved")

    def edit_call(self) -> None:
        val = self.app.prompt("Callsign", self.zl.cfg.callsign, upper=True)
        if val is None:
            return
        val = val.strip().upper()
        if val and not valid_callsign(val):
            if not self.app.confirm(f"'{val}' does not look like a callsign. Use it anyway?"):
                return
        self.zl.cfg.set("station.callsign", val)
        self.changed()

    def edit_grid(self) -> None:
        val = self.app.prompt("Maidenhead grid (e.g. EM12ab)", self.zl.cfg.get("station.locator"))
        if val is None:
            return
        if not valid_locator(val.strip()):
            self.app.message("Grid must look like EM12 or EM12ab.")
            return
        self.zl.cfg.set("station.locator", val.strip())
        self.changed()

    def edit_password(self) -> None:
        if not pat.pat_binary():
            self.app.message("Install Pat first (Setup & install).")
            return
        val = self.app.prompt("Winlink password", "", secret=True)
        if val is not None:
            pat.set_password(val)
            self.zl.save()
            self.app.notify("Password stored in Pat config")

    def pick_audio(self, which: str) -> None:
        devs = system.capture_devices() if which == "capture" else system.playback_devices()
        opts = [str(d) for d in devs] + ["default", "Type a device name..."]
        idx = self.app.choose("Audio input" if which == "capture" else "Audio output", opts)
        if idx is None:
            return
        if idx < len(devs):
            value = devs[idx].alsa
        elif opts[idx] == "default":
            value = "default"
        else:
            value = self.app.prompt("ALSA device", self.zl.cfg.get(f"audio.{which}"))
            if not value:
                return
        self.zl.cfg.set(f"audio.{which}", value.strip())
        other = "playback" if which == "capture" else "capture"
        if idx < len(devs) and self.app.confirm(f"Use the same device for {other}?"):
            self.zl.cfg.set(f"audio.{other}", value.strip())
        self.changed()

    def pick_ptt(self) -> None:
        opts = [f"{m:<8} {PTT_HELP[m]}" for m in PTT_METHODS]
        cur = PTT_METHODS.index(self.zl.cfg.get("ptt.method")) \
            if self.zl.cfg.get("ptt.method") in PTT_METHODS else 0
        idx = self.app.choose("PTT method", opts, cur)
        if idx is None:
            return
        method = PTT_METHODS[idx]
        self.zl.cfg.set("ptt.method", method)
        if method == "rigctld" and not self.zl.cfg.get("rig.enabled"):
            self.zl.cfg.set("rig.enabled", True)
            self.app.message("Rig control turned on. Set the Hamlib rig model and port.")
        if method == "dtr":
            self.app.message("Note: ardopcf can only key RTS. DTR works with Mercury "
                             "and Dire Wolf.")
        self.changed()

    def pick_ptt_device(self) -> None:
        method = self.zl.cfg.get("ptt.method")
        devs = system.hidraw_devices() if method == "cm108" else system.serial_ports()
        opts = devs + ["Type a device..."]
        idx = self.app.choose("PTT device", opts)
        if idx is None:
            return
        value = devs[idx] if idx < len(devs) else self.app.prompt(
            "PTT device", self.zl.cfg.get("ptt.device"))
        if value:
            self.zl.cfg.set("ptt.device", value.strip())
            self.changed()

    def pick_rig_device(self) -> None:
        devs = system.serial_ports()
        opts = devs + ["Type a device..."]
        idx = self.app.choose("Rig CAT port", opts)
        if idx is None:
            return
        value = devs[idx] if idx < len(devs) else self.app.prompt(
            "Rig device", self.zl.cfg.get("rig.device"))
        if value:
            self.zl.cfg.set("rig.device", value.strip())
            self.changed()

    def toggle_rig(self) -> None:
        on = not self.zl.cfg.get("rig.enabled")
        self.zl.cfg.set("rig.enabled", on)
        if not on and self.zl.cfg.get("ptt.method") == "rigctld":
            self.zl.cfg.set("ptt.method", "vox")
            self.app.message("PTT switched to VOX because rig control is off.")
        self.changed()

    def toggle_stop(self) -> None:
        self.zl.cfg.set("ui.stop_modems_on_exit", not self.zl.cfg.get("ui.stop_modems_on_exit"))
        self.changed()

    def edit_int(self, key: str, label: str) -> None:
        val = self.app.prompt(label, str(self.zl.cfg.get(key)))
        if val is None:
            return
        try:
            self.zl.cfg.set(key, int(val.strip()))
        except ValueError:
            self.app.message("Please enter a whole number.")
            return
        self.changed()

    def pick_int(self, key: str, options: list[int]) -> None:
        cur = self.zl.cfg.get(key)
        idx = self.app.choose(key.split(".")[0].upper(), [str(o) for o in options],
                              options.index(cur) if cur in options else 0)
        if idx is not None:
            self.zl.cfg.set(key, options[idx])
            self.changed()


class AdvancedScreen(FormScreen):
    hint = "Enter:edit `:back"

    def __init__(self, zl: ZeroLink):
        super().__init__(zl.app, "Advanced")
        self.zl = zl
        c = zl.cfg
        self.all_fields = []
        for key, label in (("ardop.port", "ARDOP port"), ("mercury.port", "Mercury port"),
                           ("mercury.broadcast_port", "Mercury bcast"),
                           ("ax25.agw_port", "AGW port"), ("ax25.kiss_port", "KISS port"),
                           ("rig.port", "rigctld port")):
            self.all_fields.append(Field(label, lambda k=key: str(c.get(k)),
                                         lambda k=key, lb=label: self.edit_int(k, lb)))
        for key, label in (("ardop.extra_args", "ardopcf args"),
                           ("mercury.extra_args", "mercury args"),
                           ("ax25.extra_args", "direwolf args")):
            self.all_fields.append(Field(label, lambda k=key: c.get(k) or "-",
                                         lambda k=key, lb=label: self.edit_str(k, lb)))

    def edit_int(self, key: str, label: str) -> None:
        val = self.app.prompt(label, str(self.zl.cfg.get(key)))
        if val is None:
            return
        try:
            port = int(val)
            if not 1 <= port <= 65535:
                raise ValueError
        except ValueError:
            self.app.message("Enter a port number 1-65535.")
            return
        self.zl.cfg.set(key, port)
        self.zl.save()

    def edit_str(self, key: str, label: str) -> None:
        val = self.app.prompt(label, self.zl.cfg.get(key) or "")
        if val is not None:
            self.zl.cfg.set(key, val.strip())
            self.zl.save()


# --------------------------------------------------------------------------
# First run
# --------------------------------------------------------------------------

def first_run(zl: ZeroLink) -> None:
    app = zl.app
    app.message("Welcome to ZeroLink! Let's set your callsign. You can change "
                "everything later in Settings.", "Welcome")
    call = app.prompt("Your callsign", upper=True)
    if call:
        zl.cfg.set("station.callsign", call.strip().upper())
    grid = app.prompt("Grid locator (optional)")
    if grid and valid_locator(grid.strip()):
        zl.cfg.set("station.locator", grid.strip())
    zl.save()
    if not pat.pat_binary():
        if app.confirm("Pat (the Winlink engine) is not installed. Open Setup to "
                       "install Pat and the modems?"):
            app.push(SetupScreen(zl))
