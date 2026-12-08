#!/usr/bin/env python3
"""Screenshots of ZeroLink's framebuffer mode, without hardware: runs
`build/zerolink --fb --demo` on a file framebuffer and types on a fake keypad
(a FIFO of evdev events, with the CardputerZero keymap from tests/fixtures).

usage: tools/fbshot.py OUTDIR WxH 'step step ...'   (needs python3-pil)
steps: key names (ENTER ESC UP DOWN LEFT RIGHT PGUP PGDN BKSP TAB SPACE, a-z,
       0-9), SYM<code> = raw keypad code, C-x = ctrl+x, S-x = shift+x,
       'shot:NAME' = OUTDIR/NAME.png, 'wait:SEC', 'hold' = hold esc (exit),
       'escdown:NAME' = screenshot while esc is held.
FBSHOT_SCALE=1 saves at the exact screen size (the store wants 320x170);
the default 3 makes small screens readable. FB_ARGS replaces --demo.
FBSHOT_BPP=16|32 sets the framebuffer depth (default 16). A portrait
framebuffer (taller than wide, e.g. the uConsole's 720x1280 panel) is saved
as the panel holds it and, as NAME-view.png, turned the way it is seen.
Screens show the demo station K1ABC."""
import os, sys, time, struct, subprocess, signal
from PIL import Image
out, size, steps = sys.argv[1], sys.argv[2], sys.argv[3].split()
w, h = map(int, size.split("x"))
BPP = int(os.environ.get("FBSHOT_BPP", "16"))
os.makedirs(out, exist_ok=True)
fb = os.path.join(out, "fb.raw"); fifo = os.path.join(out, "kbd.fifo")
for p in (fb, fifo):
    if os.path.exists(p): os.unlink(p)
os.mkfifo(fifo)
env = dict(os.environ, ZEROLINK_FB_FILE=f"{fb}:{w}x{h}:{BPP}", ZEROLINK_INPUT=fifo,
           ZEROLINK_KEYMAP=os.path.abspath("tests/fixtures/tca8418_keypad_m5stack_keymap.map"))
env.pop("TERM", None)
extra = os.environ.get("FB_ARGS", "--demo").split()
log = open(os.path.join(out, "log.txt"), "w")
proc = subprocess.Popen([os.environ.get("ZEROLINK_BIN", "build/zerolink"), "--fb"] + extra, stdin=subprocess.DEVNULL, stdout=log, stderr=log,
                        env=env, start_new_session=True)
kb = open(fifo, "wb", buffering=0)
CODES = dict(ESC=1, BKSP=14, TAB=15, ENTER=28, LCTRL=29, LSHIFT=42, SPACE=57, UP=103, PGUP=104, LEFT=105,
             RIGHT=106, DOWN=108, PGDN=109, F1=59)
for ch, code in zip("1234567890", range(2, 12)): CODES[ch] = code
for row, start in (("qwertyuiop", 16), ("asdfghjkl", 30), ("zxcvbnm", 44)):
    for i, ch in enumerate(row): CODES[ch] = start + i
def ev(code, val):
    kb.write(struct.pack("llHHi", 0, 0, 1, code, val)); kb.write(struct.pack("llHHi", 0, 0, 0, 0, 0))
def tap(code, mod=None):
    if mod: ev(mod, 1)
    ev(code, 1); ev(code, 0)
    if mod: ev(mod, 0)
def shot(name):
    data = open(fb, "rb").read()
    img = Image.frombuffer("RGB", (w, h), data, "raw", "BGR;16" if BPP == 16 else "BGRX", 0, 1)
    scale = int(os.environ.get("FBSHOT_SCALE", "3" if max(w, h) <= 480 else "1"))
    img = img.resize((w * scale, h * scale), Image.NEAREST)
    img.save(os.path.join(out, name + ".png"))
    if h > w:  # ZeroLink draws a portrait panel rotated 90 degrees clockwise
        img.transpose(Image.Transpose.ROTATE_90).save(os.path.join(out, name + "-view.png"))
time.sleep(1.5)
for s in steps:
    if s.startswith("shot:"): shot(s[5:]); continue
    if s.startswith("wait:"): time.sleep(float(s[5:])); continue
    if s.startswith("escdown:"):  # hold esc, screenshot the banner, keep holding to exit
        ev(1, 1); time.sleep(0.4); shot(s[8:]); time.sleep(1.2)
        try: ev(1, 0)
        except BrokenPipeError: pass
        time.sleep(0.5); continue
    if s == "hold":
        ev(1, 1); time.sleep(1.4)
        try: ev(1, 0)
        except BrokenPipeError: pass
        time.sleep(0.5); continue
    if s.startswith("SYM"): tap(int(s[3:]))
    elif s.startswith("C-"): tap(CODES[s[2:]], CODES["LCTRL"])
    elif s.startswith("S-"): tap(CODES[s[2:]], CODES["LSHIFT"])
    else: tap(CODES[s])
    time.sleep(0.4)
time.sleep(0.5)
alive = proc.poll() is None
print("still running" if alive else f"exited {proc.returncode}")
if alive:
    os.killpg(proc.pid, signal.SIGTERM); time.sleep(1)
    if proc.poll() is None: os.killpg(proc.pid, signal.SIGKILL)
