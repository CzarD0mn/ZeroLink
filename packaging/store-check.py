#!/usr/bin/env python3
"""Check a ZeroLink .deb and app-builder.json against the CardputerZero
AppStore rules, before anything is published.

    packaging/store-check.py DEB [--app-builder app-builder.json]
                             [--online | --offline] [--require-online]

Offline checks (always): install paths (the store's path policy), the
APPLaunch .desktop and its Exec / Icon, no setuid or device files,
maintainer scripts free of the patterns the store rejects, no root
services, the Maintainer field, and the "store" section of app-builder.json
(summary, categories, 320x170 screenshots, square icon, share code,
permissions, no template placeholders).

Online (default when reachable): also runs the store's own policy scripts,
install_path_policy.py and store_meta_policy.py from CardputerZero/packages,
the same way `czdev publish` and the store's CI do. --require-online makes a
failed download an error (release candidates and releases).

Exit status 0 only when there are no errors. Warnings don't fail.
"""
import argparse
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

POLICY_BASE = "https://raw.githubusercontent.com/CardputerZero/packages/main/.github/scripts/"
CATEGORIES = {"System Tools", "Development", "Hardware & IoT", "Security", "Radio & Comms", "AI",
              "Creative & Office", "Media", "Games", "Emulators", "Education", "Lifestyle", "Other"}
PERMISSIONS = ("camera", "microphone", "imu", "network", "additional_hardware", "background_service",
               "external_display")
SCREENSHOT = (320, 170)
ICON_MIN, ICON_MAX = 128, 512
APPLAUNCH = "usr/share/APPLaunch/"
DANGER = re.compile(r"rm[ \t]+(-[a-zA-Z]+[ \t]+)*(/([ \t]|$)|/(bin|etc|usr|var|home|boot|lib))"
                    r"|(curl|wget)[^|]*\|[ \t]*(ba)?sh|mkfs|/etc/(passwd|shadow|sudoers)|dd[ \t][^|]*of=/dev/",
                    re.M)
PLACEHOLDER_AUTHORS = {"m5stack", "your name"}

errors, warnings = [], []


def err(msg):
    errors.append(msg)


def warn(msg):
    warnings.append(msg)


def png_info(data):
    """(width, height, bit depth, colour type) of PNG bytes, or None."""
    if len(data) < 33 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        return None
    w, h, depth, ctype = struct.unpack(">IIBB", data[16:26])
    return w, h, depth, ctype


def norm(name):
    return re.sub(r"[-_.]", "", name.lower())


def named_after(name, pkg):
    a = norm(re.sub(r"\.(service|socket|timer|target|path|mount)$", "", name))
    return bool(a) and a.startswith(norm(pkg))


def path_issue(path, pkg):
    """The store's install path rule (install_path_policy.py), in short."""
    if path.startswith("usr/local/"):
        return "packages must not install into /usr/local"
    for d in ("lib/systemd/system/", "usr/lib/systemd/system/"):
        if path.startswith(d):
            unit = path[len(d):]
            return None if "/" not in unit and named_after(unit, pkg) else "systemd unit not named after the package"
    if path.startswith(("bin/", "sbin/", "lib/", "lib32/", "lib64/", "libx32/")):
        return "use /usr paths, not the usr-merge aliases (/bin, /lib, ...)"
    if path.startswith((APPLAUNCH, "usr/share/doc/")):
        return None
    if path.startswith("usr/bin/"):
        exe = path[len("usr/bin/"):]
        if "/" in exe or not named_after(exe, pkg):
            return "executables in /usr/bin must be named after the package"
        return None
    if path.startswith("etc/"):
        top = path[4:].split("/", 1)[0]
        return None if named_after(top, pkg) else "etc/ may only hold config named after the package"
    for root in ("usr/share/", "usr/lib/", "opt/", "var/lib/"):
        if path.startswith(root):
            rest = path[len(root):]
            if "/" not in rest:
                return f"files must not sit directly in {root}"
            return None if named_after(rest.split("/", 1)[0], pkg) else f"{root}<dir> must be named after the package"
    return "not an allowed install location"


def deb_field(deb, field):
    return subprocess.run(["dpkg-deb", "-f", deb, field], capture_output=True, text=True).stdout.strip()


def check_deb(deb, for_store):
    pkg = deb_field(deb, "Package")
    ver = deb_field(deb, "Version")
    arch = deb_field(deb, "Architecture")
    maint = deb_field(deb, "Maintainer")
    info = {"package": pkg, "version": ver, "architecture": arch, "maintainer": maint, "files": {}}
    if pkg != "zerolink":
        err(f"Package is {pkg!r}, expected 'zerolink'")
    if not re.fullmatch(r"[a-z0-9][a-z0-9.+\-]+", pkg or ""):
        err(f"invalid package name {pkg!r}")
    if arch not in ("arm64", "all"):
        (err if for_store else warn)(f"Architecture {arch}: the store takes only arm64 or all")
    m = re.fullmatch(r"\s*([^<]*?)\s*<([^>]+@[^>]+)>\s*", maint)
    if not m:
        err(f"Maintainer must be 'Name <email>', got {maint!r}")
    elif m.group(1).strip().lower() in PLACEHOLDER_AUTHORS or m.group(1).upper().startswith("TODO") \
            or "example." in m.group(2):
        err(f"Maintainer is a placeholder: {maint!r}")
    if not deb_field(deb, "Depends"):
        warn("no Depends field")

    tb = subprocess.run(["dpkg-deb", "--fsys-tarfile", deb], capture_output=True, check=True).stdout
    with tarfile.open(fileobj=io.BytesIO(tb)) as tf:
        for mem in tf.getmembers():
            name = mem.name[2:] if mem.name.startswith("./") else mem.name.lstrip("/")
            if not name or mem.isdir():
                continue
            if mem.mode & 0o6000:
                err(f"{name}: setuid/setgid")
            if mem.isdev() or mem.isfifo():
                err(f"{name}: device or fifo")
            why = path_issue(name, pkg or "zerolink")
            if why:
                err(f"{name}: {why}")
            data = tf.extractfile(mem).read() if mem.isfile() else None
            info["files"][name] = (mem, data)
            if data is not None and name.endswith(".service") and "/systemd/" in name:
                user = re.search(r"^\s*User\s*=\s*(\S+)", data.decode("utf-8", "replace"), re.M)
                if not user or user.group(1) in ("root", "0"):
                    err(f"{name}: systemd service runs as root (needs User=<non-root>)")

    files = info["files"]
    desktops = [n for n in files if n.startswith(APPLAUNCH + "applications/") and n.endswith(".desktop")]
    if not desktops:
        err("no usr/share/APPLaunch/applications/*.desktop (the launcher and the store need it)")
    for d in desktops:
        text = (files[d][1] or b"").decode("utf-8", "replace")
        kv = dict(re.findall(r"^([A-Za-z]+)=(.*)$", text, re.M))
        if not kv.get("Name"):
            err(f"{d}: no Name=")
        exe = kv.get("Exec", "").split()[0] if kv.get("Exec") else ""
        if not exe:
            err(f"{d}: no Exec=")
        elif exe.lstrip("/") not in files:
            err(f"{d}: Exec={exe} is not in the package")
        elif not files[exe.lstrip("/")][0].mode & 0o111:
            err(f"{d}: Exec={exe} is not executable")
        icon = kv.get("Icon", "")
        ipath = icon.lstrip("/") if icon.startswith("/") else APPLAUNCH + icon
        if not icon:
            err(f"{d}: no Icon=")
        elif ipath not in files:
            err(f"{d}: Icon={icon} ({ipath}) is not in the package")
        else:
            pi = png_info(files[ipath][1] or b"")
            if not pi:
                err(f"{ipath}: not a PNG")
            elif pi[2] != 8 or pi[3] not in (2, 6):
                err(f"{ipath}: launcher icons must be 8-bit RGB or RGBA PNGs")

    with tempfile.TemporaryDirectory() as t:
        subprocess.run(["dpkg-deb", "-e", deb, t], check=True)
        for scr in ("preinst", "postinst", "prerm", "postrm"):
            p = Path(t) / scr
            if not p.is_file():
                continue
            text = p.read_text("utf-8", "replace")
            if DANGER.search(text):
                err(f"maintainer script {scr} has a pattern the store rejects")
            if subprocess.run(["sh", "-n", str(p)]).returncode:
                err(f"maintainer script {scr}: shell syntax error")
    return info


def upstream_version(debver):
    v = debver.split(":", 1)[-1]
    return re.split(r"[~+-]", v, maxsplit=1)[0]


def check_app_builder(path, info):
    try:
        raw = json.loads(Path(path).read_text("utf-8"))
    except (OSError, ValueError) as e:
        err(f"{path}: {e}")
        return None
    app_dir = Path(path).resolve().parent
    if raw.get("package_name") != info["package"]:
        err(f"app-builder.json package_name {raw.get('package_name')!r} != .deb {info['package']!r}")
    if raw.get("version") != upstream_version(info["version"]):
        err(f"app-builder.json version {raw.get('version')!r} != the .deb's {upstream_version(info['version'])!r} "
            "(keep it equal to VERSION in the Makefile)")
    if not raw.get("app_name"):
        err("app-builder.json: app_name (the store title) is empty")
    if f"usr/bin/{raw.get('bin_name')}" not in info["files"]:
        err(f"app-builder.json bin_name {raw.get('bin_name')!r} is not usr/bin/<bin_name> in the .deb")
    store = raw.get("store")
    if not isinstance(store, dict):
        err("app-builder.json has no \"store\" section")
        return None

    def placeholder(v):
        return isinstance(v, str) and v.strip().upper().startswith("TODO")

    for k, v in store.items():
        if placeholder(v):
            err(f"store.{k} is still a TODO placeholder")
    s = store.get("summary")
    if not isinstance(s, str) or not s.strip():
        err("store.summary is required")
    elif len(s) > 80:
        err(f"store.summary is {len(s)} characters (80 at most)")
    if not store.get("description"):
        warn("store.description is recommended")
    cats = store.get("categories")
    if not isinstance(cats, list) or not 1 <= len(cats) <= 2 or any(c not in CATEGORIES for c in cats):
        err(f"store.categories must be 1-2 of: {', '.join(sorted(CATEGORIES))}")
    shots = store.get("screenshots")
    if not isinstance(shots, list) or not 1 <= len(shots) <= 6:
        err("store.screenshots: 1-6 PNGs of 320x170")
    else:
        names = [Path(x).name for x in shots]
        if len(set(names)) != len(names):
            err("store.screenshots: file names must differ (the store keeps only the name)")
        for x in shots:
            pi = png_info((app_dir / x).read_bytes()) if (app_dir / x).is_file() else None
            if not pi:
                err(f"screenshot {x}: missing or not a PNG")
            elif pi[:2] != SCREENSHOT:
                err(f"screenshot {x}: {pi[0]}x{pi[1]}, must be 320x170")
    icon = store.get("icon")
    pi = png_info((app_dir / icon).read_bytes()) if isinstance(icon, str) and (app_dir / icon).is_file() else None
    if not pi:
        err(f"store.icon {icon!r}: missing or not a PNG")
    elif pi[0] != pi[1] or not ICON_MIN <= pi[0] <= ICON_MAX:
        err(f"store.icon: {pi[0]}x{pi[1]}, must be square, {ICON_MIN}-{ICON_MAX} px (256 recommended)")
    if not isinstance(store.get("license"), str) or not re.fullmatch(r"[A-Za-z0-9.+\-]+", store["license"]):
        err("store.license must be an SPDX id (e.g. GPL-3.0-or-later)")
    repo = store.get("source_repo")
    if not repo:
        warn("store.source_repo is recommended")
    elif not re.match(r"https?://", repo) or "CardputerZero/Template" in repo:
        err(f"store.source_repo {repo!r}: an http(s) URL of this app's own repository")
    author = store.get("author") if isinstance(store.get("author"), dict) else {}
    dn = str(author.get("display_name", "")).strip()
    if not dn or dn.lower() in PLACEHOLDER_AUTHORS:
        err("store.author.display_name is required (not a template value)")
    if not author.get("github"):
        warn("store.author.github: czdev fills it from your login")
    code = store.get("share_code")
    if not isinstance(code, str) or not re.fullmatch(r"[A-Za-z0-9]{4}", code) or code.upper() in ("TEMP", "TODO"):
        err("store.share_code: 4 letters/digits, unique in the store")
    perms = store.get("permissions")
    if not isinstance(perms, dict) or set(perms) != set(PERMISSIONS) or \
            not all(isinstance(v, bool) for v in perms.values()):
        err(f"store.permissions: exactly these booleans: {', '.join(PERMISSIONS)}")
    return raw, app_dir


def fetch(url):
    try:
        with urllib.request.urlopen(url, timeout=20) as r:
            return r.read()
    except Exception:
        return None


def upstream_checks(deb, info, ab, require):
    """The store's own scripts, run like czdev's precheck_store_meta()."""
    scripts = {n: fetch(POLICY_BASE + n) for n in ("install_path_policy.py", "store_meta_policy.py")}
    missing = [n for n, b in scripts.items() if not b]
    if missing:
        (err if require else warn)(f"could not download the store's {', '.join(missing)} (offline?)")
        return False
    stage = Path(tempfile.mkdtemp(prefix="zl-store-"))
    try:
        for n, b in scripts.items():
            (stage / n).write_bytes(b)
        bad = stage / "bad-paths.txt"
        env = dict(os.environ, BOT_COMMENT_LANGUAGE="en")
        subprocess.run([sys.executable, "-I", str(stage / "install_path_policy.py"), info["package"], deb, str(bad)],
                       check=False, env=env)
        if bad.is_file() and bad.read_text().strip():
            for line in bad.read_text().splitlines():
                err(f"store path policy: {line}")
        if ab:
            raw, app_dir = ab
            store = raw["store"]
            meta = {"title": raw.get("app_name", ""), "summary": store.get("summary", ""),
                    "categories": store.get("categories", []),
                    "screenshots": [f"screenshots/{Path(x).name}" for x in store.get("screenshots", [])]}
            for k in ("description", "locales", "license", "source_repo", "permissions", "share_code"):
                if store.get(k):
                    meta[k] = store[k]
            if store.get("icon"):
                meta["icon"] = Path(store["icon"]).name
            meta["author"] = dict(store.get("author") or {})
            pdir = stage / info["package"]
            (pdir / "screenshots").mkdir(parents=True)
            for x in store.get("screenshots", []):
                if (app_dir / x).is_file():
                    shutil.copy2(app_dir / x, pdir / "screenshots" / Path(x).name)
            if store.get("icon") and (app_dir / store["icon"]).is_file():
                shutil.copy2(app_dir / store["icon"], pdir / Path(store["icon"]).name)
            (pdir / "meta.json").write_text(json.dumps(meta, ensure_ascii=False))
            e, w = stage / "errors.txt", stage / "warnings.txt"
            env["DEB_MAINTAINER"] = info["maintainer"]
            subprocess.run([sys.executable, "-I", str(stage / "store_meta_policy.py"), info["package"], str(pdir), "-",
                            str(e), str(w)], check=False, env=env)
            for line in (w.read_text().splitlines() if w.is_file() else []):
                warn(f"store metadata policy: {line}")
            for line in (e.read_text().splitlines() if e.is_file() else []):
                err(f"store metadata policy: {line}")
        return True
    finally:
        shutil.rmtree(stage, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("deb")
    ap.add_argument("--app-builder", default=str(Path(__file__).resolve().parent.parent / "app-builder.json"))
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--online", action="store_true", default=True)
    g.add_argument("--offline", action="store_true")
    ap.add_argument("--require-online", action="store_true")
    ap.add_argument("--not-for-store", action="store_true", help="an amd64 test build: arch is only a warning")
    a = ap.parse_args()

    info = check_deb(a.deb, not a.not_for_store)
    ab = check_app_builder(a.app_builder, info)
    ran = False
    if not a.offline:
        ran = upstream_checks(a.deb, info, ab, a.require_online)
    elif a.require_online:
        err("--require-online with --offline")

    for w in warnings:
        print(f"  ! {w}")
    for e in errors:
        print(f"  x {e}", file=sys.stderr)
    where = "offline checks + the store's policy scripts" if ran else "offline checks only"
    if errors:
        print(f"store-check: {len(errors)} error(s) in {Path(a.deb).name} ({where})", file=sys.stderr)
        return 1
    print(f"store-check: {Path(a.deb).name} passes ({where}, {len(info['files'])} files)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
