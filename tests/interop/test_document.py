"""Random editing: after every command the document is the same as in the original ded.

For a longer search: DED_FUZZ=5000 python -m pytest test_document.py
"""

import json
import os
import random
import re
import sys
import unicodedata

import pytest

from conftest import OUT
from ded import boxdraw, buffer, outline, textutil
from ded.document import Document, Settings, _case
from ded.trash import Trash

ROUNDS = int(os.environ.get("DED_FUZZ", "0")) or 150
FIRST = int(os.environ.get("DED_FUZZ_FIRST", "0"))
PIECES = ["", " ", "  ", "\t", "a", "слово", "два слова", "x\ty", "日本語", "e\u0301", "10\u00a0000", "\u2009", "\u3000",
          "# title", "## part", "─┼║", "(a[b]{c})", "ß", "ŉ", "İ", "\x0c", "\x85", "\u2028", "\r", "\udc98", "\ud83d",
          "\U0001f600", "\x00", "end.", "foo", "foobar", "-- x", "«q»", "don't", "𝗯𝗼", "Глава 1", "ὈΔΥΣΣΕΎΣ", "\u200b",
          "    ", "```", "1.2 Name", "IV.", "ВВЕДЕНИЕ", "ǆ", "Σ.", "\u0345", "ﬁ"]
CASES = ["upper", "lower", "title", "sentence", "swap"]
ALIGNMENTS = ["left", "center", "right", "justify"]
STYLES = [None, "markdown", "python"]
KINDS = {"lines": 0, "block": 1, "column": 2}


def points(text):
    return [ord(ch) for ch in text]


class Clock:
    def __init__(self):
        self.now = 0.0

    def monotonic(self):
        return self.now


def selected(d):
    try:
        return points(d.sel_text()[0])
    except IndexError:          # the original fails if every line of the selection is hidden
        return []


def random_line(rnd):
    return "".join(rnd.choice(PIECES) for _i in range(rnd.randrange(5)))


def random_text(rnd, lines=12):
    return "\n".join(random_line(rnd) for _i in range(rnd.randrange(1, lines)))


class Pair:
    """Runs commands on the original and writes them down for this program."""

    def __init__(self, rnd, clock):
        self.rnd = rnd
        self.clock = clock
        self.trash = Trash()
        self.settings = {"tab_width": rnd.choice([2, 4, 8]), "expand_tabs": rnd.random() < 0.5,
                         "auto_indent": rnd.random() < 0.8, "right_margin": rnd.choice([10, 30]),
                         "auto_wrap": rnd.random() < 0.3}
        self.d = Document(buffer.Buffer(), Settings(trash=self.trash, **self.settings))
        self.d.lang = rnd.choice(STYLES)
        self.text = random_text(rnd)
        self.d.buf.set_text(self.text)
        self.steps = []
        self.states = [self.state()]

    def state(self):
        d = self.d
        return {
            "text": points(d.buf.text()), "cursor": list(d.cursor), "virtual_x": d.vx(),
            "anchor": list(d.anchor) if d.anchor is not None else None, "column": d.colsel,
            "selected": selected(d), "size": self.size(),
            "marks": sorted(d.buf.marks), "spots": [list(s) for s in d.buf.spots],
            "filter": [int(h != 0) for h in d.buf.filter.rows] if d.buf.filter is not None else None,
            "folds": list(d.buf.folds.rows) if d.buf.folds is not None else None,
            "modified": d.buf.modified, "blocked": d.blocked, "overwrite": d.overwrite,
            "trash": [[points(t), KINDS[k], w[w.rindex(":"):]] for t, k, w in self.trash.items],
            "statistics": list(d.stats()), "word": points(d.word_at_cursor()),
        }

    def size(self):
        if not self.d.has_sel():
            return None
        return list(self.d.sel_size()) if selected(self.d) else [1, 0]

    def do(self, name, arguments, action):
        wait = self.rnd.choice([100, 100, 100, 4000])
        self.clock.now += wait / 1000
        self.d.blocked = False      # the original resets it only now and then
        result = action(self.d)
        self.steps.append([wait, name, arguments])
        self.states.append({**self.state(), "result": result})
        if name not in ("backspace", "erase_right"):
            del self.states[-1]["blocked"]
        return result

    def script(self):
        return json.dumps({"settings": self.settings, "text": points(self.text),
                           "style": STYLES.index(self.d.lang), "steps": self.steps}).encode()


# ------------------------------------------------------------------ commands
def plain(name, original=None):
    """A command without arguments and result."""
    def run(_rnd, p):
        p.do(name, [], lambda d: getattr(d, original or name)() and None)
    return run


def set_cursor(rnd, p):
    r, c = rnd.randrange(len(p.d.lines) + 1), rnd.randrange(30)
    p.do("set_cursor", [r, c], lambda d: d.set_cursor(r, c))


def number(name, original, choices):
    def run(rnd, p):
        n = rnd.choice(choices)
        p.do(name, [n], lambda d: getattr(d, original)(n) and None)
    return run


def pattern(rnd):
    query, regex = rnd.choice([("foo", False), ("o", False), ("(о)|(в)", True), (r"\s+", True), ("$", True),
                               ("x*", True), (".", False), ("СЛОВО", False), (r"\w+", True), ("", False),
                               (r"\b", True), ("(?<=o)o|b(?=a)", True), (r"[^\W\d_]+", True), ("ß", False)])
    case, word = rnd.random() < 0.5, rnd.random() < 0.3
    return [points(query), case, word, regex], Document.make_pattern(query, case, word, regex)


def find(rnd, p):
    query, compiled = pattern(rnd)
    backward, wrap = rnd.random() < 0.4, rnd.random() < 0.8
    p.do("find", [query, backward, wrap], lambda d: {False: 0, True: 1, "wrapped": 2}[d.find(compiled, backward, wrap)])
    if rnd.random() < 0.5:
        new = rnd.choice(["", "new\nline", "\\n"])
        p.do("replace_current", [query, points(new)], lambda d: d.replace_current(compiled, new, query[3]))


def replace_all(rnd, p):
    query, compiled = pattern(rnd)
    new = rnd.choice(["", "o", "new\nline", "a\\nb"] + ([r"\g<0>\g<0>"] if query[3] else []))
    inside = rnd.random() < 0.5
    p.do("replace_all", [query, points(new), inside], lambda d: d.replace_all(compiled, new, query[3], inside))


def type_(rnd, p):
    ch = rnd.choice("aя .日\t\u0301")
    p.do("type", [points(ch)], lambda d: d.type_char(ch))


def delete_selection(_rnd, p):
    def run(d):
        d._begin()
        d.delete_sel()
        d._end()
    p.do("erase_selection", [], run)


def paste(rnd, p):
    text = random_text(rnd, 4)
    if p.d.buf.filter is None and rnd.random() < 0.4:
        p.do("paste_column", [points(text)], lambda d: d.paste(text, True))
    else:
        p.do("insert_text", [points(text)], lambda d: d.paste(text))


def set_text(rnd, p):
    lines = list(p.d.lines)
    if rnd.random() < 0.7:
        a, b = sorted(rnd.randrange(len(lines) + 1) for _i in range(2))
        lines[a:b] = random_text(rnd, 4).split("\n")[rnd.randrange(2):]
    text = "\n".join(lines)
    p.do("set_text", [points(text)], lambda d: d.set_text(text))


def draw(rnd, p):
    side, style = rnd.randrange(4), rnd.choice([0, 1, 2, None])
    for _i in range(rnd.randrange(1, 4)):
        p.do("draw", [side, style], lambda d: d.draw_move(side, style))


def flip(d):
    d.overwrite = not d.overwrite


def choice(name, names, original):
    def run(rnd, p):
        i = rnd.randrange(len(names))
        p.do(name, [i], lambda d: getattr(d, original)(names[i]) and None)
    return run


MOVES = [set_cursor, plain("move_left"), plain("move_right"), plain("move_home"), plain("move_end"),
         plain("move_word_left"), plain("move_word_right"), plain("move_to_start", "move_doc_start"),
         plain("move_to_end", "move_doc_end"), number("move_paragraph", "move_para", [1, -1]),
         number("move_vertically", "move_vert", [-3, -1, 0, 1, 2]), number("go_to_line", "goto_line", [-1, 1, 3, 99]),
         lambda _rnd, p: p.do("match_bracket", [], lambda d: bool(d.match_bracket()))]
SELECT = [plain("select_all"), plain("select_word"), plain("select_line"), plain("clear_selection", "clear_sel")]
EDITS = {
    "indent": number("indent", "indent", [1, -1]),
    "format": number("format_paragraph", "format_paragraph", [True, False]),
    "format_all": number("format_all", "format_all", [True, False]),
    "align": choice("align", ALIGNMENTS, "align"),
    "move_lines": number("move_lines", "move_lines", [1, -1]),
    "sort": number("sort_lines", "sort_lines", [True, False]),
    "strip": lambda _rnd, p: p.do("strip_trailing", [], lambda d: d.strip_trailing()),
    "type": type_,
    "newline": plain("newline"),
    "backspace": plain("backspace"),
    "delete": plain("erase_right", "delete"),
    "delete_selection": delete_selection,
    "tab": plain("tab"),
    "word_left": plain("erase_word_left", "delete_word_left"),
    "word_right": plain("erase_word_right", "delete_word_right"),
    "to_end": plain("erase_to_line_end", "delete_to_eol"),
    "delete_line": lambda _rnd, p: p.do("erase_line", [], lambda d: points(d.delete_line())),
    "duplicate": plain("duplicate"),
    "case": choice("change_case", CASES, "change_case"),
    "plain": lambda _rnd, p: p.do("plain_letters", [], lambda d: d.plain_letters()),
    "paste": paste,
    "find": find,
    "replace": replace_all,
    "box": lambda rnd, p: box(rnd.choice([1, 2]), p),
    "draw": draw,
    "set_text": set_text,
    "overwrite": lambda _rnd, p: p.do("overwrite", [], flip),
    "bookmark": lambda _rnd, p: p.do("bookmark", [], lambda d: d.buf.marks.add(d.r)),
}
# ded does not offer these while lines are hidden
ALL_LINES = {"format", "format_all", "move_lines", "sort", "box", "draw"}


def box(style, p):
    p.do("draw_box", [style], lambda d: bool(d.draw_box(style)))


def select(rnd, p):
    p.do("clear_selection", [], lambda d: d.clear_sel())
    rnd.choice(MOVES)(rnd, p)
    p.do("reveal", [], lambda d: d.reveal())
    column = rnd.random() < 0.4
    p.do("start_selection", [column], lambda d: d.start_sel(column))
    if column and rnd.random() < 0.5:
        number("move_vertically", "move_vert", range(-3, 4))(rnd, p)
        number("move_virtually", "move_virtual", range(-5, 12))(rnd, p)
    else:
        rnd.choice(MOVES)(rnd, p)
        p.do("reveal", [], lambda d: d.reveal())


def hide(rnd, p):
    x = rnd.random()
    if x < 0.04 and p.d.buf.folds is None:
        query = rnd.choice(["o", "а", "^$", "."])
        without = rnd.random() < 0.3
        p.do("filter_lines", [[points(query), True, False, True], without],
             lambda d: d.set_filter(re.compile(query), without))
    elif x < 0.08:
        p.do("show_all", [], lambda d: d.show_all())
    elif x < 0.12 and p.d.buf.filter is None:
        p.do("fold_all", [], lambda d: d.fold_all())
    elif x < 0.17 and p.d.buf.filter is None:
        p.do("toggle_fold", [], lambda d: {None: 0, False: 0, "folded": 1, "unfolded": 2}[d.toggle_fold()])
    elif x < 0.2:
        p.do("unfold_all", [], lambda d: d.unfold_all())


def undo_redo(rnd, p):
    n = sum(1 for _i in range(rnd.randrange(1, 4)) if p.do("undo", [], lambda d: bool(d.undo())))
    for _i in range(rnd.randrange(n + 2)):
        p.do("redo", [], lambda d: bool(d.redo()))


@pytest.mark.parametrize("seed", range(FIRST, FIRST + ROUNDS))
def test_same_as_the_original_after_every_command(seed, tool, monkeypatch):
    clock = Clock()
    monkeypatch.setattr(buffer, "time", clock)
    rnd = random.Random(seed)
    p = Pair(rnd, clock)
    for _i in range(50):
        if rnd.random() < 0.3:
            select(rnd, p)
        elif rnd.random() < 0.1:
            rnd.choice(SELECT)(rnd, p)
        elif rnd.random() < 0.4:
            rnd.choice(MOVES)(rnd, p)
        hide(rnd, p)
        name = rnd.choice(sorted(EDITS))
        if (p.d.buf.filter is not None or p.d.buf.folds is not None) and name in ALL_LINES:
            continue
        p.do("reveal", [], lambda d: d.reveal())
        for _i in range(rnd.choice([1, 1, 3])):
            EDITS[name](rnd, p)
        if rnd.random() < 0.1:
            undo_redo(rnd, p)
    while p.do("undo", [], lambda d: bool(d.undo())):
        pass
    while p.do("redo", [], lambda d: bool(d.redo())):
        pass
    got = json.loads(tool.run("script", p.script(), OUT)[1])
    assert len(got) == len(p.states)
    for i, (mine, original) in enumerate(zip(got, p.states)):
        mine["trash"] = [[t, k, w[w.rindex(":"):]] for t, k, w in mine["trash"]]
        different = {k: (mine.get(k), original[k]) for k in original if mine.get(k) != original[k]}
        assert not different, "step %d, after %s" % (i, p.steps[max(0, i - 6):i])


# ------------------------------------------------------------------ functions
def call(tool, calls):
    return json.loads(tool.run("functions", json.dumps(calls).encode(), OUT)[1])


def test_columns_words_and_wrapping(tool):
    rnd = random.Random(1)
    texts = [random_line(rnd) + random_line(rnd) for _i in range(1500)]
    calls, wanted = [], []
    for text in texts:
        tab, width = rnd.choice([2, 4, 8]), rnd.randrange(2, 20)
        xs = [textutil.col_to_x(text, i, tab) for i in range(len(text) + 1)]
        calls += [["columns", [points(text), tab]], ["wrap_points", [points(text), width, tab]],
                  ["words", [points(text)]], ["case", [points(text)]]]
        wanted += [[xs, [textutil.x_to_col(text, x, tab) for x in range(xs[-1] + 3)]],
                   list(textutil.wrap_points(text, width, tab)),
                   [[textutil.word_left(text, i), textutil.word_right(text, i), *textutil.word_bounds(text, i)]
                    for i in range(len(text) + 1)],
                   [points(_case(text, mode)) for mode in CASES]]
    for request, mine, original in zip(calls, call(tool, calls), wanted):
        assert mine == original, request


def test_sections(tool):
    rnd = random.Random(2)
    calls, wanted = [], []
    for _i in range(1000):
        text = "\n".join(" " * rnd.randrange(5) + rnd.choice(PIECES) + rnd.choice(["", "", " x", ",", " Name."])
                         for _i in range(rnd.randrange(1, 20)))
        style = rnd.randrange(3)
        calls.append(["sections", [points(text), style, 4]])
        wanted.append([list(s) for s in outline.sections(text.split("\n"), STYLES[style], 4)])
    for request, mine, original in zip(calls, call(tool, calls), wanted):
        assert mine == original, request


def test_searching(tool):
    rnd = random.Random(3)
    calls, wanted = [], []
    for _i in range(3000):
        text = random_line(rnd) + random_line(rnd)
        query, compiled = pattern(rnd)
        calls.append(["find", [query, points(text)]])
        wanted.append([list(m.span()) for m in compiled.finditer(text)])
    for request, mine, original in zip(calls, call(tool, calls), wanted):
        assert mine == original, request


# Changed in Unicode 16 and 17: this program and Python may know different versions
NEWER = {0x19b, 0x264, 0x277, 0x27c, 0x295, 0xa7d3, 0xa7d5, 0xab4b, 0xab4c, 0x1171e, *range(0x2630, 0x2638),
         *range(0x268a, 0x2690), *range(0x4dc0, 0x4e00), *range(0x1d300, 0x1d357), *range(0x1d360, 0x1d379)}


def test_every_character(tool):
    """Width, kind and case of every character that the Unicode of this Python knows."""
    size = 0x110000
    widths, kinds, cases = call(tool, [["widths", [0, size]], ["kinds", [0, size]], ["cases", [0, size]]])
    wrong = {}
    for i in range(size):
        ch = chr(i)
        if unicodedata.category(ch) in ("Cn", "Co") or i in NEWER:
            continue
        plain_ = textutil.plain_letter(ch) if textutil.is_styled(ch) else cases[i][3]
        kind = (ch.isalpha() | ch.isdecimal() << 1 | ch.isspace() << 2 | ch.isupper() << 3 | ch.islower() << 4
                | textutil.is_word(ch) << 5)
        mine = [widths[i], kinds[i], cases[i]]
        original = [textutil.char_width(ch), kind,
                    [points(ch.upper()), points(ch.lower()), points(ch.casefold()), ord(plain_)
                     if isinstance(plain_, str) else plain_]]
        if mine != original:
            wrong[hex(i)] = (mine, original)
    assert not wrong, (len(wrong), sys.version, unicodedata.unidata_version)


def test_direction_numbers():
    assert (boxdraw.UP, boxdraw.DOWN, boxdraw.LEFT, boxdraw.RIGHT) == (0, 1, 2, 3)
