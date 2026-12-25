"""End-to-end checks: a real ded process in a pseudo-terminal, the screen parsed by pyte.

Windows has no pseudo-terminal, so these tests are skipped there.
"""

import os
import select
import signal
import struct
import sys
import time

import pytest

import pyte  # noqa: E402
if sys.platform == "win32":
    pytest.skip("no pty on Windows", allow_module_level=True)

import curses  # noqa: E402
import fcntl  # noqa: E402
import pty  # noqa: E402
import termios  # noqa: E402


F2, F10 = "\x1bOQ", "\x1b[21~"
ESC, ENTER, DOWN, UP, HOME, END = "\x1b", "\r", "\x1b[B", "\x1b[A", "\x1b[H", "\x1b[F"
ALT_X = "\x1bx"
LEFT, RIGHT = "\x1b[D", "\x1b[C"


class Screen(pyte.Screen):
    """pyte does not know the commands that scroll the text (SU and SD), jump over tabs (CHT and CBT)
    and repeat a character (REP). It depends on the version of curses which of them the original uses."""

    last = " "

    def draw(self, data):
        self.last = data[-1:] or self.last
        super().draw(data)

    def restore_cursor(self):
        """pyte moves the cursor into the part of the screen that scrolls."""
        margins, self.margins = self.margins, None
        super().restore_cursor()
        self.margins = margins

    def repeat(self, n=1):
        self.draw(self.last * (n or 1))

    def tabs_forward(self, n=1):
        for _i in range(n or 1):
            self.tab()

    def tabs_back(self, n=1):
        for _i in range(n or 1):
            self.cursor.x = max((x for x in self.tabstops if x < self.cursor.x), default=0)

    def _scroll(self, n, line, move):
        x, y = self.cursor.x, self.cursor.y
        self.cursor.y = line
        for _i in range(n or 1):
            move()
        self.cursor.x, self.cursor.y = x, y

    def scroll_up(self, n=1):
        self._scroll(n, self.margins.bottom if self.margins else self.lines - 1, self.index)

    def scroll_down(self, n=1):
        self._scroll(n, self.margins.top if self.margins else 0, self.reverse_index)


class Stream(pyte.ByteStream):
    csi = dict(pyte.ByteStream.csi, S="scroll_up", T="scroll_down", I="tabs_forward", Z="tabs_back", b="repeat")
    events = pyte.ByteStream.events | {"scroll_up", "scroll_down", "tabs_forward", "tabs_back", "repeat"}


class Term:
    def __init__(self, tmp_path, args, rows=24, cols=80, lang="en", term="xterm-256color", cfg=None,
                 wait=1.5):
        self.rows, self.cols = rows, cols
        cfgdir = tmp_path / "cfg" / "ded"
        cfgdir.mkdir(parents=True, exist_ok=True)
        conf = {"language": lang, "restore_session": False}
        conf.update(cfg or {})
        import json
        (cfgdir / "config.json").write_text(json.dumps(conf), encoding="utf-8")
        env = dict(os.environ, TERM=term, LANG="C.UTF-8", LC_ALL="C.UTF-8",
                   XDG_CONFIG_HOME=str(tmp_path / "cfg"), XDG_STATE_HOME=str(tmp_path / "state"),
                   XDG_DATA_HOME=str(tmp_path / "data"), TMPDIR=str(tmp_path / "tmp"))
        (tmp_path / "tmp").mkdir(exist_ok=True)     # the journal skips temporary files
        env.pop("WAYLAND_DISPLAY", None)
        env.pop("DISPLAY", None)
        env.pop("LINES", None)
        env.pop("COLUMNS", None)
        env["PATH"] = str(tmp_path / "no programs")     # tests that run together would share the clipboard
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            # Before the program starts, or it may see another size first
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
            os.chdir(str(tmp_path))
            signal.signal(signal.SIGHUP, signal.SIG_DFL)    # "nohup pytest" ignores it, and so would ded
            self.execute(args, env)
        self.screen = Screen(cols, rows)
        self.stream = Stream(self.screen)
        self.exited = None
        self.pump(wait)

    def execute(self, args, env):
        os.execve(os.environ["DED"], ["ded"] + [str(a) for a in args], env)

    def pump(self, t=0.25):
        end = time.time() + t
        while time.time() < end:
            r, _w, _x = select.select([self.fd], [], [], 0.02)
            if r:
                try:
                    data = os.read(self.fd, 65536)
                except OSError:
                    break
                if not data:
                    break
                self.stream.feed(data)
        if self.exited is None:
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.exited = status

    def settle(self):
        """Read the rest of a screen that has arrived only in part: until 0.15 s of silence."""
        end = time.time() + 5
        while time.time() < end and select.select([self.fd], [], [], 0.15)[0]:
            self.pump(0.05)
            if self.exited is not None:
                break

    def keys(self, *seq, wait=0.25):
        for s in seq:
            os.write(self.fd, s.encode("utf-8"))
            self.pump(wait)
        return self

    def text(self):
        return "\n".join(line.rstrip() for line in self.screen.display)

    def wait_for(self, needle, timeout=20.0):
        end = time.time() + timeout
        while time.time() < end:
            if needle in self.text():
                self.settle()
                return True
            self.pump(0.1)
        raise AssertionError("%r not on screen:\n%s" % (needle, self.text()))

    def _buttons(self):
        """The look of each button of the question on the screen: the chosen one differs."""
        for y, line in enumerate(self.screen.display):
            if "[ " in line and " ]" in line:
                row = self.screen.buffer[y]
                return [(row[x].fg, row[x].bg, row[x].reverse) for x in range(self.cols)
                        if row[x].data == "[" and row[x + 1].data == " "]
        return []

    def _press_until(self, key, done):
        end = time.time() + 30
        while time.time() < end:
            self.keys(key, wait=0.1)
            again = time.time() + 2
            while time.time() < again:
                if done():
                    return
                self.pump(0.05)
        raise AssertionError("the question does not take keys:\n" + self.text())

    def answer(self, key, needle):
        """Answer a question that appeared by itself. ded drops keys until there is 0.25 s of
        silence, and on a busy machine nobody knows when that is over. So an arrow key is pressed
        until it moves the choice, and back again: from then on ded takes every key."""
        end = time.time() + 20
        while len(set(self._buttons())) != 2 and time.time() < end:
            self.pump(0.05)
        first = self._buttons()
        assert len(set(first)) == 2, "no question:\n" + self.text()
        self._press_until(RIGHT, lambda: len(set(self._buttons())) == 2 and self._buttons() != first)
        self._press_until(LEFT, lambda: self._buttons() == first)
        self.keys(key)
        self.wait_for(needle)

    def alive(self):
        self.pump(0.05)
        return self.exited is None

    def kill(self, number=9):
        """Kill the program and read what is left: on macOS it does not end before that."""
        os.kill(self.pid, number)
        end = time.time() + 20
        while self.exited is None and time.time() < end:
            self.pump(0.02)
        assert self.exited is not None, "still running:\n" + self.text()

    def quit(self):
        if self.exited is None:
            self.keys(ALT_X, wait=0.2)
            end = time.time() + 20          # slow machines: wait for exit or the question
            while self.exited is None and "Save changes" not in self.text() and time.time() < end:
                self.pump(0.1)
            if self.exited is None and "Save changes" in self.text():
                self.keys("n", wait=0.2)
        end = time.time() + 20
        while self.exited is None and time.time() < end:
            self.pump(0.1)
        if self.exited is None:
            self.kill()
            raise AssertionError("ded did not exit:\n" + self.text())
        os.close(self.fd)
        assert os.WIFEXITED(self.exited) and os.WEXITSTATUS(self.exited) == 0, self.exited


@pytest.fixture
def term(tmp_path):
    made = []

    def start(*args, **kw):
        t = Term(tmp_path, list(args), **kw)
        made.append(t)
        return t
    yield start
    for t in made:
        if t.exited is None:
            try:
                t.kill()
            except OSError:         # the test has closed the terminal
                pass


def test_start_type_save_quit(term, tmp_path):
    f = tmp_path / "a.txt"
    t = term(f)
    t.wait_for("a.txt")
    t.keys("Привет, мир! ", "日本語 ", "ü")
    t.wait_for("Привет, мир!")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "Привет, мир! 日本語 ü"


@pytest.mark.parametrize("lang,title", [("en", "File"), ("ru", "Файл"), ("fr", "Fichier")])
def test_every_menu_opens(term, tmp_path, lang, title):
    t = term(tmp_path / "m.txt", lang=lang)
    t.wait_for(title)
    t.keys(F10)
    for _i in range(9):
        t.keys("\x1b[C")          # right through all the menus
        assert t.alive()
    t.keys(ESC, ESC)
    t.quit()


def test_cp1251_roundtrip(term, tmp_path):
    f = tmp_path / "w.txt"
    f.write_bytes("Строка в Windows-1251\r\nвторая\r\n".encode("cp1251"))
    t = term(f)
    t.wait_for("Строка в Windows-1251")
    t.keys(END, " ok", F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_bytes() == "Строка в Windows-1251 ok\r\nвторая\r\n".encode("cp1251")


def test_autocorrect_and_calc(term, tmp_path):
    f = tmp_path / "c.txt"
    t = term(f)
    t.keys('teh "end" -- ok. next', ENTER, "12*3+4 =", "\x1b=")
    t.wait_for("12*3+4 = 40")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "The “end” — ok. Next\n12*3+4 = 40"


def test_hex_view_of_binary_file(term, tmp_path):
    f = tmp_path / "b.bin"
    f.write_bytes(bytes(range(256)))
    t = term(f)
    t.wait_for("binary")
    t.keys("h")
    t.wait_for("00000010  10 11 12")
    t.keys(ESC)
    t.quit()


def test_log_file_gets_timestamp(term, tmp_path):
    f = tmp_path / "log.txt"
    f.write_text(".LOG\nentry\n", encoding="utf-8")
    t = term(f)
    t.wait_for(time.strftime("%d.%m.%Y"))
    t.keys(F2)
    t.quit()
    assert f.read_text(encoding="utf-8").startswith(".LOG\nentry\n")


@pytest.mark.parametrize("size", [(12, 40), (16, 60), (6, 20), (50, 200)])
def test_small_and_large_screens(term, tmp_path, size):
    rows, cols = size
    t = term(tmp_path / "s.txt", rows=rows, cols=cols, cfg={"ruler": True, "word_wrap": True})
    t.keys("text " * 30, F10, DOWN, DOWN, ESC, ESC, "\x1bt", ESC)
    assert t.alive()
    t.quit()


@pytest.mark.parametrize("termname", ["xterm", "vt100", "linux", "screen-256color", "tmux-256color"])
def test_terminal_types(term, tmp_path, termname):
    t = term(tmp_path / "t.txt", term=termname)
    t.keys("Ёлка", F10, ESC, ESC)
    t.wait_for("Ёлка")
    t.quit()


def test_show_invisible_characters(term, tmp_path):
    f = tmp_path / "inv.txt"
    f.write_text("a\u00a0b\u200bc\td\nend\n", encoding="utf-8")
    t = term(f)
    t.wait_for("end")
    assert "a\u00a0b\u2666c" in t.text() or "a b\u2666c" in t.text()   # zero-width always marked
    t.keys("\x1b[19;5~")                      # Ctrl+F8
    t.wait_for("a\u00b0b\u2666c\u2192")
    t.wait_for("end\u00b6")
    t.wait_for("U+0061")
    t.keys("\x1b[19;5~")
    t.wait_for("Invisible characters: hidden")
    assert "\u00b6" not in t.text()
    t.quit()


@pytest.mark.parametrize("theme", ["modern", "lexicon", "light"])
def test_no_cells_in_terminal_default_color(term, tmp_path, theme):
    """Every cell is painted in the theme's colors, also after menus open and close."""
    f = tmp_path / "c.txt"
    f.write_text("hello\tworld\n" * 40, encoding="utf-8")
    t = term(f, cfg={"theme": theme})
    t.wait_for("hello")

    def holes():
        return [(y, x) for y in range(t.screen.lines) for x in range(t.screen.columns)
                if t.screen.buffer[y][x].bg == "default" and not t.screen.buffer[y][x].reverse]

    def check():
        # a slow machine sends the screen in parts; a cell that ded never paints stays a hole
        end = time.time() + 20
        while holes() and time.time() < end:
            t.pump(0.1)
        assert not holes(), (holes()[:5], t.text())

    check()
    t.keys(F10)
    for _i in range(9):
        t.keys("\x1b[C", wait=0.1)
        check()
    t.keys(ESC, ESC, "\x14", ESC, "\x1b[1;5R", ESC)       # symbol table, hex view
    check()
    t.quit()


def test_styled_letters_and_no_bold(term, tmp_path):
    f = tmp_path / "chat.txt"
    f.write_text("\U0001d5ea\U0001d5f5\U0001d5ee\U0001d601 you need\nplain\n", encoding="utf-8")
    t = term(f, cfg={"theme": "lexicon"})
    t.wait_for("What you need")                # styled letters shown as ordinary ones
    assert not any(ch.bold for row in t.screen.buffer.values() for ch in row.values())
    t.quit()


LONG = ("Мы стояли в местечке. Жизнь армейского офицера известна. Утром ученье, манеж; "
        "обед у полкового командира или в трактире; вечером пунш и карты. ") * 3

FB2 = """<?xml version="1.0" encoding="windows-1251"?>
<FictionBook xmlns="http://www.gribuser.ru/xml/fictionbook/2.0" xmlns:l="http://www.w3.org/1999/xlink">
 <description><title-info>
  <author><first-name>Александр</first-name><last-name>Пушкин</last-name></author>
  <book-title>Повести</book-title>
  <coverpage><image l:href="#cover.jpg"/></coverpage>
 </title-info></description>
 <body>
  <title><p>Александр Пушкин</p><p>Повести</p></title>
  <epigraph><p>Эпиграф к книге.</p><text-author>Автор эпиграфа</text-author></epigraph>
  <section><title><p>Выстрел</p></title>
   <section><title><p>Глава I</p></title>
    <p>%(long)s</p>
    <image l:href="#pic1.png"/>
    <empty-line/><empty-line/><empty-line/>
    <p>Второй абзац со сноской<a l:href="#n1" type="note">1</a>.</p>
    <subtitle>* * *</subtitle>
    <p><image l:href="#pic2.png"/></p>
    <poem><stanza><v>На берегу пустынных волн</v><v>Стоял он, дум великих полн</v></stanza>
          <stanza><v>И вдаль глядел.</v></stanza></poem>
   </section>
   <section><title><p>Глава II</p></title><p>Короткая глава.</p></section>
  </section>
  <section><title><p>Метель</p></title><p>Текст &amp; метели.</p></section>
 </body>
 <body name="notes"><section id="n1"><title><p>1</p></title><p>Текст сноски.</p></section></body>
 <binary id="pic1.png" content-type="image/png">iVBORw0KGgo=</binary>
</FictionBook>
""" % {"long": LONG}


def test_reading_mode(term, tmp_path):
    f = tmp_path / "book.fb2"
    f.write_bytes(FB2.encode("cp1251"))
    t = term(f, rows=30, cols=120)
    t.wait_for("Page 1-2 of")                       # opens as a book, two-page spread
    assert "Пушкин" in t.text() and "Повести" in t.text()
    t.keys("\x1b[C")                                # next spread
    t.wait_for("Page 3-4 of")
    t.keys("\t")                                    # contents
    t.wait_for("Contents")
    t.keys("Мет", "\r")                             # filter and jump to "Метель"
    t.wait_for("Текст & метели.")
    t.keys("/", "сноски", "\r")
    t.wait_for("Текст сноски.")
    t.wait_for("Page 5 of")                         # the bottom line is drawn last
    page = [l for l in t.text().split("\n") if "Page" in l][0]
    t.keys(ESC)                                     # back to the editor
    t.wait_for("Untitled")
    t.keys("\x1bOR")                                # F3: open the same book again
    t.wait_for("Open file")
    t.keys(str(f), "\r")
    t.wait_for(page.split("%")[0].strip())          # the place is remembered
    t.keys(ESC)
    t.quit()


def test_read_text_file_as_book(term, tmp_path):
    f = tmp_path / "story.txt"
    f.write_bytes(("Глава 1\r\n\r\n" + "Длинный абзац текста книги. " * 40).encode("cp1251"))
    t = term(f, cols=80)
    t.wait_for("Глава 1")
    t.keys("\x1b[1;2R")                             # Shift+F3: read as a book
    t.wait_for("Page 1 of")
    t.keys("\x1b[C")
    t.wait_for("Длинный абзац")
    t.keys(ESC)
    t.quit()


def test_fast_typed_macro_keeps_all_keys(term, tmp_path):
    f = tmp_path / "m.txt"
    t = term(f, cfg={"autocorrect": False})
    t.keys("\x1bm")
    t.keys("abcdef\x1bm")                           # all in one go, as with key repeat
    t.wait_for("Macro recorded: 6 keys")
    t.keys("\x1bp", F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "abcdefabcdef"


def test_soft_wrap_column_after_typing(term, tmp_path):
    f = tmp_path / "w.txt"
    f.write_text("0123456789\n" * 4, encoding="utf-8")
    t = term(f, cfg={"word_wrap": True, "autocorrect": False})
    t.keys(DOWN, "abcde", DOWN, "X", F2)            # X goes under the end of what was typed
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8").split("\n")[2] == "01234X56789"


def test_replace_all_from_the_middle_goes_around_once(term, tmp_path):
    f = tmp_path / "r.txt"
    f.write_text("a a a a\na\n", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False})
    t.keys("\x1b[C" * 3, "\x12", "a", "\t", "aa", ENTER)     # Ctrl+R from the middle of the line
    t.wait_for("How to replace?")
    t.keys("a")
    t.wait_for("Replace this occurrence?")
    t.keys("y", "a")
    t.wait_for("Replaced: 5")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "aa aa aa aa\naa\n"


def test_enter_opens_the_file_picked_in_the_list(term, tmp_path):
    (tmp_path / "docs").mkdir()
    for name in ("report1.txt", "report2.txt"):
        (tmp_path / "docs" / name).write_text("text of " + name, encoding="utf-8")
    t = term(tmp_path / "docs" / "report1.txt")
    t.keys("\x1bOR", "rep", DOWN, ENTER)
    t.wait_for("text of report2.txt")
    t.quit()


def test_save_asks_when_the_file_changed_on_disk(term, tmp_path):
    f = tmp_path / "c.txt"
    f.write_text("one\n", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False})
    t.keys("x")
    f.write_text("from another program\n", encoding="utf-8")
    os.utime(str(f), (1, 1))
    t.keys(F2, wait=0.1)
    t.wait_for("Save anyway")
    t.keys("n")
    assert f.read_text(encoding="utf-8") == "from another program\n"
    t.wait_for("Keep mine")
    t.answer("k", "Your text is kept")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "xone\n"


@pytest.mark.parametrize("sig", ["SIGHUP", "SIGTERM"])
def test_closed_terminal_window_keeps_unsaved_text(term, tmp_path, sig):
    f = tmp_path / "h.txt"
    f.write_text("start\n", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False})
    t.keys("unsaved ")
    t.wait_for("unsaved start")
    os.kill(t.pid, getattr(signal, sig))
    end = time.time() + 20
    while t.exited is None and time.time() < end:
        t.pump(0.1)
    assert t.exited is not None
    assert f.read_text(encoding="utf-8") == "start\n"
    t = term(f, cfg={"autocorrect": False})
    t.wait_for("Restore it?")
    t.answer("y", "unsaved start")
    t.quit()


def test_paste_into_an_open_menu_is_ignored(term, tmp_path):
    t = term(tmp_path / "p.txt")
    t.keys(F10, "\x1b[200~pasted\x1b[201~", ESC, ESC)
    assert t.alive()                                # DED_DEBUG: an error would end the editor
    assert "pasted" not in t.text()
    t.quit()


# ---------------------------------------------------------------- 0.6
CTRL_U, ALT_MINUS, SHIFT_F8, ALT_EQ = "\x15", "\x1b-", "\x1b[19;2~", "\x1b="


def click(t, y, x):
    """Left button at screen cell (y, x), counted from 0, in the form this terminal uses."""
    curses.setupterm("xterm-256color", os.open(os.devnull, os.O_WRONLY))
    if (curses.tigetstr("kmous") or b"").endswith(b"<"):
        t.keys("\x1b[<0;%d;%dM\x1b[<0;%d;%dm" % (x + 1, y + 1, x + 1, y + 1))
    else:
        t.keys("\x1b[M" + chr(32) + chr(33 + x) + chr(33 + y) + "\x1b[M" + chr(35) + chr(33 + x) + chr(33 + y))


def at(t, needle):
    for y, line in enumerate(t.screen.display):
        if needle in line:
            return y, line.index(needle)
    raise AssertionError("%r not on screen:\n%s" % (needle, t.text()))


def test_filter_edit_and_show_all(term, tmp_path):
    f = tmp_path / "f.txt"
    f.write_text("apple 1\npear 2\napple 3\n", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False, "spell_check": False})
    t.keys(CTRL_U)
    t.wait_for("Show only lines with")
    t.keys("apple", ENTER)
    t.wait_for("SHOWN: 2 of 4")
    assert "pear" not in t.text()
    t.keys(DOWN, "x")
    t.wait_for("xapple 3")
    t.keys("\x1b[1;3A")                              # Alt+Up would cross the hidden line
    t.wait_for("Some lines are hidden")
    t.keys(ESC)
    t.wait_for("pear 2")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "apple 1\npear 2\nxapple 3\n"


def test_fold_by_key_and_open_by_mouse(term, tmp_path):
    f = tmp_path / "f.md"
    f.write_text("# One\ntext one\n# Two\ntext two\n", encoding="utf-8")
    t = term(f, cfg={"spell_check": False})
    t.keys(DOWN, ALT_MINUS)
    t.wait_for("+1")
    assert "text one" not in t.text() and "text two" in t.text()
    click(t, *at(t, "►"))
    t.wait_for("text one")
    t.keys("\x1b_")
    t.wait_for("Sections folded: 2")
    assert "text" not in t.text().split("Sections")[0]
    t.quit()


def test_deleted_line_comes_back(term, tmp_path):
    f = tmp_path / "f.txt"
    f.write_text("one\ntwo\nthree\n", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False})
    t.keys("\x0b", "later ", SHIFT_F8)               # Ctrl+K, then edit
    t.wait_for("f.txt:1  one")
    t.keys(ENTER)
    t.wait_for("Put back")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "one\nlater two\nthree\n"


@pytest.mark.parametrize("size", [(24, 80), (16, 60), (24, 120)])
def test_compare_two_files(term, tmp_path, size):
    a, b = tmp_path / "a.txt", tmp_path / "b.txt"
    a.write_text("same\nold words\nend\n", encoding="utf-8")
    b.write_text("same\nnew words\nend\nmore\n", encoding="utf-8")
    t = term("-d", a, b, rows=size[0], cols=size[1], cfg={"autocorrect": False})
    t.wait_for("Difference 1 of 2")
    assert "old words" in t.text() and "new words" in t.text()
    t.keys("\x1b[C")
    t.wait_for("Difference 2 of 2")
    t.keys("\x1b[D", "\t", ENTER)                    # edit the right side at the first difference
    t.wait_for("File")
    t.keys("X", F2)
    t.wait_for("Saved")
    t.quit()
    assert b.read_text(encoding="utf-8") == "same\nXnew words\nend\nmore\n"


def test_calculator_window_by_mouse(term, tmp_path):
    f = tmp_path / "c.txt"
    # loading the dictionaries keeps Python busy for a second, and curses merges the clicks
    # that arrive meanwhile
    t = term(f, cfg={"autocorrect": False, "spell_check": False})
    t.keys(ALT_EQ)
    t.wait_for("Esc close")                         # the last thing drawn
    for label, expr in (("  7  ", "= 7 "), ("  ×  ", " 7× "), ("  8  ", " 7×8 "), ("  =  ", "7×8 =")):
        y, x = at(t, label)
        click(t, y, x + 2)
        t.wait_for(expr)
    t.wait_for("= 56")
    click(t, *at(t, "Ins insert"))
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "56"


@pytest.mark.parametrize("size,termname", [((24, 80), "linux"), ((24, 80), "vt100"), ((16, 50), "xterm-256color"),
                                           ((10, 40), "xterm-256color")])
def test_calculator_on_other_screens(term, tmp_path, size, termname):
    t = term(tmp_path / "c.txt", rows=size[0], cols=size[1], term=termname)
    t.keys(ALT_EQ, "2", "+", "3", ENTER)
    t.wait_for("5")
    t.keys(ESC, ESC)
    t.quit()


def test_switched_off_feature_leaves_menu_and_key(term, tmp_path):
    t = term(tmp_path / "s.txt", cfg={"filter": False, "calc_buttons": False})
    t.keys(CTRL_U)
    t.wait_for("not assigned")
    t.keys("\x1bs")
    t.wait_for("Replace...")
    assert "Show only" not in t.text()
    t.keys(ESC, ALT_EQ)
    t.wait_for("Expression")
    t.keys(ESC)
    t.quit()


def test_journal_is_off_by_default(term, tmp_path):
    t = term(tmp_path / "s.txt")
    t.keys("text", F2)
    t.wait_for("Saved")
    t.keys("\x1bf")
    t.wait_for("Recent files")
    assert "Journal" not in t.text()
    t.keys(ESC)
    t.quit()
    assert not (tmp_path / "state" / "ded" / "journal").exists()


@pytest.mark.parametrize("size", [(24, 80), (12, 40)])
def test_journal_opens_a_file_again(term, tmp_path, size):
    a, b = tmp_path / "alpha.txt", tmp_path / "beta.txt"
    t = term(a, b, rows=size[0], cols=size[1], cfg={"journal": True})
    for _i in range(2):
        t.keys("text", F2)
        t.wait_for("Saved")
        t.keys("\x17")                      # Ctrl+W: close the window
    b.unlink()
    t.keys("\x1bf", "j")
    t.wait_for("alpha.txt")
    t.wait_for("(no file)")
    t.keys("beta", ENTER)
    t.wait_for("File not")
    assert not b.exists()
    t.keys("\x1bf", "j", "alph", ENTER)
    t.wait_for("Opened")
    t.keys("\x1bf", "j", "\x1b[3~")
    t.wait_for("[All]" if size[1] < 60 else "[ All ]")
    t.keys("a")
    t.wait_for("The journal")
    t.quit()


@pytest.mark.skipif(sys.platform == "darwin", reason="file names are always UTF-8 there")
def test_file_name_that_is_not_utf8(term, tmp_path):
    name = os.fsdecode(os.fsencode(str(tmp_path)) + b"/caf\xe9.txt")
    t = term(name, cfg={"journal": True})
    t.keys("text", F2)
    t.wait_for("Saved")
    t.keys("\x1bf", "j")
    t.wait_for("txt")
    t.keys(ESC)
    t.quit()
    assert os.path.exists(name)
    assert (tmp_path / "cfg" / "ded" / "state.json").exists()


# ---------------------------------------------------------------- 0.7.1
def test_starting_with_a_folder_shows_its_files(term, tmp_path):
    (tmp_path / "docs").mkdir()
    (tmp_path / "docs" / "one.txt").write_text("text of one", encoding="utf-8")
    t = term("docs")
    t.wait_for("one.txt")
    t.keys("one", ENTER)
    t.wait_for("text of one")
    t.quit()


@pytest.mark.skipif(not os.path.exists("/proc/self/mem"), reason="needs a file that cannot be read")
def test_starting_with_an_unreadable_file(term):
    t = term("/proc/self/mem")
    t.wait_for("Cannot open file")
    t.keys(ENTER)
    t.wait_for("Untitled")
    t.quit()


def test_ask_each_stays_inside_the_block(term, tmp_path):
    f = tmp_path / "r.txt"
    f.write_text("cat\ncat\ncat\ncat\n", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False})
    t.keys(DOWN, "\x1b[1;2B", "\x1b[1;2B", "\x12")         # Shift+Down twice, Ctrl+R
    t.wait_for("Replace with")
    t.keys("cat", "\t", "dog", ENTER)
    t.wait_for("How to replace?")
    t.keys("a")
    t.wait_for("Replace this occurrence?")
    t.keys("y")
    t.wait_for("Replace this occurrence?")
    t.keys("y")
    t.wait_for("Replaced: 2")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "cat\ndog\ndog\ncat\n"


def test_block_that_cannot_be_written_leaves_the_old_file(term, tmp_path):
    f = tmp_path / "w.txt"
    f.write_bytes("Привет, как дела у вас сегодня\r\n".encode("cp1251"))
    old = tmp_path / "old.txt"
    old.write_text("precious", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False})
    t.wait_for("CP1251")
    t.keys("日", "\x01", F10, "w")                         # select all, File -> Write block
    t.wait_for("Write block to file")
    t.keys("old.txt", ENTER)
    t.wait_for("File exists")
    t.keys("r")
    t.wait_for("Error")
    t.keys(ENTER)
    t.quit()
    assert old.read_text(encoding="utf-8") == "precious"


def test_macro_stops_when_nothing_is_found(term, tmp_path):
    f = tmp_path / "m.txt"
    f.write_text("a1 a2 a3\n", encoding="utf-8")
    t = term(f, cfg={"autocorrect": False})
    t.keys("\x06", "zz", ENTER)                          # a search that finds nothing
    t.wait_for("Not found")
    t.keys("\x1bm", "\x1b[18;2~", "x", "\x1bm")            # record: find next, type x
    t.wait_for("Macro recorded")
    t.keys("\x1bp")
    t.wait_for("Not found")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "xa1 a2 a3\n"


def test_suggestion_that_reads_like_a_command(term, tmp_path):
    f = tmp_path / "s.txt"
    f.write_text("Stpo now\n", encoding="utf-8")
    t = term(f)
    t.keys("\x1b[18;5~")
    t.wait_for("Not in dictionary", timeout=30)
    t.wait_for("Stop")
    t.keys(ENTER)                                       # the first one is "Stop"
    t.wait_for("Stop now", timeout=10)
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "Stop now\n"


def test_settings_file_with_a_mistake(term, tmp_path):
    t = term(tmp_path / "cfg" / "ded" / "config.json")
    t.wait_for("language")
    t.keys("x", F2)
    t.wait_for("There is a mistake")
    t.keys(ENTER, "\x7f", F2)
    t.wait_for("Settings applied")
    t.quit()


def _mouse(button, x, y, up=False):
    """A mouse event as this terminal type reports it. button: 0 left, 32 left while moving,
    64 and 65 the wheel."""
    curses.setupterm("xterm-256color", 1)
    if (curses.tigetstr("kmous") or b"").endswith(b"<"):
        return "\x1b[<%d;%d;%d%s" % (button, x, y, "m" if up else "M")
    return "\x1b[M" + chr(32 + (3 if up else button)) + chr(32 + x) + chr(32 + y)


def test_drag_past_the_bottom_scrolls(term, tmp_path):
    f = tmp_path / "d.txt"
    f.write_text("".join("line %d\n" % i for i in range(1, 60)), encoding="utf-8")
    t = term(f, cfg={"spell_check": False})
    t.keys(_mouse(0, 8, 5), *[_mouse(32, 8, 23 + i % 2) for i in range(6)], wait=0.1)
    t.keys(_mouse(0, 8, 24, up=True))
    t.wait_for("line 25")
    t.wait_for("Block:")
    t.quit()


def test_wheel_scrolls_a_wrapped_paragraph_by_rows(term, tmp_path):
    f = tmp_path / "p.txt"
    f.write_text("\n".join(" ".join("w%d_%d" % (p, i) for i in range(200)) for p in range(5)), encoding="utf-8")
    t = term(f, cfg={"spell_check": False, "word_wrap": True})
    t.wait_for("w0_0 ")
    t.keys(_mouse(65, 8, 5))
    t.pump(0.5)
    assert "w0_0 " not in t.text() and "w0_60 " in t.text() and "w3_0 " not in t.text()
    t.quit()


def test_new_file_that_another_program_created_meanwhile(term, tmp_path):
    f = tmp_path / "n.txt"
    t = term(f, cfg={"autocorrect": False})
    t.keys("mine")
    f.write_text("theirs", encoding="utf-8")
    t.keys(F2)
    t.wait_for("Save anyway")
    t.keys("n")
    t.quit()
    assert f.read_text(encoding="utf-8") == "theirs"


@pytest.mark.skipif(os.geteuid() == 0, reason="root may write to any file")
def test_write_protected_file_asks_first(term, tmp_path):
    f = tmp_path / "ro.txt"
    f.write_text("text\n", encoding="utf-8")
    f.chmod(0o444)
    t = term(f, cfg={"autocorrect": False})
    t.keys("x", F2)
    t.wait_for("is write-protected")
    t.keys("n")
    assert f.read_text(encoding="utf-8") == "text\n"
    t.keys(F2)
    t.wait_for("is write-protected")
    t.keys("y")
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "xtext\n"


def _resize(t, rows, cols):
    fcntl.ioctl(t.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
    t.screen.resize(rows, cols)
    t.pump(0.3)


def test_long_menu_in_a_window_that_becomes_taller(term, tmp_path):
    t = term(tmp_path / "a.txt", rows=10, cols=80)
    t.keys("\x1bt", END)
    t.wait_for("Settings file")
    assert "Check spelling" not in t.text()
    _resize(t, 50, 80)
    t.wait_for("Check spelling")
    t.keys(ESC)
    t.quit()


def test_list_in_a_tiny_window(term, tmp_path):
    t = term(tmp_path / "a.txt")
    t.keys("\x1b0")
    _resize(t, 3, 15)
    t.keys(DOWN, "\x1b[6~", "\x1b[5~")
    _resize(t, 24, 80)
    t.wait_for("Windows")
    t.keys(ESC)
    t.quit()
