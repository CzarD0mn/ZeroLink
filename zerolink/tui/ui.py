"""Curses UI toolkit sized for the CardputerZero's 320x170 LCD.

With the default 8x16 console font the screen is 40x10 characters; with
Terminus 6x12 it is 53x14. Every screen therefore uses one title row, one
key-hint row and whatever is left for content, and degrades to 40x10.

Keys: the CardputerZero keyboard has no dedicated arrow keys on every
layout, so lists also accept j/k (and ;/. like the original Cardputer's
Fn-arrow legends), digits pick menu rows, and ` or Esc goes back.
"""

from __future__ import annotations

import curses
import textwrap
import time
from typing import Callable

KEY_ESC = 27
BACK_KEYS = {KEY_ESC, ord("`"), ord("q"), curses.KEY_BACKSPACE, 127, 8, curses.KEY_LEFT}
UP_KEYS = {curses.KEY_UP, ord("k"), ord(";")}
DOWN_KEYS = {curses.KEY_DOWN, ord("j"), ord(".")}
ENTER_KEYS = {10, 13, curses.KEY_ENTER, curses.KEY_RIGHT}
PGUP_KEYS = {curses.KEY_PPAGE, ord("b"), ord(",")}
PGDN_KEYS = {curses.KEY_NPAGE, ord(" "), ord("/")}

# Colour pair numbers
C_TITLE, C_HINT, C_SEL, C_OK, C_WARN, C_BAD, C_DIM = range(1, 8)


def init_colors() -> None:
    if not curses.has_colors():
        return
    curses.start_color()
    try:
        curses.use_default_colors()
        bg = -1
    except curses.error:
        bg = curses.COLOR_BLACK
    curses.init_pair(C_TITLE, curses.COLOR_WHITE, curses.COLOR_BLUE)
    curses.init_pair(C_HINT, curses.COLOR_BLACK, curses.COLOR_CYAN)
    curses.init_pair(C_SEL, curses.COLOR_BLACK, curses.COLOR_YELLOW)
    curses.init_pair(C_OK, curses.COLOR_GREEN, bg)
    curses.init_pair(C_WARN, curses.COLOR_YELLOW, bg)
    curses.init_pair(C_BAD, curses.COLOR_RED, bg)
    curses.init_pair(C_DIM, curses.COLOR_CYAN, bg)


def attr(pair: int, extra: int = 0) -> int:
    if curses.has_colors():
        return curses.color_pair(pair) | extra
    if pair in (C_TITLE, C_HINT, C_SEL):
        return curses.A_REVERSE | extra
    return extra


def put(win, y: int, x: int, text: str, a: int = 0, width: int | None = None) -> None:
    """addstr that clips to the window and never raises at the edges."""
    h, w = win.getmaxyx()
    if y < 0 or y >= h or x >= w:
        return
    room = w - x if width is None else min(width, w - x)
    if room <= 0:
        return
    text = text.replace("\t", " ")[:room]
    try:
        win.addstr(y, x, text, a)
    except curses.error:
        pass  # writing the bottom-right cell raises after succeeding


def fill(win, y: int, text: str, a: int) -> None:
    _, w = win.getmaxyx()
    put(win, y, 0, text.ljust(w)[:w], a)


def wrap(text: str, width: int) -> list[str]:
    out: list[str] = []
    for para in text.split("\n"):
        if not para.strip():
            out.append("")
            continue
        out.extend(textwrap.wrap(para, width, replace_whitespace=False,
                                 drop_whitespace=True, break_long_words=True) or [""])
    return out


class Screen:
    title = ""
    hint = "`:back"

    def __init__(self, app: "App"):
        self.app = app

    # Lifecycle hooks
    def on_show(self) -> None:
        """Called when the screen becomes the top of the stack."""

    def on_tick(self) -> None:
        """Called a few times a second for live updates."""

    def draw(self, win, h: int, w: int) -> None:
        raise NotImplementedError

    def handle(self, key: int) -> None:
        if key in BACK_KEYS:
            self.app.pop()

    def title_right(self) -> str:
        return ""


class App:
    """Screen stack, main loop and modal dialogs."""

    tick_ms = 250

    def __init__(self, stdscr):
        self.scr = stdscr
        self.stack: list[Screen] = []
        self.toast = ""
        self.toast_until = 0.0
        self.running = True
        self.header_right: Callable[[], str] = lambda: ""
        curses.curs_set(0)
        stdscr.keypad(True)
        stdscr.timeout(self.tick_ms)
        init_colors()

    # ---- stack -------------------------------------------------------
    def push(self, screen: Screen) -> None:
        self.stack.append(screen)
        screen.on_show()

    def pop(self) -> None:
        if len(self.stack) > 1:
            self.stack.pop()
            self.stack[-1].on_show()
        else:
            self.quit()

    def replace(self, screen: Screen) -> None:
        if self.stack:
            self.stack.pop()
        self.push(screen)

    def quit(self) -> None:
        self.running = False

    @property
    def top(self) -> Screen:
        return self.stack[-1]

    def notify(self, text: str, seconds: float = 3.0) -> None:
        self.toast = text
        self.toast_until = time.monotonic() + seconds

    # ---- drawing -----------------------------------------------------
    def draw(self) -> None:
        scr = self.scr
        scr.erase()
        h, w = scr.getmaxyx()
        if h < 6 or w < 20:
            put(scr, 0, 0, "Screen too small")
            scr.refresh()
            return
        s = self.top
        right = s.title_right() or self.header_right()
        title = f" {s.title}"
        bar = title + " " * max(1, w - len(title) - len(right) - 1) + right + " "
        fill(scr, 0, bar, attr(C_TITLE, curses.A_BOLD))
        body = scr.derwin(h - 2, w, 1, 0)
        s.draw(body, h - 2, w)
        if self.toast and time.monotonic() < self.toast_until:
            fill(scr, h - 1, " " + self.toast, attr(C_SEL, curses.A_BOLD))
        else:
            self.toast = ""
            fill(scr, h - 1, " " + s.hint, attr(C_HINT))
        scr.refresh()

    def run(self, root: Screen, on_start: Callable[[], None] | None = None) -> None:
        self.push(root)
        if on_start:
            self.draw()
            on_start()
        last_tick = 0.0
        while self.running:
            now = time.monotonic()
            if now - last_tick >= self.tick_ms / 1000:
                self.top.on_tick()
                last_tick = now
            self.draw()
            key = self.scr.getch()
            if key == -1:
                continue
            if key == curses.KEY_RESIZE:
                continue
            self.top.handle(key)

    # ---- running things outside curses -------------------------------
    def run_external(self, fn: Callable[[], int], pause: bool = True) -> int:
        """Leave curses, run fn() on the plain terminal, then come back."""
        curses.def_prog_mode()
        curses.endwin()
        try:
            rc = fn()
        except KeyboardInterrupt:
            rc = 130
        if pause:
            try:
                input(f"\n[exit {rc}] Press Enter to return to ZeroLink...")
            except (EOFError, KeyboardInterrupt):
                pass
        curses.reset_prog_mode()
        self.scr.refresh()
        return rc

    # ---- modal dialogs -----------------------------------------------
    def _modal_box(self, lines: list[str], title: str) -> tuple[object, int, int]:
        h, w = self.scr.getmaxyx()
        bw = min(w, max(24, max((len(x) for x in lines), default=0) + 4, len(title) + 6))
        bh = min(h, len(lines) + 2)
        y0, x0 = max(0, (h - bh) // 2), max(0, (w - bw) // 2)
        win = curses.newwin(bh, bw, y0, x0)
        win.keypad(True)
        win.erase()
        try:
            win.box()
        except curses.error:
            pass
        put(win, 0, 2, f" {title} "[: bw - 4], curses.A_BOLD)
        return win, bh, bw

    def confirm(self, question: str, title: str = "Confirm") -> bool:
        h, w = self.scr.getmaxyx()
        lines = wrap(question, min(w - 4, 48)) + ["", "y = yes   n/` = no"]
        self.draw()
        win, bh, bw = self._modal_box(lines, title)
        for i, line in enumerate(lines[: bh - 2]):
            put(win, 1 + i, 2, line, 0, bw - 4)
        win.refresh()
        while True:
            k = win.getch()
            if k in (ord("y"), ord("Y")):
                return True
            if k in (ord("n"), ord("N")) or k in BACK_KEYS:
                return False

    def message(self, text: str, title: str = "ZeroLink") -> None:
        h, w = self.scr.getmaxyx()
        lines = wrap(text, min(w - 4, 48))[: h - 3] + ["[any key]"]
        self.draw()
        win, bh, bw = self._modal_box(lines, title)
        for i, line in enumerate(lines[: bh - 2]):
            put(win, 1 + i, 2, line, 0, bw - 4)
        win.refresh()
        win.getch()

    def prompt(self, label: str, initial: str = "", secret: bool = False,
               upper: bool = False) -> str | None:
        """Single-line text entry. Enter accepts, Esc cancels."""
        h, w = self.scr.getmaxyx()
        buf = list(initial)
        pos = len(buf)
        self.draw()
        win = curses.newwin(3, w, max(0, h - 4), 0)
        win.keypad(True)
        curses.curs_set(1)
        try:
            while True:
                win.erase()
                try:
                    win.box()
                except curses.error:
                    pass
                title = f" {label} "
                if len(title) + 22 <= w - 2:
                    title += "(Enter=ok Esc=cancel) "
                put(win, 0, 1, title[: w - 2], curses.A_BOLD)
                shown = "*" * len(buf) if secret else "".join(buf)
                room = w - 4
                start = max(0, pos - room + 1)
                put(win, 1, 2, shown[start:start + room])
                try:
                    win.move(1, 2 + pos - start)
                except curses.error:
                    pass
                win.refresh()
                k = win.get_wch()
                if k in ("\n", "\r") or k == curses.KEY_ENTER:
                    return "".join(buf)
                if k == "\x1b":
                    return None
                if k in ("\x7f", "\b") or k == curses.KEY_BACKSPACE:
                    if pos > 0:
                        del buf[pos - 1]
                        pos -= 1
                elif k == curses.KEY_DC:
                    if pos < len(buf):
                        del buf[pos]
                elif k == curses.KEY_LEFT:
                    pos = max(0, pos - 1)
                elif k == curses.KEY_RIGHT:
                    pos = min(len(buf), pos + 1)
                elif k == curses.KEY_HOME or k == "\x01":
                    pos = 0
                elif k == curses.KEY_END or k == "\x05":
                    pos = len(buf)
                elif k == "\x15":  # Ctrl-U clears
                    buf, pos = [], 0
                elif isinstance(k, str) and k.isprintable():
                    buf.insert(pos, k.upper() if upper else k)
                    pos += 1
        finally:
            curses.curs_set(0)

    def choose(self, title: str, options: list[str], current: int = 0) -> int | None:
        """Pick one option from a list. Returns the index or None."""
        if not options:
            return None
        sel = max(0, min(current, len(options) - 1))
        top = 0
        while True:
            h, w = self.scr.getmaxyx()
            self.draw()
            bw = min(w, max(len(title) + 6, max(len(o) for o in options) + 4, 24))
            bh = min(h, len(options) + 2)
            rows = bh - 2
            if sel < top:
                top = sel
            if sel >= top + rows:
                top = sel - rows + 1
            win = curses.newwin(bh, bw, max(0, (h - bh) // 2), max(0, (w - bw) // 2))
            win.keypad(True)
            try:
                win.box()
            except curses.error:
                pass
            put(win, 0, 2, f" {title} "[: bw - 4], curses.A_BOLD)
            for i in range(rows):
                idx = top + i
                if idx >= len(options):
                    break
                a = attr(C_SEL) if idx == sel else 0
                put(win, 1 + i, 1, (" " + options[idx]).ljust(bw - 2)[: bw - 2], a)
            win.refresh()
            k = win.getch()
            if k in UP_KEYS:
                sel = (sel - 1) % len(options)
            elif k in DOWN_KEYS:
                sel = (sel + 1) % len(options)
            elif k in PGUP_KEYS:
                sel = max(0, sel - rows)
            elif k in PGDN_KEYS:
                sel = min(len(options) - 1, sel + rows)
            elif k in ENTER_KEYS:
                return sel
            elif k in BACK_KEYS:
                return None
            elif ord("1") <= k <= ord("9") and k - ord("1") < len(options):
                return k - ord("1")


# --------------------------------------------------------------------------
# Reusable screens
# --------------------------------------------------------------------------

class MenuItem:
    def __init__(self, label: str | Callable[[], str], action: Callable[[], None],
                 right: Callable[[], str] | None = None,
                 color: Callable[[], int] | None = None):
        self._label = label
        self.action = action
        self.right = right
        self.color = color

    @property
    def label(self) -> str:
        return self._label() if callable(self._label) else self._label


class MenuScreen(Screen):
    hint = "Enter:open `:back"

    def __init__(self, app: App, title: str, items: list[MenuItem] | None = None):
        super().__init__(app)
        self.title = title
        self.items: list[MenuItem] = items or []
        self.sel = 0
        self.top = 0
        self.numbered = True

    def draw(self, win, h: int, w: int) -> None:
        if not self.items:
            put(win, 1, 1, "(empty)", attr(C_DIM))
            return
        self.sel = max(0, min(self.sel, len(self.items) - 1))
        if self.sel < self.top:
            self.top = self.sel
        if self.sel >= self.top + h:
            self.top = self.sel - h + 1
        for row in range(h):
            idx = self.top + row
            if idx >= len(self.items):
                break
            item = self.items[idx]
            num = f"{idx + 1}" if self.numbered and idx < 9 else " "
            right = item.right() if item.right else ""
            label = f"{num} {item.label}"
            space = w - len(right) - (2 if right else 1)
            line = label[:space].ljust(space) + (" " + right if right else "") + " "
            if idx == self.sel:
                put(win, row, 0, line[:w], attr(C_SEL, curses.A_BOLD))
            else:
                put(win, row, 0, label[:space])
                if right:
                    a = item.color() if item.color else attr(C_DIM)
                    put(win, row, max(0, w - len(right) - 1), right, a)

    def handle(self, key: int) -> None:
        if not self.items:
            return super().handle(key)
        if key in UP_KEYS:
            self.sel = (self.sel - 1) % len(self.items)
        elif key in DOWN_KEYS:
            self.sel = (self.sel + 1) % len(self.items)
        elif key in PGUP_KEYS:
            self.sel = max(0, self.sel - 5)
        elif key in PGDN_KEYS:
            self.sel = min(len(self.items) - 1, self.sel + 5)
        elif key in ENTER_KEYS:
            self.items[self.sel].action()
        elif self.numbered and ord("1") <= key <= ord("9"):
            idx = key - ord("1")
            if idx < len(self.items):
                self.sel = idx
                self.items[idx].action()
        else:
            super().handle(key)


class TextScreen(Screen):
    """Scrollable, word-wrapped text (messages, logs, help)."""

    hint = "j/k:scroll space:page `:back"

    def __init__(self, app: App, title: str, text: str | Callable[[], str] = "",
                 follow: bool = False):
        super().__init__(app)
        self.title = title
        self._text = text
        self.offset = 0
        self.follow = follow  # keep scrolled to the bottom (live logs)
        self._lines: list[str] = []
        self._width = 0

    def text(self) -> str:
        return self._text() if callable(self._text) else self._text

    def draw(self, win, h: int, w: int) -> None:
        self._lines = wrap(self.text(), max(10, w - 1))
        self._width = w
        max_off = max(0, len(self._lines) - h)
        if self.follow:
            self.offset = max_off
        self.offset = max(0, min(self.offset, max_off))
        for i, line in enumerate(self._lines[self.offset:self.offset + h]):
            put(win, i, 0, line)
        if len(self._lines) > h:
            pct = int(100 * (self.offset + h) / len(self._lines))
            put(win, h - 1, w - 5, f"{min(pct, 100):3d}%", attr(C_DIM))

    def handle(self, key: int) -> None:
        h = self.app.scr.getmaxyx()[0] - 2
        if key in UP_KEYS:
            self.follow = False
            self.offset -= 1
        elif key in DOWN_KEYS:
            self.offset += 1
        elif key in PGUP_KEYS:
            self.follow = False
            self.offset -= max(1, h - 1)
        elif key in PGDN_KEYS:
            self.offset += max(1, h - 1)
        elif key in (ord("g"), curses.KEY_HOME):
            self.follow = False
            self.offset = 0
        elif key in (ord("G"), curses.KEY_END):
            self.offset = 1 << 30
        else:
            super().handle(key)


class Field:
    """One row of a settings form."""

    def __init__(self, label: str, get: Callable[[], str], edit: Callable[[], None],
                 show: Callable[[], bool] | None = None):
        self.label = label
        self.get = get
        self.edit = edit
        self.show = show or (lambda: True)


class FormScreen(Screen):
    hint = "Enter:edit `:back"

    def __init__(self, app: App, title: str, fields: list[Field] | None = None):
        super().__init__(app)
        self.title = title
        self.all_fields: list[Field] = fields or []
        self.sel = 0
        self.top = 0

    @property
    def fields(self) -> list[Field]:
        return [f for f in self.all_fields if f.show()]

    def draw(self, win, h: int, w: int) -> None:
        fields = self.fields
        if not fields:
            return
        self.sel = max(0, min(self.sel, len(fields) - 1))
        if self.sel < self.top:
            self.top = self.sel
        if self.sel >= self.top + h:
            self.top = self.sel - h + 1
        label_w = min(max((len(f.label) for f in fields if not f.label.startswith(">>")),
                          default=8) + 1, w // 2)
        for row in range(h):
            idx = self.top + row
            if idx >= len(fields):
                break
            f = fields[idx]
            val = str(f.get())
            if f.label.startswith(">>"):
                line = f.label
            else:
                line = f.label[:label_w].ljust(label_w) + " " + val
            a = attr(C_SEL, curses.A_BOLD) if idx == self.sel else 0
            put(win, row, 0, line.ljust(w)[:w] if idx == self.sel else line[:w], a)

    def handle(self, key: int) -> None:
        fields = self.fields
        if not fields:
            return super().handle(key)
        if key in UP_KEYS:
            self.sel = (self.sel - 1) % len(fields)
        elif key in DOWN_KEYS:
            self.sel = (self.sel + 1) % len(fields)
        elif key in ENTER_KEYS:
            fields[self.sel].edit()
        else:
            super().handle(key)


class Editor:
    """Modal multi-line text editor with soft wrapping, for message bodies.

    Ctrl-X or Esc finishes (asks to keep or discard changes), Ctrl-G shows help.
    """

    def __init__(self, app: App, title: str, text: str = ""):
        self.app = app
        self.title = title
        self.lines = text.split("\n") if text else [""]
        self.r = 0
        self.c = 0
        self.top = 0  # first visual row shown

    def _visual(self, width: int) -> list[tuple[int, int]]:
        """List of (logical line, start column) for each visual row."""
        rows = []
        for i, line in enumerate(self.lines):
            if not line:
                rows.append((i, 0))
                continue
            for start in range(0, len(line) + 1, width):
                if start == len(line) and start > 0:
                    break
                rows.append((i, start))
            if len(line) % width == 0 and line:
                rows.append((i, len(line)))
        return rows

    def _cursor_visual(self, rows: list[tuple[int, int]], width: int) -> int:
        best = 0
        for idx, (li, start) in enumerate(rows):
            if li == self.r and start <= self.c:
                best = idx
        return best

    def run(self) -> str | None:
        scr = self.app.scr
        curses.curs_set(1)
        original = "\n".join(self.lines)
        try:
            while True:
                h, w = scr.getmaxyx()
                width = max(10, w - 1)
                body_h = h - 2
                rows = self._visual(width)
                cv = self._cursor_visual(rows, width)
                if cv < self.top:
                    self.top = cv
                if cv >= self.top + body_h:
                    self.top = cv - body_h + 1
                scr.erase()
                fill(scr, 0, f" {self.title}  L{self.r + 1}:{self.c + 1}", attr(C_TITLE, curses.A_BOLD))
                for i in range(body_h):
                    vi = self.top + i
                    if vi >= len(rows):
                        break
                    li, start = rows[vi]
                    put(scr, 1 + i, 0, self.lines[li][start:start + width])
                fill(scr, h - 1, " ^X/Esc:done  ^K:cut line  ^G:help", attr(C_HINT))
                _, start = rows[cv]
                try:
                    scr.move(1 + cv - self.top, min(self.c - start, width))
                except curses.error:
                    pass
                scr.refresh()
                try:
                    k = scr.get_wch()
                except curses.error:  # input timeout
                    continue
                if k in ("\x18", "\x1b", "\x13"):  # ^X, Esc, ^S
                    text = "\n".join(self.lines)
                    if text == original:
                        return text
                    choice = self.app.choose("Message body", ["Keep changes", "Keep editing",
                                                              "Discard changes"])
                    curses.curs_set(1)
                    if choice == 0:
                        return text
                    if choice == 2:
                        return None
                    continue
                self._key(k, rows, cv, width)
        finally:
            curses.curs_set(0)

    def _key(self, k, rows, cv, width) -> None:
        line = self.lines[self.r]
        if k in ("\n", "\r") or k == curses.KEY_ENTER:
            self.lines[self.r] = line[: self.c]
            self.lines.insert(self.r + 1, line[self.c:])
            self.r += 1
            self.c = 0
        elif k in ("\x7f", "\b") or k == curses.KEY_BACKSPACE:
            if self.c > 0:
                self.lines[self.r] = line[: self.c - 1] + line[self.c:]
                self.c -= 1
            elif self.r > 0:
                prev = self.lines[self.r - 1]
                self.lines[self.r - 1] = prev + line
                del self.lines[self.r]
                self.r -= 1
                self.c = len(prev)
        elif k == curses.KEY_DC:
            if self.c < len(line):
                self.lines[self.r] = line[: self.c] + line[self.c + 1:]
            elif self.r + 1 < len(self.lines):
                self.lines[self.r] = line + self.lines.pop(self.r + 1)
        elif k == curses.KEY_LEFT:
            if self.c > 0:
                self.c -= 1
            elif self.r > 0:
                self.r -= 1
                self.c = len(self.lines[self.r])
        elif k == curses.KEY_RIGHT:
            if self.c < len(line):
                self.c += 1
            elif self.r + 1 < len(self.lines):
                self.r += 1
                self.c = 0
        elif k in (curses.KEY_UP, curses.KEY_DOWN):
            target = cv + (-1 if k == curses.KEY_UP else 1)
            if 0 <= target < len(rows):
                col = self.c - rows[cv][1]
                li, start = rows[target]
                self.r = li
                self.c = min(start + col, len(self.lines[li]))
        elif k in (curses.KEY_HOME, "\x01"):
            self.c = rows[cv][1]
        elif k in (curses.KEY_END, "\x05"):
            self.c = min(rows[cv][1] + width, len(line))
        elif k == "\x0b":  # ^K cut line
            if len(self.lines) > 1:
                del self.lines[self.r]
                self.r = min(self.r, len(self.lines) - 1)
            else:
                self.lines = [""]
            self.c = 0
        elif k == "\x07":  # ^G help
            self.app.message("Type normally. Enter = new line. Arrows move. "
                             "^A/^E line start/end. ^K deletes the line. "
                             "^X or Esc when finished.", "Editor help")
            curses.curs_set(1)
        elif isinstance(k, str) and (k.isprintable() or k == "\t"):
            ch = "    " if k == "\t" else k
            self.lines[self.r] = line[: self.c] + ch + line[self.c:]
            self.c += len(ch)
