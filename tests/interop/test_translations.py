"""Every message of the program is translated, and a translation has the same places for values."""

import pathlib
import re

SOURCES = pathlib.Path(__file__).resolve().parents[2] / "src"
STRING = r'"(?:[^"\\]|\\.)*"'
JOINED = r"(%s(?:\s*%s)*)" % (STRING, STRING)
# Ours alone: the original has no such messages. They must be translated too.
CALL = re.compile(r"\b(?:tr|say|N_)\(\s*" + JOINED)


def joined(text):
    parts = "".join(part[1:-1] for part in re.findall(STRING, text))
    return re.sub(r'\\(["\\n])', lambda m: {"n": "\n"}.get(m[1], m[1]), parts)


def table():
    text = (SOURCES / "translations.inc").read_text(encoding="utf-8")
    rows = re.findall(r"\{\s*%s,\s*%s,\s*%s,?\s*\}" % (JOINED, JOINED, JOINED), text)
    return {joined(en): (joined(ru), joined(fr)) for en, ru, fr in rows}


def test_everything_is_translated():
    known = table()
    assert len(known) > 500
    missing = set()
    for file in SOURCES.glob("*.*"):
        if file.suffix in (".cpp", ".h"):
            missing |= {(file.name, s) for s in map(joined, CALL.findall(file.read_text(encoding="utf-8")))
                        if s not in known and re.search("[A-Za-z]{2}", re.sub(r"%[0-9]*[a-zA-Z]|\bEsc\b", "", s))}
    assert not missing


def test_places_for_values():
    for en, others in table().items():
        for other in others:
            assert re.findall(r"%[-0-9.]*[a-zA-Z%]", en) == re.findall(r"%[-0-9.]*[a-zA-Z%]", other), en


def test_one_highlighted_letter():
    for en, others in table().items():
        if re.search(r"&\w", en) and not en.startswith("..."):
            for other in others:
                assert len(re.findall(r"&\w", other)) == len(re.findall(r"&\w", en)), en
