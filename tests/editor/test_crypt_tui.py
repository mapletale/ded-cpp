"""Password-protected files in a real ded process in a pseudo-terminal."""

import os
import subprocess
import sys

import pytest

pytest.importorskip("pyte")
if sys.platform == "win32":
    pytest.skip("no pty on Windows", allow_module_level=True)

from ded import crypt  # noqa: E402
import test_tui  # noqa: E402
from test_tui import ENTER, ESC, F2, F10, HOME  # noqa: E402

if not crypt.available():
    pytest.skip("the cryptography library is not installed", allow_module_level=True)

term = test_tui.term        # the fixture
PW = "секрет 12345"
SLOW = 30           # seconds to wait after a password: checking it is slow on purpose
TAB = "\t"


def open_dialog(t):
    t.keys(F10, "y")


def test_protect_edit_and_reopen(term, tmp_path):
    f = tmp_path / "diary.txt"
    f.write_text("private words\n", encoding="utf-8")
    (tmp_path / "diary.txt~").write_text("private words\n")
    t = term(f)
    t.wait_for("private words")
    open_dialog(t)
    t.wait_for("New password")
    t.keys(PW)
    t.wait_for("Characters: %d, not only Latin" % len(PW))     # all of it has arrived
    assert PW not in t.text() and "*" * len(PW) in t.text()
    t.keys(TAB, PW, ENTER)
    t.wait_for("Delete them?", SLOW)
    t.keys("y")
    t.wait_for("CRYPT", SLOW)
    assert not (tmp_path / "diary.txt~").exists()
    t.keys("More ", F2)
    t.wait_for("Saved with a password", SLOW)
    t.quit()
    assert crypt.unlock(f.read_bytes(), PW)[0] == b"More private words\n"

    t = term(f)
    t.wait_for("is protected by a password")
    t.keys("wrong", ENTER)
    t.wait_for("Wrong password", SLOW)
    t.keys(PW, ENTER)
    t.wait_for("More private words", SLOW)
    t.wait_for("CRYPT", SLOW)
    t.quit()
    for p in tmp_path.rglob("*"):
        assert not p.is_file() or b"private words" not in p.read_bytes()


def test_cancel_and_small_window(term, tmp_path):
    f = tmp_path / "a.txt"
    f.write_bytes(crypt.Lock(PW).seal(b"text"))
    t = term(f, rows=10, cols=40)
    t.wait_for("Password")
    t.keys(ESC)
    t.wait_for("Not opened")
    open_dialog(t)
    t.wait_for("The same again")
    t.keys(ESC, wait=0.5)
    t.quit()


def test_closed_terminal_keeps_unsaved_text_encrypted(term, tmp_path):
    f = tmp_path / "a.txt"
    f.write_bytes(crypt.Lock(PW).seal(b"text"))
    t = term(f)
    t.wait_for("Password")
    t.keys(PW, ENTER)
    t.wait_for("CRYPT", SLOW)
    t.keys(HOME, "Unsaved ")
    t.wait_for("Unsaved text")
    os.close(t.fd)
    _pid, t.exited = os.waitpid(t.pid, 0)
    copies = list((tmp_path / "state" / "ded" / "autosave").iterdir())
    assert sorted(p.suffix for p in copies) == [".age", ".json"]
    assert not any(b"Unsaved" in p.read_bytes() for p in copies)
    t = term(f)
    t.wait_for("Password")
    t.keys(PW, ENTER)
    t.wait_for("Restore it?", SLOW)
    t.answer("y", "Unsaved text")
    t.keys(F2)
    t.wait_for("Saved with a password", SLOW)
    t.quit()


def test_check_from_the_command_line(tmp_path):
    good, bad, plain = tmp_path / "good", tmp_path / "bad", tmp_path / "plain"
    data = crypt.Lock("pw").seal(b"text")
    good.write_bytes(data)
    bad.write_bytes(data[:-3])
    plain.write_text("open")

    def check(*files):
        return subprocess.run([os.environ["DED"], "--check"] + [str(f) for f in files],
                              input=b"pw\n" * len(files), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                              env=dict(os.environ, XDG_CONFIG_HOME=str(tmp_path)), start_new_session=True)
    r = check(good, plain)
    assert r.returncode == 0 and b"OK, 4 bytes" in r.stdout and b"not encrypted" in r.stdout
    r = check(good, bad)
    assert r.returncode == 1 and b"[damaged]" in r.stdout


@pytest.mark.parametrize("lang,item,keep,change", [("en", "y", "[ Use it anyway ]", "[ Type another ]"),
                                                   ("ru", "ш", "[ Всё равно использовать ]", "[ Ввести другой ]")])
def test_short_password(term, tmp_path, lang, item, keep, change):
    f = tmp_path / "a.txt"
    f.write_text("text")
    t = term(f, lang=lang)
    t.keys(F10, item, "1234", TAB, "1234", ENTER)
    t.wait_for(keep)
    row = next(i for i, line in enumerate(t.screen.display) if change in line)
    test_tui.click(t, row, t.screen.display[row].index(change) + 3)
    t.wait_for({"en": "Nothing has changed yet", "ru": "ничего не изменилось"}[lang])     # says why it asks again
    assert f.read_text() == "text"
    t.keys("1234", TAB, "1234", ENTER)
    t.wait_for(keep)
    t.keys(ENTER)                   # the button that is chosen already
    t.wait_for({"en": "CRYPT", "ru": "ШИФР"}[lang], SLOW)
    t.quit()
    assert crypt.unlock(f.read_bytes(), "1234")[0] == b"text"
