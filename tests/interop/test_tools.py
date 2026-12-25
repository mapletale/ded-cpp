"""The calculator, AutoCorrect, colors of programs, spelling and comparing: the same as in the original ded.

For a longer search: DED_FUZZ=20000 python -m pytest test_tools.py
"""

import decimal
import gzip
import json
import os
import random
import re
from pathlib import Path

import pytest

import ded
from conftest import OUT
from ded import autocorrect, buffer, calc, compare, hexview, spell, syntax
from test_document import Clock, Pair, call, points

ROUNDS = int(os.environ.get("DED_FUZZ", "0")) or 3000
FIRST = int(os.environ.get("DED_FUZZ_FIRST", "0"))
LANGUAGES = ["python", "shell", "c", "json", "ini", "yaml", "markdown", "html", "sql"]
KINDS = ["kw", "type", "str", "com", "num", "key", "tag", "op", "err"]


def same(tool, calls, wanted):
    wrong = [(request, mine, original) for request, mine, original in zip(calls, call(tool, calls), wanted) if mine != original]
    readable = [["".join(map(chr, a)) if isinstance(a, list) and a and isinstance(a[0], int) else a for a in part]
                if isinstance(part, list) else part for part in (wrong[0][0][1], *wrong[0][1:])] if wrong else ""
    assert not wrong, "%d of %d; %s" % (len(wrong), len(calls), readable)


def mix(rnd, pieces, most):
    return "".join(rnd.choice(pieces) for _i in range(rnd.randrange(1, most)))


# ------------------------------------------------------------------ numbers
NUMBERS = ["0", "1", "2", "3", "7", "10", "15", "007", "1.5", "0.1", ".5", "2.", "1,5", "12,25", "1 000", "1 000 000", "1\u00a0234",
           "1e3", "1e-7", "1e400", "0x1F", "0b101", "0o17", "1_000", "123456789012345678901234567890", "3j", "99999999999999.5",
           "1.10", "100", "-4", "0.30000000000000004", "1e15", "1e16", "123456789012.5"]
OPERATORS = ["+", "-", "*", "/", " + ", " - ", " * ", " / ", "^", "**", "//", "%", " % ", "×", "·", "÷", "−", "–", "% + ", "%-", ",", " "]
WORDS = ["sqrt(", "sin(", "cos(", "tan(", "asin(", "acos(", "atan(", "ln(", "log(", "log2(", "exp(", "abs(", "round(", "floor(",
         "ceil(", "min(", "max(", "deg(", "rad(", "(", "((", "-(", "SQRT("]
CONSTANTS = ["pi", "e", "π", "Pi", "E", "x", "True", "_p", "None"]


def value(rnd, depth):
    kind = rnd.random()
    if depth and kind < 0.2:
        name = rnd.choice(WORDS)
        inside = expression(rnd, depth - 1)
        if name[:3] in ("min", "max", "rou") and rnd.random() < 0.7:
            inside += rnd.choice([", ", ",", "; "]) + expression(rnd, depth - 1)
        return name + inside + ")" * (name.count("(") if rnd.random() < 0.95 else 0)
    if kind < 0.28:
        return rnd.choice(CONSTANTS)
    if kind < 0.35:
        return rnd.choice(["-", "+", "--"]) + value(rnd, depth)
    if kind < 0.42:
        return value(rnd, depth) + rnd.choice(["%", " %"])
    if kind < 0.6:
        return str(rnd.randrange(10 ** rnd.randrange(1, 25)))
    if kind < 0.7:
        return "%.*f" % (rnd.randrange(1, 12), rnd.random() * 10 ** rnd.randrange(-5, 9))
    return rnd.choice(NUMBERS)


def expression(rnd, depth=2):
    out = value(rnd, depth)
    for _i in range(rnd.choice([0, 1, 1, 2, 3])):
        out += rnd.choice(OPERATORS) + value(rnd, depth)
    return out


def answer(text):
    try:
        number, comma = calc.evaluate(text)
        return points(calc.fmt(number, comma))
    except calc.CalcError:
        return None


def test_calculator(tool):
    rnd = random.Random(FIRST + 1)
    texts = ["1 000 000 / 7", "200 + 10%", "10% + 5%", "(5+5)%", "sqrt(4)%", "2^64", "2^-1", "0.1+0.2", "-7//2", "-7%2", "7%-2",
             "5 (3)", "0^0", "(-8)^(1/3)", "2^13000", "2^12999", "10**400/3", "10**400/10**399", "1/3", "2/3*3", "round(2.5)",
             "round(2.675, 2)", "round(12345, -2)", "round(5, -500)", "round(1.5, 1, 2)", "min(1)", "min()", "1 if 2 else 3", "[1]",
             "a b", "1 +", "1;2", "1\n+2", "1 #2", "'1'", "()", "1,2", "1,5 + 2", "1,5 + 2.5", "", "=", "5=", "1==1", "~5", "5 5",
             "floor(-0.5)", "ceil(1e300)", "1e308*10", "-0.0", "log(0)", "exp(1000)", "5!", "3 % 2", "50%3", "2e", "0777", "1__0",
             "9" * 400 + "+1", "(" * 90 + "1" + ")" * 90, "(" * 250 + "1" + ")" * 249, "-" * 300 + "1", "1" * 501, "1.0", "3.0*2",
             "1e22", "123456789.123456789", "1e-5", "0.0001", "100000*1.5", "1234567890123.5", "pi", "PI*2", "sin", "sin 5"]
    texts += [expression(rnd) for _i in range(ROUNDS)]
    texts += [mix(rnd, NUMBERS + OPERATORS + WORDS + CONSTANTS + [")", ")", "=", ".", "\t"], 7) for _i in range(ROUNDS)]
    same(tool, [["evaluate", [points(t)]] for t in texts], [answer(t) for t in texts])


def test_expression_at_the_end_of_a_line(tool):
    rnd = random.Random(FIRST + 2)
    before = ["Total: ", "", "итого ", "a1 ", "x=", "(see 5) ", "- ", "10. ", "12:30 ", "№5 ", "pi ", "_", ".", "é", "word"]
    texts = [rnd.choice(before) + expression(rnd) + rnd.choice(["", "=", " =", " = ", "  ", "."]) for _i in range(ROUNDS)]
    calls, wanted = [], []
    for t in texts:
        found = calc.eval_tail(t)
        if found and found[1] != found[1]:
            continue            # "not a number" in the middle is an error here
        calls.append(["evaluate_tail", [points(t)]])
        try:
            wanted.append(found and [points(found[0]), points(calc.fmt(found[1], found[2]))])
        except calc.CalcError:
            wanted.append(None)
    same(tool, calls, wanted)


def test_sum_of_numbers(tool):
    rnd = random.Random(FIRST + 3)
    pieces = NUMBERS + ["-7.5", "−3", "1 234,56", "2026-12-25", "10:30", "a5", "5a", "$12.30", "(4)", "0.00", "0.001",
                        "½", "1.2.3", "1,2,3", "\u202f"]
    calls, wanted = [], []
    for _i in range(ROUNDS):
        text = rnd.choice([" ", "\n", "", "; ", "\t"]).join(rnd.choice(pieces) for _i in range(rnd.randrange(1, 9)))
        comma = rnd.random() < 0.3
        numbers = calc.numbers(text)
        request = ["numbers", [points(text), comma]]
        if not numbers:
            calls.append(request)
            wanted.append(None)
            continue
        most = max((-n.as_tuple().exponent for n in numbers if n.as_tuple().exponent < 0), default=0)
        total = sum(numbers)
        try:
            average = round(total / len(numbers), max(most, 2)) + 0     # the original can say -0.00
        except decimal.InvalidOperation:
            continue            # too many digits for the original
        calls.append(request)
        wanted.append([points(calc.dec_fmt(n, comma)) for n in (total, average, *numbers)])
    same(tool, calls, wanted)


# ------------------------------------------------------------------ colors and kinds of files
CODE = ["def ", "class ", "return", "if", "else:", "'", '"', "'''", '"""', "\\", "#", "//", "/*", "*/", " ", "  ", "\t", "0x1F", "12.5",
        "1e5", "name", "Name", "NAME", "=", "==", ":", ": ", ";", "{", "}", "[", "]", "(", ")", "<", ">", "</", "/>", "<!--", "-->",
        "&amp;", "--", "-", "- ", "* ", "**", "*", "_", "`", "```", "## ", "> ", "$", "$x", "${a}", "$(b)", "@", "@decorator", "true",
        "null", "SELECT", "from", "WHERE", "int", "void", "#include", "echo", "fi", "привет", "é", "日本", "[link](url)", "http://a.b/c",
        "f'", 'r"', "b'", "%d", "!", "!x", "&a", "*b", "|", ",", ".", "...", "1_000", "0b1", "self", "None", "async", "%", "'s", "it's",
        "key", "\u2028", "\x00", "٣"]


@pytest.mark.parametrize("language", range(len(LANGUAGES)))
def test_colors_of_programs(tool, language):
    rnd = random.Random(FIRST + language)
    lines = [mix(rnd, CODE, 14) for _i in range(ROUNDS)]
    names = sorted({kind for line in lines for _a, _b, kind in syntax.highlight(line, LANGUAGES[language])})
    assert set(names) <= set(KINDS), names
    same(tool, [["highlight", [points(line), language]] for line in lines],
         [[[a, b, KINDS.index(kind)] for a, b, kind in syntax.highlight(line, LANGUAGES[language])] for line in lines])


def test_kinds_of_files(tool):
    rnd = random.Random(FIRST + 4)
    known = sorted({name for value in vars(syntax).values() if isinstance(value, (dict, set, frozenset, tuple))
                    for name in value if isinstance(name, str)})
    assert len(known) > 20
    names = ["", "a", "a.b", ".bashrc", "Makefile", "README", "readme.TXT", "a.py.age", "a.age", "x.PY", "папка/файл.md",
             "Dockerfile", ".txt", "a.", "a.tar.gz"]
    names += ["/tmp/" + a + dot + b for a in ("x", "", "x.y") for b in known for dot in ("", ".") if not (dot + b).startswith("..") and "/" not in b and "\0" not in b]
    first = ["", "#!/bin/sh", "#!/usr/bin/env python3", "#!/usr/bin/python", "#! /bin/bash -e", "#!perl", "<?xml ?>", "<!DOCTYPE html>",
             "{", "# x", "#!", "\ufeff#!/bin/sh", " #!/bin/sh"]
    calls, wanted = [], []
    for name in names:
        line = rnd.choice(first)
        calls.append(["detect", [points(name), points(line)]])
        language = syntax.detect(name, line)
        wanted.append([-1 if language is None else LANGUAGES.index(language), syntax.is_prose(name)])
    same(tool, calls, wanted)


# ------------------------------------------------------------------ comparing
def changed(rnd, lines, pieces):
    out = list(lines)
    for _i in range(rnd.randrange(5)):
        at = rnd.randrange(len(out) + 1)
        action = rnd.random()
        if action < 0.35:
            out[at:at] = [mix(rnd, pieces, 6) for _i in range(rnd.randrange(1, 5))]
        elif action < 0.6:
            del out[at:at + rnd.randrange(1, 6)]
        elif at < len(out):
            cut = rnd.randrange(len(out[at]) + 1)
            out[at] = out[at][:cut] + mix(rnd, pieces, 3) + out[at][cut + rnd.randrange(3):]
    return out or [""]


def test_comparing_texts(tool, monkeypatch):
    rnd = random.Random(FIRST + 5)
    pieces = ["a", "b", "the ", "quick ", "brown ", "fox ", "    ", "\t", "}", "", "{", "return ", "слово ", "x = 1", ", ", "\u3000", "long " * 40]
    kinds = {"same": 0, "=": 0}
    calls, wanted = [], []
    for i in range(ROUNDS // 5):
        left = [mix(rnd, pieces, 6) for _i in range(rnd.randrange(1, 60 if i % 10 else 700))]
        right = changed(rnd, left, pieces) if rnd.random() < 0.8 else [mix(rnd, pieces, 6) for _i in range(rnd.randrange(1, 30))]
        rows, starts = compare.compare(left, right)
        calls.append(["compare", [[points(line) for line in left], [points(line) for line in right]]])
        wanted.append([[[kind if isinstance(kind, int) else kinds.setdefault(kind, len(kinds) - 1),
                         -1 if a is None else a, -1 if b is None else b] for kind, a, b in rows], list(starts)])
    print(kinds)
    got = call(tool, calls)
    names = {}
    for request, mine, original in zip(calls, got, wanted):
        assert mine[1] == original[1], request
        assert [row[1:] for row in mine[0]] == [row[1:] for row in original[0]], request
        for a, b in zip(mine[0], original[0]):
            assert names.setdefault(b[0], a[0]) == a[0]
    assert len(names) == 4 == len(set(names.values()))


def test_changed_parts_of_lines(tool):
    rnd = random.Random(FIRST + 6)
    calls, wanted = [], []
    for _i in range(ROUNDS):
        left = mix(rnd, CODE, 20 if rnd.random() < 0.99 else 900)
        right = changed(rnd, [left], CODE)[0] if rnd.random() < 0.8 else mix(rnd, CODE, 20)
        calls.append(["compare_lines", [points(left), points(right)]])
        wanted.append([[list(part) for part in side] for side in compare.inline(left, right)])
    same(tool, calls, wanted)


# ------------------------------------------------------------------ hex view
def test_what_is_typed_in_the_hex_view(tool):
    rnd = random.Random(FIRST + 7)
    pieces = ["0x", "0X", "DE", "ad", "be ", " ", "1", "F", "h", "H", "g", "я", "\udc98", "12", "0", "9" * 25]
    texts = [mix(rnd, pieces, 7) for _i in range(ROUNDS)] + ["", " "]
    texts = [t for t in texts if not re.search(r"(?i)0x\s*(\s|0x)", t)]        # here "0x 0xFF" is a number too
    calls, wanted = [], []
    for text in texts:
        size = rnd.choice([0, 1, 100, 1 << 33])
        calls += [["parse_bytes", [points(text)]], ["parse_offset", [points(text), size]]]
        try:
            offset = hexview.parse_offset(text, size)
        except ValueError:
            offset = None
        wanted += [list(hexview.parse_needle(text)), offset]
    same(tool, calls, wanted)


# ------------------------------------------------------------------ AutoCorrect
@pytest.mark.parametrize("seed", range(FIRST, FIRST + max(20, ROUNDS // 50)))
def test_autocorrect(tool, monkeypatch, seed):
    monkeypatch.setattr(buffer, "time", Clock())
    rnd = random.Random(seed)
    p = Pair(rnd, buffer.time)
    if rnd.random() < 0.8:
        p.do("set_text", [[]], lambda d: d.set_text(""))
    words = ["teh", "Teh", "TEH", "i", "dont", "сдесь", "Вообщем", "ТОЕСТЬ", "parmis", "e.g", "т.е", "г", "A", "word", "слово", '"', "'", "--",
             "-", " - ", " ", ". ", "? ", "! ", ".", ",", ")", "(", "«", "/", "\\", "@", "_teh", "a-i", "i.", "...", "\n", "\n", "5", "日", "…",
             "ß", "ǆ", "ŉ", "é", "mr. ", "etc. "]
    for _i in range(40):
        language = rnd.choice(["en", "ru", "fr"])
        correct = autocorrect.AutoCorrect(language)

        def write(d, ch):
            if ch == "\n":
                correct.fix_word(d, d.c)
                d.newline()
                return
            ch = correct.capitalize(d, ch)
            d.type_char(ch)
            correct.after_type(d, ch)

        for ch in rnd.choice(words) + rnd.choice(["", " ", " "]):
            if ch in "ŉß":
                continue        # the capital letter is two characters
            p.do("write", [points(ch), language], lambda d: write(d, ch))
        if rnd.random() < 0.15:
            p.do("undo", [], lambda d: bool(d.undo()))
        if rnd.random() < 0.1:
            p.do("move_word_left", [], lambda d: d.move_word_left())
    got = json.loads(tool.run("script", p.script(), OUT)[1])
    for i, (mine, original) in enumerate(zip(got, p.states)):
        for key in ("text", "cursor"):
            assert mine[key] == original[key], (key, "step %d, after %s" % (i, p.steps[max(0, i - 6):i]),
                                                "".join(map(chr, mine["text"])), "".join(map(chr, original["text"])))


# ------------------------------------------------------------------ spelling
DICTIONARIES = Path(ded.__file__).parent / "dicts"


def test_words_for_spelling(tool):
    rnd = random.Random(FIRST + 8)
    pieces = ["word", "слово", "'", "’", "-", "--", " ", "1", "_", "é", "e\u0301", "日本", ".", "²", "٣", "x"]
    lines = [mix(rnd, pieces, 12) for _i in range(ROUNDS)]
    same(tool, [["spelling_words", [points(line)]] for line in lines],
         [[list(m.span()) for m in spell.WORD_RE.finditer(line)] for line in lines])


@pytest.mark.parametrize("language", ["en", "ru", "fr"])
def test_every_word_of_a_dictionary_is_correct(tool, monkeypatch, tmp_path, language):
    """And a word with a mistake is not, if the original says so."""
    monkeypatch.setenv("XDG_DATA_HOME", str(tmp_path))
    monkeypatch.setenv("LOCALAPPDATA", str(tmp_path))
    raw = gzip.open(DICTIONARIES / (language + ".dic.gz")).read()
    rules = gzip.open(DICTIONARIES / (language + ".aff.gz")).read()
    encoding = re.search(rb"^SET (\S+)", rules, re.M).group(1).decode()
    rnd = random.Random(FIRST + 9)
    words = [line.split("/")[0].split()[0] for line in raw.decode(encoding).splitlines()[1:] if line.split("/")[0].strip()]
    words = rnd.sample(words, 1500)
    letters = "abcdefghijklmnop" if language != "ru" else "абвгдежзиклмнопр"
    for word in list(words):
        at = rnd.randrange(len(word))
        words.append(rnd.choice([word[:at] + rnd.choice(letters) + word[at + 1:], word[:at] + word[at + 1:], word.capitalize(),
                                 word.upper(), word + "-" + rnd.choice(words), word.lower(), word + "'s", word.replace("'", "’"),
                                 word + rnd.choice(["s", "es", "а", "ами", "ов", "ment", "ing", "ed"])]) or word)
    original = spell.Speller([language], None)
    assert original.wait(60)
    monkeypatch.setattr(spell, "SYSTEM_DIRS", [])
    wanted = [original.check(word) for word in words]
    got = call(tool, [["spell", [[points(word) for word in words], language]]])[0]
    different = [(word, mine, theirs) for word, mine, theirs in zip(words, got, wanted) if mine != theirs]
    assert wanted.count(False) > 300
    assert len(different) < 0.003 * len(words), different
