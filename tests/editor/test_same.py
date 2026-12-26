"""The same keys go to the original ded and to this one, and the screens must be the same: the text,
the colors, the place of the cursor. In the end the files must be the same too."""

import os
import random
import re
import sys
import time
import unicodedata

import pytest
from pyte.graphics import FG_BG_256

from original_on_windows import stand_ins
from test_tui import WINDOWS, Term



def simpler(text):
    """The original cannot show wide characters and marks over letters on Windows: what comes after them is
    in a wrong place."""
    return text.replace("日本語", "wide").replace("\u0301", "") if WINDOWS else text


SWAPPED = {"red": "blue", "blue": "red", "brown": "cyan", "cyan": "brown", "brightred": "brightblue",
           "brightblue": "brightred", "brightbrown": "brightcyan", "brightcyan": "brightbrown"}
ORIGINAL = [sys.executable, "-W", "ignore"]
ORIGINAL += [os.path.join(os.path.dirname(os.path.abspath(__file__)), "original_on_windows.py")] if WINDOWS else ["-m", "ded"]


def brighter(color):
    """The color with the bit for bright ones, as PDCurses does it also with the colors after the first 16."""
    if color in FG_BG_256[16:]:
        return FG_BG_256[(FG_BG_256.index(color, 16)) | 8]
    return color if color.startswith("bright") else "bright" + color


class Session(Term):
    """One of the two programs. The folder has the same name in both, because it is on the screen."""

    def __init__(self, folder, command, args, **kw):
        self.command = command
        self.folder = folder
        self.last = 0
        self.ended = False
        super().__init__(folder, args, wait=0, **kw)

    def environment(self):
        env = {"ESCDELAY": "25", "PYTHONDONTWRITEBYTECODE": "1"}
        if not WINDOWS:
            env.update(LINES=str(self.rows), COLUMNS=str(self.cols))    # curses believes them more than the terminal
        return env

    def send(self, key):
        if sys.platform == "darwin" and self.command == ORIGINAL:   # its curses asks for the old codes of the mouse
            key = re.sub("\x1b\\[<(\\d+);(\\d+);(\\d+)([Mm])", lambda m: "\x1b[M" + "".join(
                chr(32 + n) for n in (int(m[1]) if m[4] == "M" else 3, int(m[2]), int(m[3]))), key)
        if WINDOWS:
            key = stand_ins(key) if self.command == ORIGINAL else key
        self.transmit(key)

    def feed_ready(self):
        got = False
        while data := self.receive():
            self.stream.feed(data)
            got = True
        self.ended = self.ended or data is None
        return got

    def look(self, cell):
        """PDCurses on Windows takes red for blue among the first 16 colors and black for the color of the
        console, exchanges the colors itself for reverse video, and takes another color for bold letters."""
        front, back, bold, reverse, underline = cell.fg, cell.bg, cell.bold, cell.reverse, cell.underscore
        if WINDOWS:
            underline = underline and front in FG_BG_256    # with the first 16 colors it does not always come
            if self.command == ORIGINAL:
                front, back = SWAPPED.get(front, front), SWAPPED.get(back, back)
            front, back = "white" if front == "default" else front, "black" if back == "default" else back
            if bold:
                front, bold = brighter(front), False
            if reverse:
                front, back, reverse = back, front, False
        return front, back, bold, underline, reverse

    def picture(self):
        if self.ended:          # what is left on the screen belongs to the shell
            return [], None
        rows = []
        for y in range(self.rows):
            row = self.screen.buffer[y]
            rows.append([(c.data, *self.look(c)) for c in (row[x] for x in range(self.cols))])
        text = "".join(c[0] for c in rows[0])
        clock = re.search(r"\d\d:\d\d\s*$", text)
        if clock:
            for x in range(clock.start(), self.cols):
                rows[0][x] = ("",) + rows[0][x][1:]
        for row in rows:
            # Characters that do not exist yet: the original leaves their places empty
            row[:] = [(" ",) + c[1:] if c[0] and unicodedata.category(c[0][0]) == "Cn" else c for c in row]
            line = "".join(c[0][:1] or "\0" for c in row)
            for found in re.finditer(r"(?<=[/\\.])2(?!\w)", line):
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


# A busy machine may need this long to begin with a key; until then both screens are the same too
QUIET = 0.15 if os.environ.get("CI") else 0.04


class Pair:
    def __init__(self, tmp_path, files=None, args=(), **kw):
        self.sessions = []
        self.log = []
        self.status, self.changed = None, 0
        for name, command in (("1", [os.environ["DED"]]), ("2", ORIGINAL)):
            folder = tmp_path / name / "a/b/c/d/e/f/g/h" / "folder"
            for made in ("data", "state"):      # or one of the programs may be the first to make them
                (folder / made).mkdir(parents=True)
            for file, data in (files or {}).items():
                (folder / file).write_bytes(data if isinstance(data, bytes) else simpler(data).encode("utf-8"))
                os.utime(folder / file, (1700000000, 1700000000))
            self.sessions.append(Session(folder, command, args, **kw))
        self.same("start")

    def same(self, what, timeout=20):
        """Wait until both screens are the same and stay so."""
        end = time.monotonic() + timeout
        quiet = time.monotonic()
        while True:
            if any([s.feed_ready() for s in self.sessions]):
                quiet = time.monotonic()
            now = time.monotonic()
            if now - quiet > 0.04:
                mine, original = (s.picture() for s in self.sessions)
                if WINDOWS:     # the original breaks characters after the first 65536 into halves
                    for y, row in enumerate(original[0]):
                        if any("\ufffd" in c[0] for c in row):
                            mine[0][y:y + 1] = [row]
                status = mine[0][-2:-1], original[0][-2:-1]
                if status != self.status:           # a message is hidden by a key only after 0.3 s
                    self.status, self.changed = status, now
                if mine == original and now - quiet > (0.25 if what == "start" else QUIET):
                    return
                if now - quiet > 1 and "[Errno " in show(original) and "no such file" in show(mine).lower():
                    return              # the number of the error is not shown here
                if now - quiet > 8 or now > end:
                    break
            time.sleep(0.01)
        found = difference(mine, original)
        raise AssertionError("after %s\nkeys: %r\n%s\n--- mine\n%s\n--- the original\n%s" % (
            what, self.log, "\n".join(found[:12]), show(mine), show(original)))

    def keys(self, *keys):
        for key in filter(None, map(simpler, keys)):
            self.log.append(key)
            time.sleep(max(0, self.changed + (0.6 if os.environ.get("CI") else 0.35) - time.monotonic()))
            for s in self.sessions:
                s.send(key)
            if key == ESC:
                time.sleep(0.5 if os.environ.get("CI") else 0.1)    # or the next key will be Alt+key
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
            s.look_at_exit()
            if s.exited is None:
                s.kill()
            s.close()


@pytest.fixture
def pair(tmp_path):
    made = []

    def start(files=None, *args, **kw):
        kw["cfg"] = {"spell_check": False, **kw.get("cfg", {})}      # the dictionaries take the original seconds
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


PROGRAM = """#!/usr/bin/env python3
# A comment, привет
import os
@decorator
class Name(Base):
\tdef method(self, x=0x1F, y="str\\"ing", z='a'):
        return f"{x}" + str(12.5e3) if x else None    # end
""" + "x = '" + "long line " * 60 + "'\n"
PAGE = "# Heading\n\nSome *text* with `code` and [link](http://a.b) and **bold**.\n\n- item\n> quote\n```\nx\n```\n## Two\ntext\n"


@pytest.mark.parametrize("theme", ["modern", "lexicon", "light", "terminal"])
def test_colors_of_programs(pair, theme):
    p = pair({"a.py": PROGRAM, "b.md": PAGE, "c.json": '{"a": [1, true, "x"], "b": null}\n'}, "a.py", "b.md", "c.json",
             cfg={"theme": theme, "highlight_line": True, "word_wrap": theme == "light"})
    p.keys(DOWN, DOWN, END, " 'x", SHIFT[LEFT], SHIFT[LEFT], CTRL[END], UP, END, HOME, "\x1b2", DOWN, DOWN, DOWN, "\x1b[1;5Q")
    p.keys("\x1b3", END, "\x1b1", F10 + RIGHT * 5 + DOWN * COMMANDS["view"].index("syntax_lang"), ENTER, HOME, ENTER)
    p.keys(F10 + RIGHT * 5 + DOWN * COMMANDS["view"].index("syntax_lang"), ENTER, DOWN, DOWN, DOWN, ENTER)
    p.keys("\x1b[1;2Q", ctrl("u"), "new.sql", ENTER, CTRL[HOME], "select ")


def test_very_long_lines(pair):
    """Only the visible part of them is colored."""
    p = pair({"a.py": "s = 'word' + 12; " * 900 + "\n" + "if x: " * 2000, "b.txt": "word, wrod. " * 900}, "a.py", "b.txt")
    p.keys(END, *[CTRL[LEFT]] * 5, HOME, *[CTRL[RIGHT]] * 30, DOWN, END, "x", "\x1b2", END, "\x1b1")
    p.keys(F10 + RIGHT * 5 + DOWN * COMMANDS["view"].index("toggle_word_wrap"), ENTER, CTRL[HOME], CTRL[END], PGUP)


def test_autocorrect(pair):
    p = pair({"a.txt": ""}, "a.txt", lang="ru")
    p.keys(*'он сказал: "сдесь" -- это. вообщем - да! teh end. ')
    p.keys(ENTER, *"i dont", ENTER, *"and 'so' ", ctrl("z"), ctrl("z"), "\x1bOQ")
    p.keys(F10 + RIGHT * 4 + DOWN * COMMANDS["format"].index("autocorrect_list"), ENTER, CTRL[END], "qq=Quick", "\x1bOQ", ctrl("w"))
    p.keys(*"qq qQ ", "\x1bOQ")
    p.files("a.txt", "cfg/ded/autocorrect.txt")


def test_spelling(pair):
    text = "The colr of teh sky is blu.\nПревет, мир! Кто-то пишет слово-ашибка.\nfine line\nun mott français\nword wrod's ending\n"
    p = pair({"a.txt": text}, "a.txt", cfg={"spell_check": True, "highlight_line": True})
    p.keys(DOWN, END, " ещщё", DOWN, DOWN, SHIFT[DOWN], ESC, "x", UP)
    p.keys(F10 + RIGHT * 5 + DOWN * COMMANDS["view"].index("toggle_word_wrap"), ENTER, ctrl("n"), "wrod")
    p.keys(F10 + RIGHT * 7 + DOWN * COMMANDS["tools"].index("toggle_spell"), ENTER)


def test_calculator(pair):
    calc = "\x1b="
    p = pair({"a.txt": "12*3 + 4 =\n2^64\nprice: 200 + 10%\n5, 6.5 and 1 000\n1/0\n"}, "a.txt")
    p.keys(END, calc, DOWN, HOME, SHIFT[END], calc, "c", calc, ENTER, DOWN, END, calc, ENTER, DOWN, END, calc, ctrl("u"), *"7*8")
    p.keys("=", LEFT, UP, ENTER, "+", "1", TAB, TAB, ESC, calc, UP, UP, DOWN, "\x1b[3~", BACK, "(", "=", ")", "n", ESC)
    p.keys(DOWN, SHIFT[END], calc)


def test_calculator_in_a_small_window(pair):
    p = pair({"a.txt": "\n"}, "a.txt", rows=12, cols=40)
    p.keys("\x1b=", "2+", ENTER, ENTER, "2+3", ENTER, ENTER, "\x1b=", UP, ENTER, "c", ESC)


def test_hex_view(pair):
    data = bytes(range(256)) * 20 + "Привет, DE AD".encode()
    p = pair({"a.bin": data, "b.txt": TEXT}, "b.txt", "a.bin")
    p.keys("h", DOWN, PGDN, END, HOME, "\x1b[18~", "0xFE FF", ENTER, "\x1b[1;2R", "g", "1F0h", ENTER, "g", "zz", ENTER, ESC)
    p.keys("\x1b[18~", "Привет", ENTER, "\x1b[18~", "nothing", ENTER, ESC, ESC, "\x1b[1;5R", RIGHT, PGDN, ESC, "x", "\x1b[1;5R", ESC)
    p.keys(ctrl("o"), "a.bin", ENTER, "c", ctrl("o"), "a.bin", ENTER, "t", PGDN)


STORY = "".join("<p>%s</p>" % ("Мы стояли в местечке, and the night was dark %d. " % i * (i % 7 + 1)) for i in range(40))
BOOK = """<?xml version="1.0" encoding="utf-8"?><FictionBook xmlns:l="http://www.w3.org/1999/xlink"><description><title-info>
<author><first-name>Александр</first-name><last-name>Пушкин</last-name></author><book-title>Повести</book-title></title-info></description>
<body><epigraph><p>Эпиграф к книге, который не помещается в одну строку страницы.</p><text-author>Автор</text-author></epigraph>
<section><title><p>Выстрел</p></title><section><title><p>Глава I</p></title>%s</section></section>
<section><title><p>Метель</p><p>продолжение</p></title><p>Слово needle 日本語 é здесь.</p><subtitle>* * *</subtitle>
<poem><stanza><v>На берегу пустынных волн</v><v>Стоял он, дум великих полн</v></stanza></poem>%s</section>
<section>%s</section></body></FictionBook>""" % (STORY, STORY, STORY[:900] + "</p>")


@pytest.mark.parametrize("size", [(24, 80), (40, 132), (10, 30), (5, 20)])
@pytest.mark.parametrize("theme", ["modern", "terminal"])
def test_reading(pair, theme, size):
    p = pair({"book.fb2": BOOK}, "book.fb2", lang="ru", rows=size[0], cols=size[1], cfg={"theme": theme})
    p.keys(RIGHT, " ", ENTER, LEFT, BACK, "т", "з", END, RIGHT, HOME, LEFT, "j", PGDN, "+", "+", "-", "-", "-", "1", "2", "2", "0")
    p.keys("g", "3", ENTER, "п", "50%", ENTER, "g", "x", ENTER, ESC, "g", "999", ENTER, "g", ESC, "g", "-5", ENTER, "g", "120%", ENTER)
    p.keys(TAB, DOWN, ENTER, "c", "Мет", ENTER, "t", ESC, "/", "NEEDLE", ENTER, ".", "Мы Стояли", ENTER, "N", "N", "[1;2R")
    p.keys("/", "нет такого", ENTER, ENTER, "f", "дум", ENTER, "N", "h", ESC, ESC, "text", ESC)


def test_reading_goes_on_from_the_same_place(pair):
    p = pair({"book.fb2": BOOK, "a.txt": TEXT * 9, "b.md": PAGE * 5, "c.html": "<title>T</title><h1>A</h1><p>one<h1>B</h1>two" + STORY},
             "-r", "a.txt", "book.fb2", "b.md", lang="fr", rows=30, cols=100)
    p.keys("j", RIGHT, "q", RIGHT, RIGHT, "-", "q", RIGHT, "q")
    menu = F10 + DOWN * COMMANDS["file"].index("open_book")
    p.keys(menu, ENTER, "book.fb2", ENTER, "2", RIGHT, ESC, ctrl("o"), "book.fb2", ENTER, "й")
    p.keys(menu, ENTER, "c.html", ENTER, RIGHT, "q", menu, ENTER, "none.fb2", ENTER, ESC, ESC)
    p.keys(ctrl("o"), "a.txt", ENTER, "[1;2R", RIGHT, ESC, "changed ", "[1;2R", "q", ctrl("n"), "[1;2R", ENTER, "new", "[1;2R", ESC)
    p.files("cfg/ded/config.json")


def test_reading_with_the_mouse(pair):
    p = pair({"book.fb2": BOOK}, "book.fb2", rows=30, cols=120, cfg={"mouse": True})
    for key in ["[<0;90;9M[<0;90;9m", "[<65;50;9M", "[<65;50;9M", "[<64;50;9M", "[<0;60;9M[<0;60;9m", "[<0;3;9M[<0;3;9m"]:
        p.keys(key)


def test_export_and_print(pair):
    p = pair({"a.txt": TEXT, "b.html": "<p>x"}, "a.txt", "b.html", lang="ru")
    export = F10 + DOWN * COMMANDS["file"].index("export")
    p.keys(export, ENTER, ENTER, ENTER, export, ENTER, DOWN, ENTER, ENTER, export, ENTER, DOWN, DOWN, ENTER, ENTER)
    p.keys(SHIFT[DOWN], SHIFT[DOWN], export, ENTER, ENTER, ENTER, "n", ESC, export, ENTER, ENTER, ENTER, UP, LEFT, ENTER, export, ENTER, END, ENTER, ENTER)
    p.keys(ENTER, ctrl("p"), "2", ENTER, ENTER, "2", export, ENTER, ENTER, ENTER, ctrl("n"), "x", export, ENTER, ENTER, ENTER, ctrl("p"), "0", ENTER, ESC)
    p.files("a.html", "a.rtf", "b.html", "b-export.html", "document.html")


def test_comparing(pair):
    left = "same\n" * 5 + "the quick brown fox\nremoved\n" + "same too\n" * 30 + "\ttab end\nlast\n"
    right = "same\n" * 5 + "the quack brown box!\n" + "same too\n" * 30 + "\ttab the end " + "long " * 40 + "\nadded\nlast\n"
    menu = F10 + RIGHT * 6 + DOWN * COMMANDS["window"].index("compare")
    p = pair({"a.txt": left, "b.txt": right}, "-d", "a.txt", "b.txt", cfg={"line_numbers": True})
    p.keys(DOWN, DOWN, RIGHT, RIGHT, RIGHT, LEFT, TAB, PGDN, PGUP, END, UP, HOME, "n", "p", ENTER)
    p.keys("changed ", menu, ENTER, TAB, ENTER, menu, DOWN, ENTER, "a.txt", ENTER, ESC, ctrl("w"), menu, "b.txt", ENTER, TAB, ENTER)


def test_dialogs(pair):
    p = pair({"a.txt": TEXT, "b.txt": "second\n"}, "a.txt", "b.txt")
    # Find, find next, find all, replace
    p.keys(ctrl("f"), "o", TAB, " ", TAB, TAB, " ", TAB, TAB, TAB, ENTER, ESC)
    p.keys(ctrl("f"), ctrl("u"), "zeta", ENTER)
    p.keys(CTRL[RIGHT], ctrl("g"), "99999", ENTER, "abc", ENTER, "3:4", ENTER)


def test_opening_a_file_again_in_a_split_window(pair):
    """It takes the place of an empty new text in both halves and goes back to the remembered line."""
    p = pair({"a.txt": "line\n" * 60}, "a.txt", rows=12, cols=40)
    p.keys(CTRL[END], ctrl("w"), "\x1c", ctrl("o"), "a.txt", ENTER, UP)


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
    p.keys(ctrl("a"), "\x1bb", DOWN, DOWN, DOWN, ENTER, "\x1bOS", "\x1b[15~")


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
DIFFERENT = {"quit", "about"}  # nothing to compare after it; other versions of other libraries


@pytest.mark.parametrize("answer", ["", "1", "a"])
@pytest.mark.parametrize("menu", MENUS)
def test_every_command(pair, menu, answer):
    """Every line of the menu with Enter, first with a block and then without it."""
    p = pair({"a.txt": TEXT.replace("日本語", "wide"), "b.txt": "second\n" * 30}, "a.txt", "b.txt", lang={"": "en", "1": "ru", "a": "fr"}[answer],
             cfg={"autosave": False, "journal": True})
    here = MENUS.index(menu)
    for i, command in enumerate(COMMANDS[menu]):
        if command in DIFFERENT or (command in ("hex_open", "open_book") and answer):    # "[Errno 2]" is not shown here
            continue
        p.keys(CTRL[HOME] + SHIFT[DOWN] * 2 + SHIFT[RIGHT], F10 + RIGHT * here + DOWN * i, ENTER)
        if answer:
            p.keys(answer, ENTER)
        p.keys(ESC, ESC, ESC)
    p.files("a.txt", "b.txt", "a.txt~")


@pytest.mark.parametrize("lang", ["ru", "fr"])
def test_name_of_an_encoding_in_other_languages(pair, lang):
    p = pair({"a.txt": TEXT.replace("日本語", "wide")}, "a.txt", lang=lang, cfg={"autosave": False, "journal": True})
    for command in ("reload_encoding", "set_encoding"):
        p.keys(F10 + DOWN * COMMANDS["file"].index(command) + ENTER, HOME + DOWN, ENTER)
        assert "BOM" in show(p.sessions[0].picture())
    p.keys(F10 + DOWN * COMMANDS["file"].index("stats") + ENTER, ESC)


# Not here: what does not exist yet and what shows the time
KEYS = [UP, DOWN, RIGHT, LEFT, HOME, END, PGUP, PGDN, DEL, INS, ESC, ENTER, TAB, BACK, *SHIFT.values(), *CTRL.values(),
        *ALT_SHIFT.values(), "\x1b[Z", "\x1bOS", "\x1b[17~", "\x1b[19~", "\x1b[20~", "\x1b[24~", "\x1b[1;3A", "\x1b[1;3B",
        *(ctrl(c) for c in "acdefgklnorvwxyz]\\"), "\x1bu", "\x1bl", "\x1bc", "\x1b[1;5Q", "\x1b[6;3~", "\x1b[5;3~", "\x1bm",
        "\x1bp", "\x1bz", ctrl("t"), ctrl("b"), "\x1b[3;5~", "\x1b[2;3~", "\x1b/", "\x1b[19;5~", ctrl("u"), "\x1b-", "\x1b_",
        "\x1b[1;5F", "\x1b[1;5H", "\x1b[15;2~"]
WORDS = ["a", "o", "e", " ", "y", "n", "the", "Привет", "е\u0301", "(", "}", "1", "5", "# ", "- ", "\t", "«", "x y"]


def menu_line(rnd):
    """A random command, except for the suggestions of the spelling: they are of another library."""
    menu = rnd.choice(MENUS)
    i = rnd.choice([i for i, command in enumerate(COMMANDS[menu]) if command not in DIFFERENT | {"spell_check"}])
    return F10 + RIGHT * MENUS.index(menu) + DOWN * i + ENTER


def play(p, seed, count):
    rnd = random.Random(seed)
    for _i in range(count):
        if any(s.ended for s in p.sessions):
            return
        if rnd.random() < 0.15:
            p.keys(menu_line(rnd))
            continue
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
    size = rnd.choice([(24, 80), (12, 40), (30, 100), (11, 60)])      # in fewer lines the cursor of a dialog is elsewhere
    # The original leaves halves of wide characters on the screen
    p = pair({"a.txt": TEXT.replace("日本語", "wide"), "b.txt": "second\n" * 30}, *["a.txt", "b.txt"][:rnd.randrange(1, 3)],
             lang=rnd.choice(["en", "ru", "fr"]), rows=size[0], cols=size[1], cfg=cfg)
    play(p, seed, 60)
    p.files("a.txt", "b.txt")
