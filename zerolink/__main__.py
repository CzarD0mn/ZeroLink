"""ZeroLink command line.

  zerolink                 start the UI
  zerolink --demo          start the UI in a sandbox with sample mail
  zerolink doctor          print installed tools, devices and problems
  zerolink install [all|pat|ardop|mercury|ax25|hamlib|permissions|font ...]
  zerolink modem {start|stop|status|cmd} [ardop|mercury|ax25|rig]
  zerolink sync            write ZeroLink settings into Pat's config
"""

from __future__ import annotations

import argparse
import os
import shlex
import sys

from . import __version__, installer, modems, pat, paths
from .config import Config


def run_tui(cfg: Config) -> int:
    os.environ.setdefault("ESCDELAY", "25")  # snappy Esc key
    import curses

    from .tui.screens import HomeScreen, ZeroLink, first_run
    from .tui.ui import App

    zl_holder: dict = {}

    def main(stdscr) -> None:
        app = App(stdscr)
        zl = ZeroLink(app, cfg)
        zl_holder["zl"] = zl
        app.header_right = zl.header
        app.run(HomeScreen(zl), on_start=None if cfg.callsign else lambda: first_run(zl))

    try:
        curses.wrapper(main)
    finally:
        zl = zl_holder.get("zl")
        if zl and cfg.get("ui.stop_modems_on_exit"):
            zl.services.stop_all()
    return 0


def cmd_doctor(cfg: Config) -> int:
    from .tui.screens import doctor_report
    print(doctor_report(cfg))
    return 0 if not cfg.problems() else 1


def cmd_modem(cfg: Config, action: str, names: list[str]) -> int:
    sm = modems.ServiceManager(cfg)
    names = names or list(modems.SERVICES)
    rc = 0
    for name in names:
        if name not in modems.SERVICES:
            print(f"unknown modem {name!r}; choose from {', '.join(modems.SERVICES)}")
            return 2
        if action == "status":
            print(f"{name:<8} {sm.status(name)}")
        elif action == "start":
            ok, msg = sm.start(name)
            if ok and sm.wait_ready(name):
                msg += " (ready)"
            print(msg)
            rc |= 0 if ok else 1
        elif action == "stop":
            print(sm.stop(name))
        elif action == "cmd":
            modems.write_generated_configs(cfg)
            print(shlex.join(modems.build_argv(name, cfg)))
    return rc


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(prog="zerolink", description="Winlink for the CardputerZero")
    ap.add_argument("--version", action="version", version=f"ZeroLink {__version__}")
    ap.add_argument("--demo", action="store_true", help="run in a sandbox with sample mail")
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("doctor", help="check tools, devices and settings")
    p_inst = sub.add_parser("install", help="install Pat and modems (uses sudo)")
    p_inst.add_argument("components", nargs="*", default=["all"],
                        help="all, or any of: " + ", ".join(installer.COMPONENTS))
    p_mod = sub.add_parser("modem", help="control modems")
    p_mod.add_argument("action", choices=["start", "stop", "status", "cmd"])
    p_mod.add_argument("names", nargs="*")
    sub.add_parser("sync", help="write settings into Pat's config.json")
    args = ap.parse_args(argv)

    if args.demo:
        from .demo import setup_sandbox
        root = setup_sandbox()
        print(f"Demo sandbox: {root}")

    paths.ensure_dirs()
    cfg = Config.load()

    if args.cmd == "doctor":
        return cmd_doctor(cfg)
    if args.cmd == "install":
        comps = args.components
        bad = [c for c in comps if c != "all" and c not in installer.COMPONENTS]
        if bad:
            ap.error(f"unknown component(s): {', '.join(bad)}")
        return installer.run_in_terminal(comps)
    if args.cmd == "modem":
        return cmd_modem(cfg, args.action, args.names)
    if args.cmd == "sync":
        if not pat.pat_binary():
            print("pat is not installed")
            return 1
        pat.sync_config(cfg)
        modems.write_generated_configs(cfg)
        print(f"Updated {paths.pat_config_file()}")
        return 0
    if not sys.stdin.isatty():
        print("zerolink: the UI needs a terminal", file=sys.stderr)
        return 2
    return run_tui(cfg)


if __name__ == "__main__":
    sys.exit(main())
