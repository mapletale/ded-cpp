"""Both programs use the same folder in turn: what one leaves, the other one understands."""

import json
import os
import signal
import sys
import time

import pytest

if sys.platform == "win32":
    pytest.skip("no pty on Windows", allow_module_level=True)

from ded import crypt  # noqa: E402
from test_same import ORIGINAL, ctrl  # noqa: E402
from test_same import Session as Base  # noqa: E402
from test_tui import DOWN, ENTER, F2, F10  # noqa: E402

COMMANDS = {"mine": [os.environ["DED"]], "original": ORIGINAL}
BOTH = pytest.mark.parametrize("first,second", [("mine", "original"), ("original", "mine"), ("mine", "mine")])
PW = "секрет 12345"


@pytest.fixture
def start(tmp_path):
    made = []

    def run(which, *args, **cfg):
        t = Base(tmp_path, COMMANDS[which], args, cfg={"spell_check": False, "autocorrect": False, **cfg})
        made.append(t)
        return t
    yield run
    for t in made:
        if t.exited is None:
            os.kill(t.pid, signal.SIGKILL)
            os.waitpid(t.pid, 0)


def kill(t):
    os.kill(t.pid, signal.SIGKILL)
    _pid, t.exited = os.waitpid(t.pid, 0)


def wait_for_copy(tmp_path, count=1):
    folder = tmp_path / "state" / "ded" / "autosave"
    for _i in range(300):
        copies = [f for f in folder.glob("*") if f.suffix in (".txt", ".age")] if folder.exists() else []
        if len(copies) >= count:
            return copies
        time.sleep(0.1)
    raise AssertionError("no recovery copy")


@BOTH
def test_text_of_a_killed_window(start, tmp_path, first, second):
    f = tmp_path / "заметки.txt"
    f.write_bytes("старый текст\r\n".encode("cp1251"))
    t = start(first, f)
    t.wait_for("старый текст")
    t.keys("новый ")
    wait_for_copy(tmp_path)
    kill(t)
    t = start(second, f)
    t.wait_for("Restore it?")
    t.answer("y", "новый старый текст")
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_bytes() == "новый старый текст\r\n".encode("cp1251")
    assert not [c for c in (tmp_path / "state" / "ded" / "autosave").iterdir() if c.suffix != ".lock"]


@BOTH
def test_untitled_text_of_a_killed_window(start, tmp_path, first, second):
    t = start(first)
    t.wait_for("Untitled")
    t.keys("без имени \U0001F600")
    wait_for_copy(tmp_path)
    kill(t)
    t = start(second)
    t.wait_for("Restore them?")
    t.answer("y", "без имени")
    t.keys("\x1b[F", "!")
    t.wait_for("!")
    t.keys(F2, str(tmp_path / "out.txt"), ENTER)
    t.wait_for("Saved")
    t.quit()
    assert (tmp_path / "out.txt").read_text(encoding="utf-8").rstrip("\n") == "без имени \U0001F600!"


@BOTH
def test_encrypted_text_of_a_killed_window(start, tmp_path, first, second):
    f = tmp_path / "secret.txt"
    f.write_bytes(crypt.Lock(PW).seal("тайна\n".encode()))
    t = start(first, f)
    t.wait_for("is protected by a password")
    t.keys(PW, ENTER)
    t.wait_for("тайна", 40)
    t.keys("большая ")
    copies = wait_for_copy(tmp_path)
    assert copies[0].suffix == ".age" and "большая" not in copies[0].read_bytes().decode("latin-1")
    kill(t)
    t = start(second, f)
    t.wait_for("is protected by a password")
    t.keys(PW, ENTER)
    t.wait_for("Restore it?", 40)
    t.answer("y", "большая тайна")
    t.keys(F2)
    t.wait_for("Saved with a password", 40)
    t.quit()
    assert crypt.unlock(f.read_bytes(), PW)[0].decode() == "большая тайна\n"


@BOTH
def test_two_windows_with_one_file(start, tmp_path, first, second):
    f = tmp_path / "a.txt"
    f.write_text("text\n")
    one = start(first, f)
    one.wait_for("text")
    one.keys("one ")
    wait_for_copy(tmp_path)
    two = start(second, f)
    two.wait_for("Another ded window has unsaved changes here")
    assert "Restore" not in two.text()
    two.quit()
    one.keys(F2)
    one.wait_for("Saved")
    one.quit()


@BOTH
def test_places_and_bookmarks_and_session(start, tmp_path, first, second):
    a, b = tmp_path / "a.txt", tmp_path / "b.txt"
    a.write_text("one\ntwo\nthree\n")
    b.write_text("second\n")
    t = start(first, a, b, restore_session=True)
    t.wait_for("2:b.txt")
    t.keys("\x1b[17~")
    t.keys(DOWN * 2, "\x1b[1;5Q", "\x1bm", "Ы", "\x1bm", ctrl("z"))
    t.wait_for("Ln 3/4")
    t.quit()
    state = json.loads((tmp_path / "cfg" / "ded" / "state.json").read_text(encoding="utf-8"))
    assert str(a) in json.dumps(state, ensure_ascii=False)
    t = start(second, restore_session=True)
    t.wait_for("2:b.txt")
    t.wait_for("Ln 3/4")
    t.keys("\x1bp")
    t.wait_for("Ыthree")
    t.keys(ctrl("z"), "\x1bt", "i")
    t.wait_for("a.txt:3")
    t.keys("\x1b")
    t.quit()


def test_a_released_button_keeps_the_message(start, tmp_path):
    """A slow save ends between the press and the release: what was said must stay on the screen."""
    (tmp_path / "a.txt").write_text("text\n")
    t = start("mine", "a.txt", mouse=True)
    t.keys("x", F2)
    t.wait_for("Saved")
    time.sleep(0.5)
    t.keys("\x1b[<0;5;5m", "\x1b[M#%%")
    assert "Saved" in t.text()
    t.keys("\x1b[<0;5;5M")
    assert "Saved" not in t.text()
