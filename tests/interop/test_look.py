"""Themes and the look of characters are the same as in the original ded."""

import json
import random

import pytest

from conftest import OUT
from ded import textutil

curses = pytest.importorskip("curses")      # Python on Windows does not have it
from ded import themes  # noqa: E402

LOOKS = {False: 0, True: 1, "emph": 2}
SPECIAL = "\u00a0\u200b\u200d\u200e\u00ad\ufeff\u3000\u2009\u202f\t\x00\x1b\x7f\x9b\u2028\U0001d5ea\U0001d7d9 日е\u0301x\udc98"


def points(text):
    return [ord(ch) for ch in text]


def call(tool, calls):
    return json.loads(tool.run("functions", json.dumps(calls).encode(), OUT)[1])


def test_cells(tool):
    rnd = random.Random(1)
    calls, wanted = [], []
    for _i in range(500):
        line = "".join(rnd.choice(SPECIAL) for _i in range(rnd.randrange(20)))
        tab, show = rnd.choice([2, 4, 8]), rnd.random() < 0.5
        calls.append(["cells", [points(line), tab, show]])
        wanted.append([[i, x, w, points(text), LOOKS[look]] for i, x, w, text, look in textutil.cells(line, tab, show)])
    for request, mine, original in zip(calls, call(tool, calls), wanted):
        assert mine == original, request


@pytest.mark.parametrize("bold", [False, True])
@pytest.mark.parametrize("colors", [0, 8, 256])
@pytest.mark.parametrize("name", [*themes.THEME_ORDER, "no such theme"])
def test_themes(tool, monkeypatch, name, colors, bold):
    pairs = {}
    monkeypatch.setattr(curses, "has_colors", lambda: colors > 0)
    monkeypatch.setattr(curses, "COLORS", colors, raising=False)
    monkeypatch.setattr(curses, "COLOR_PAIRS", 256, raising=False)
    monkeypatch.setattr(curses, "init_pair", lambda n, fg, bg: pairs.update({n: (fg, bg)}))
    monkeypatch.setattr(curses, "color_pair", lambda n: n << 8)
    palette = themes.Palette()
    palette.apply(name, bold)

    def style(role):
        attr = palette[role]
        return [*pairs.get(attr >> 8 & 0xff, (-1, -1)), bool(attr & curses.A_BOLD), bool(attr & curses.A_UNDERLINE),
                bool(attr & curses.A_REVERSE)]

    theme = themes.THEMES["modern"]
    roles = [*theme["colors"], "calc_num_edge", "calc_op_edge", "calc_eq_edge", "button_sel_edge"]
    roles += ["syn_" + kind + line for kind in theme["syntax"] for line in ("", "_cur")]
    styles, border, tiles, used = call(tool, [["theme", [name, colors, bold]]])[0]
    different = {role: (mine, style(role)) for role, mine in zip(roles, styles) if mine != style(role)}
    assert not different and len(styles) == len(roles)
    assert (border, tiles, used) == (points(palette.border), palette.tiles, palette.name)
