"""The same keys go to the original ded and to this one, and the screens must be the same: the text,
the colors, the place of the cursor. In the end the files must be the same too."""

import json
import os
import random
import re
import select
import shutil
import sys
import time
import unicodedata

import pytest

if sys.platform == "win32":
    pytest.skip("no pty on Windows", allow_module_level=True)

from test_tui import Term  # noqa: E402

ORIGINAL = [sys.executable, "-W", "ignore", "-m", "ded"]


class Session(Term):
    """One of the two programs. The folder has the same name in both, because it is on the screen."""

    def __init__(self, folder, command, args, **kw):
        self.command = command
        self.folder = folder
        self.last = 0
        super().__init__(folder, args, wait=0, **kw)

    def execute(self, args, env):
        env["ESCDELAY"] = "25"
        env.update(LINES=str(self.rows), COLUMNS=str(self.cols))    # curses believes them more than the terminal
        env["PYTHONDONTWRITEBYTECODE"] = "1"
        os.execve(self.command[0], self.command + [str(a) for a in args], env)

    def feed_ready(self):
        got = False
        while select.select([self.fd], [], [], 0)[0]:
            try:
                data = os.read(self.fd, 65536)
            except OSError:
                break
            if not data:
                break
            self.stream.feed(data)
            got = True
        return got

    def picture(self):
        rows = []
        for y in range(self.rows):
            row = self.screen.buffer[y]
            rows.append([(c.data, c.fg, c.bg, c.bold, c.underscore, c.reverse) for c in (row[x] for x in range(self.cols))])
        text = "".join(c[0] for c in rows[0])
        clock = re.search(r"\d\d:\d\d\s*$", text)
        if clock:
            for x in range(clock.start(), self.cols):
                rows[0][x] = ("",) + rows[0][x][1:]
        for row in rows:
            line = "".join(c[0] or "\0" for c in row)
            for found in re.finditer(r"(?<=[/.])2(?!\w)", line):
                row[found.start()] = ("1",) + row[found.start()][1:]
            for found in re.finditer(r"(?<=\.20\d\d )\d\d:\d\d", line):      # a minute has passed between the programs
                for x in range(*found.span()):
                    row[x] = ("",) + row[x][1:]
            # The original leaves a half of a wide character when a window covers the other half
            for x, cell in enumerate(row):
                wide = unicodedata.east_asian_width(cell[0][0]) in "WF" if cell[0] else x == 0 or row[x - 1][0] == " "
                if wide and (not cell[0] or x + 1 == self.cols or row[x + 1][0]):
                    row[x] = (" ",) + cell[1:]
        cursor = None if self.screen.cursor.hidden else (self.screen.cursor.y, self.screen.cursor.x)
        return rows, cursor


def show(picture):
    return "\n".join("".join(c[0] or " " for c in row).rstrip() for row in picture[0])


def difference(mine, original):
    out = []
    for y, (a, b) in enumerate(zip(mine[0], original[0])):
        for x, (p, q) in enumerate(zip(a, b)):
            if p != q:
                out.append("row %d col %d: %r, the original: %r" % (y, x, p, q))
    if mine[1] != original[1]:
        out.append("cursor %r, the original: %r" % (mine[1], original[1]))
    return out


class Pair:
    def __init__(self, tmp_path, files=None, args=(), **kw):
        self.sessions = []
        self.log = []
        self.status, self.changed = None, 0
        for name, command in (("1", [os.environ["DED"]]), ("2", ORIGINAL)):
            folder = tmp_path / name / "folder"
            folder.mkdir(parents=True)
            for file, data in (files or {}).items():
                (folder / file).write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))
                os.utime(folder / file, (1700000000, 1700000000))
            self.sessions.append(Session(folder, command, args, **kw))
        self.same("start")

    def same(self, what, timeout=20):
        """Wait until both screens are the same and stay so."""
        end = time.time() + timeout
        quiet = time.time()
        while True:
            if any([s.feed_ready() for s in self.sessions]):
                quiet = time.time()
            now = time.time()
            if now - quiet > 0.04:
                mine, original = (s.picture() for s in self.sessions)
                status = mine[0][-2], original[0][-2]
                if status != self.status:           # a message is hidden by a key only after 0.3 s
                    self.status, self.changed = status, now
                if mine == original and now - quiet > (0.25 if what == "start" else 0.04):
                    return
                if now - quiet > 2.5 or now > end:
                    break
            select.select([s.fd for s in self.sessions], [], [], 0.02)
        found = difference(mine, original)
        raise AssertionError("after %s\nkeys: %r\n%s\n--- mine\n%s\n--- the original\n%s" % (
            what, self.log, "\n".join(found[:12]), show(mine), show(original)))

    def keys(self, *keys):
        for key in keys:
            self.log.append(key)
            time.sleep(max(0, self.changed + 0.35 - time.time()))
            for s in self.sessions:
                os.write(s.fd, key.encode("utf-8", "surrogateescape"))
            if key == ESC:
                time.sleep(0.1)         # or the next key will be Alt+key
            self.same(repr(key))
        return self

    def files(self, *names):
        for name in names:
            mine, original = (s.folder / name for s in self.sessions)
            assert mine.exists() == original.exists(), name
            if mine.exists():
                assert mine.read_bytes() == original.read_bytes(), name

    def close(self):
        for s in self.sessions:
            if s.exited is None:
                os.kill(s.pid, 9)
                os.waitpid(s.pid, 0)
            os.close(s.fd)


@pytest.fixture
def pair(tmp_path):
    made = []

    def start(files=None, *args, **kw):
        kw["cfg"] = {"spell_check": False, "autocorrect": False, "syntax": False, **kw.get("cfg", {})}
        made.append(Pair(tmp_path / str(len(made)), files, args, **kw))
        return made[-1]
    (tmp_path / "0").mkdir()
    yield start
    for p in made:
        p.close()


TEXT = """# Heading one
Привет, мир! Hello, world.
\tif (a[1] == {b}) return "x";
日本語 text e\u0301 mixed   
\t\tdeep line
back

## Heading two
the quick brown fox jumps over the lazy dog and runs away into the dark forest
зелёный ёж ЁЛКА 12 3 20 1
zeta
Alpha
beta
"""
UP, DOWN, RIGHT, LEFT = "\x1b[A", "\x1b[B", "\x1b[C", "\x1b[D"
HOME, END, PGUP, PGDN, DEL, INS = "\x1b[H", "\x1b[F", "\x1b[5~", "\x1b[6~", "\x1b[3~", "\x1b[2~"
ESC, ENTER, TAB, BACK, F10 = "\x1b", "\r", "\t", "\x7f", "\x1b[21~"
SHIFT = {k: "\x1b[1;2" + k[-1] for k in (UP, DOWN, RIGHT, LEFT, HOME, END)}
ALT_SHIFT = {k: "\x1b[1;4" + k[-1] for k in (UP, DOWN, RIGHT, LEFT)}
CTRL = {k: "\x1b[1;5" + k[-1] for k in (UP, DOWN, RIGHT, LEFT, HOME, END)}


def ctrl(letter):
    return chr(ord(letter) & 31)


@pytest.mark.parametrize("size", [(24, 80), (40, 132), (10, 30), (5, 20)])
@pytest.mark.parametrize("lang", ["en", "ru", "fr"])
def test_every_menu(pair, lang, size):
    p = pair({"a.txt": TEXT.replace("日本語", "wide")}, "a.txt", lang=lang, rows=size[0], cols=size[1])
    p.keys(F10)
    for _menu in range(9):
        p.keys(DOWN, DOWN, UP, UP, UP, PGDN, HOME, END, RIGHT)
    p.keys(LEFT, ESC)


@pytest.mark.parametrize("theme", ["modern", "lexicon", "light", "terminal"])
def test_typing_and_moving(pair, theme):
    p = pair({"a.txt": TEXT}, "a.txt", cfg={"theme": theme, "highlight_line": True, "line_numbers": True})
    p.keys("ы", DOWN, ENTER, "\t", "x", END, LEFT, BACK, DEL, CTRL[RIGHT], CTRL[LEFT], CTRL[END], CTRL[HOME], PGDN, PGUP, INS,
           "abc", INS, ctrl("z"), ctrl("z"), ctrl("y"), "日本語", BACK, SHIFT[LEFT], SHIFT[LEFT], ctrl("x"), ctrl("v"))


def test_dialogs(pair):
    p = pair({"a.txt": TEXT, "b.txt": "second\n"}, "a.txt", "b.txt")
    # Find, find next, find all, replace
    p.keys(ctrl("f"), "o", TAB, " ", TAB, TAB, " ", TAB, TAB, TAB, ENTER, ESC)
    p.keys(ctrl("f"), ctrl("u"), "zeta", ENTER)
    p.keys(CTRL[RIGHT], ctrl("g"), "99999", ENTER, "abc", ENTER, "3:4", ENTER)


def test_file_menu(pair):
    p = pair({"a.txt": TEXT, "b.txt": "second\n"}, "a.txt", "b.txt")
    p.keys("x", ctrl("o"), "nofile", ENTER, ESC, ctrl("n"), "new text", "\x1bOQ", ESC, "\x1bOQ", "new.txt", ENTER)
    p.keys("\x1b[1;2Q", ctrl("u"), "a.txt", ENTER, "n", ESC)
    p.keys(ctrl("w"), ctrl("w"), ESC, ctrl("w"), "n", ctrl("w"))
    p.files("a.txt", "b.txt", "new.txt")


def test_replace(pair):
    p = pair({"a.txt": TEXT}, "a.txt")
    p.keys(ctrl("r"), "e", TAB, "EE", ENTER, ENTER, "y", "n", "y", "a", ctrl("z"), ctrl("z"), "\x1bOQ")
    p.keys(ctrl("r"), "нет такого", ENTER, "l", CTRL[HOME], SHIFT[DOWN], SHIFT[DOWN], ctrl("r"), "[a-z]", TAB, "<$0>", ENTER, "l")
    p.files("a.txt")


def test_blocks(pair):
    p = pair({"a.txt": TEXT}, "a.txt")
    p.keys(DOWN, ALT_SHIFT[RIGHT], ALT_SHIFT[RIGHT], ALT_SHIFT[DOWN], ALT_SHIFT[DOWN], ctrl("c"), ctrl("v"), ctrl("z"))
    p.keys(SHIFT[DOWN], SHIFT[DOWN], TAB, "\x1b[Z", "\x1bc", "\x1bc", "\x1bOP", ESC)
    p.keys(ctrl("a"), "\x1bb", DOWN, DOWN, DOWN, ENTER, "\x1b[14~", "\x1b[15~")


COMMANDS = {
    "file": "new open recent journal open_book read_book save save_as save_all password set_encoding "
        "reload_encoding set_eol insert_file write_block stats export print close quit".split(),
    "edit": "undo redo cut copy paste paste_ring select_all delete_line duplicate line_up line_down delete_eol "
        "trash complete_word insert_datetime symbols toggle_overwrite".split(),
    "search": "find find_next find_prev replace filter goto go_back match_bracket".split(),
    "block": "select_word select_line toggle_column indent unindent upper lower title sentence swapcase sort "
        "sort_rev strip draw_box draw_box2".split(),
    "format": "format_para format_para_justify format_all align_left align_center align_right align_justify "
        "set_margin toggle_wrap toggle_indent set_tab toggle_expand plain_letters toggle_autocorrect "
        "autocorrect_list".split(),
    "view": "toggle_numbers toggle_curline toggle_ws toggle_bold toggle_margin toggle_ruler toggle_fkeys "
        "draw_mode theme toggle_mouse cursor_shape toggle_backup toggle_autosave toggle_session toggle_word_wrap "
        "toggle_syntax syntax_lang toggle_fold fold_all language".split(),
    "window": "next_doc prev_doc window_list split other_pane compare".split(),
    "tools": "spell_check toggle_spell spell_languages macro_record macro_play macro_play_n find_all "
        "find_results toggle_bookmark next_bookmark prev_bookmark bookmark_list clear_bookmarks sum_block calc "
        "hex_view hex_open features keybindings settings_file".split(),
    "help": "help about".split(),
}
MENUS = list(COMMANDS)
NOT_YET = set("""open_book read_book export print toggle_autocorrect autocorrect_list toggle_syntax syntax_lang compare
              spell_check toggle_spell spell_languages sum_block calc hex_view hex_open quit about keybindings""".split())


@pytest.mark.parametrize("answer", ["", "1", "a"])
@pytest.mark.parametrize("menu", MENUS)
def test_every_command(pair, menu, answer):
    """Every line of the menu with Enter, first with a block and then without it."""
    p = pair({"a.txt": TEXT.replace("日本語", "wide"), "b.txt": "second\n" * 30}, "a.txt", "b.txt", lang={"": "en", "1": "ru", "a": "fr"}[answer],
             cfg={"autosave": False, "journal": True})
    here = MENUS.index(menu)
    for i, command in enumerate(COMMANDS[menu]):
        if command in NOT_YET:
            continue
        p.keys(CTRL[HOME] + SHIFT[DOWN] * 2 + SHIFT[RIGHT], F10 + RIGHT * here + DOWN * i, ENTER)
        if answer:
            p.keys(answer, ENTER)
        p.keys(ESC, ESC, ESC)
    p.files("a.txt", "b.txt", "a.txt~")


# Not here: what does not exist yet and what shows the time
KEYS = [UP, DOWN, RIGHT, LEFT, HOME, END, PGUP, PGDN, DEL, INS, ESC, ENTER, TAB, BACK, *SHIFT.values(), *CTRL.values(),
        *ALT_SHIFT.values(), "\x1b[Z", "\x1bOS", "\x1b[17~", "\x1b[19~", "\x1b[20~", "\x1b[24~", "\x1b[1;3A", "\x1b[1;3B",
        *(ctrl(c) for c in "acdefgklnorvwxyz]\\"), "\x1bu", "\x1bl", "\x1bc", "\x1b[1;5Q", "\x1b[6;3~", "\x1b[5;3~", "\x1bm",
        "\x1bp", "\x1bz", ctrl("t"), ctrl("b"), "\x1b[3;5~", "\x1b[2;3~", "\x1b/", "\x1b[19;5~", ctrl("u"), "\x1b-", "\x1b_",
        "\x1b[1;5F", "\x1b[1;5H", "\x1b[15;2~"]
WORDS = ["a", "o", "e", " ", "y", "n", "the", "Привет", "е\u0301", "(", "}", "1", "5", "# ", "- ", "\t", "«", "x y"]


def play(p, seed, count):
    rnd = random.Random(seed)
    for _i in range(count):
        p.keys(rnd.choice(WORDS if rnd.random() < 0.3 else KEYS))


@pytest.mark.parametrize("seed", range(int(os.environ.get("DED_FUZZ_FIRST", 0)), int(os.environ.get("DED_FUZZ_FIRST", 0)) +
                                       int(os.environ.get("DED_FUZZ") or 6)))
def test_random_keys(pair, seed):
    rnd = random.Random(seed)
    names = ["modern", "lexicon", "light", "terminal"]
    cfg = {"theme": rnd.choice(names), "journal": rnd.random() < 0.5, "autosave": False}
    for name in ["line_numbers", "highlight_line", "show_margin", "ruler", "word_wrap", "show_whitespace", "expand_tabs",
                 "auto_indent", "auto_wrap", "backup"]:
        cfg[name] = rnd.random() < 0.5
    size = rnd.choice([(24, 80), (12, 40), (30, 100), (8, 60)])
    # The original leaves halves of wide characters on the screen
    p = pair({"a.txt": TEXT.replace("日本語", "wide"), "b.txt": "second\n" * 30}, *["a.txt", "b.txt"][:rnd.randrange(1, 3)],
             lang=rnd.choice(["en", "ru", "fr"]), rows=size[0], cols=size[1], cfg=cfg)
    play(p, seed, 60)
    p.files("a.txt", "b.txt")
