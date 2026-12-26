"""Starts the original ded for the tests on Windows.

A console that is not on the desktop does not pass some keys to PDCurses, although they work with a real
keyboard: Alt+Shift+arrows (the original asks Windows which keys are held down) and Alt with punctuation.
The tests send a character for private use instead of such a key, and here it becomes the key again.
"""

KEYS = {"\x1b[1;4A": "M-S-Up", "\x1b[1;4B": "M-S-Down", "\x1b[1;4C": "M-S-Right", "\x1b[1;4D": "M-S-Left",
        "\x1b=": "M-=", "\x1b/": "M-/", "\x1b-": "M--", "\x1b_": "M-_"}
FIRST = 0xE000


def stand_ins(text):
    for i, key in enumerate(KEYS):
        text = text.replace(key, chr(FIRST + i))
    return text


if __name__ == "__main__":
    from ded import app, keys
    usual, names = keys._char_key, list(KEYS.values())
    keys._char_key = lambda ch: names[ord(ch) - FIRST] if 0 <= ord(ch) - FIRST < len(names) else usual(ch)
    app.main()
