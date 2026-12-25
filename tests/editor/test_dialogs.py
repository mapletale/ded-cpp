"""Every question answered the way a hurried person answers it: Enter, Esc, a click.

Nothing may be lost by that, and the status bar must say what has happened.
"""

import os
import signal
import sys
import time

import pytest

if sys.platform == "win32":
    pytest.skip("no pty on Windows", allow_module_level=True)

import test_tui  # noqa: E402
from test_tui import DOWN, ENTER, ESC, F2, F10  # noqa: E402
from ded import crypt  # noqa: E402

term = test_tui.term        # the fixture
TAB, SHIFT_F2, CTRL_R, CTRL_G, CTRL_F, CTRL_A = "\t", "\x1b[1;2Q", "\x12", "\x07", "\x06", "\x01"
SLOW = 30
OFF = {"autocorrect": False, "spell_check": False}
needs_crypt = pytest.mark.skipif(not crypt.available(), reason="the cryptography library is not installed")


def make(tmp_path, name="a.txt", text="text\n"):
    f = tmp_path / name
    f.write_text(text, encoding="utf-8")
    return f


def click(t, text):
    row = next(i for i, line in enumerate(t.screen.display) if text in line)
    test_tui.click(t, row, t.screen.display[row].index(text) + 1)


def test_save_as_does_not_replace_another_file_by_enter(term, tmp_path):
    f, other = make(tmp_path), make(tmp_path, "b.txt", "precious")
    t = term(f, cfg=OFF, lang="ru")
    t.keys(SHIFT_F2)
    t.wait_for("Enter - сохранить")
    t.keys("\x15", "b.txt", ENTER)
    t.wait_for("уже существует")
    t.keys(ENTER)
    t.wait_for("Введите другое имя")            # asked again, and the reason is on the screen
    assert other.read_text() == "precious"
    t.keys(ESC)
    t.wait_for("Не сохранён: a.txt")
    t.keys(SHIFT_F2, "\x15", "b.txt", ENTER)
    t.wait_for("уже существует")
    click(t, "[ Да ]")
    t.wait_for("Сохранено: b.txt")
    t.quit()
    assert other.read_text() == "text\n"


def test_save_as_without_a_name(term, tmp_path):
    t = term(cfg=OFF)
    t.keys("text", F2)
    t.wait_for("Save as")
    t.keys(ENTER)
    t.wait_for("Type a file name first")
    t.keys("new.txt", ENTER)
    t.wait_for("Saved: new.txt")
    t.quit()


def test_refused_save_says_so(term, tmp_path):
    f = make(tmp_path)
    t = term(f, cfg=OFF)
    t.keys("x")
    f.write_text("theirs", encoding="utf-8")
    os.utime(str(f), (1, 1))
    t.keys(F2, wait=0.1)
    t.wait_for("Save anyway")
    t.keys(ENTER, wait=0.05)
    t.wait_for("Keep mine")
    t.answer(ENTER, "Your text is kept")
    assert f.read_text() == "theirs"
    t.quit()


def test_reload_with_encoding_keeps_changes_by_enter(term, tmp_path):
    t = term(make(tmp_path), cfg=OFF)
    t.keys("changed ", F10, "l")
    t.wait_for("Reload with encoding")
    t.keys(DOWN, ENTER)
    t.wait_for("will be lost")
    t.keys(ENTER)
    t.wait_for("Not reloaded")
    assert "changed text" in t.text()
    t.quit()


def crash(t):
    os.kill(t.pid, signal.SIGHUP)
    end = time.time() + 20
    while t.exited is None and time.time() < end:
        t.pump(0.1)
    assert t.exited is not None


@pytest.mark.parametrize("named", [True, False])
def test_esc_keeps_the_unsaved_copy(term, tmp_path, named):
    args = [make(tmp_path)] if named else []
    t = term(*args, cfg=OFF)
    t.keys("unsaved ")
    t.wait_for("unsaved")
    crash(t)
    for answer, reply in ((ESC, "ept"), ("l", "ept"), ("n", "deleted")):
        t = term(*args, cfg=OFF)
        t.wait_for("Restore ")
        t.keys(answer)
        t.wait_for(reply)
        t.quit()
    t = term(*args, cfg=OFF)
    t.pump(0.5)
    assert "Restore " not in t.text()
    t.quit()


def test_wrong_numbers_are_asked_again(term, tmp_path):
    t = term(make(tmp_path, text="1\n2\n3\n"), cfg=OFF)
    t.keys(CTRL_G, "two", ENTER)
    t.wait_for("Invalid line number")
    assert "Line number (1-" in t.text()
    t.keys("2", ENTER)
    t.wait_for("Ln 2/4")
    t.keys(F10, "\x1b[C\x1b[C\x1b[C\x1b[C", "m")
    t.wait_for("Text width")
    t.keys("5", ENTER)
    t.wait_for("Allowed range")
    t.keys("60", ENTER)
    t.wait_for("Right margin: 60")
    t.quit()


def test_replace_tells_when_nothing_was_found(term, tmp_path):
    t = term(make(tmp_path), cfg=OFF)
    for key in "aA":
        t.keys(CTRL_R, "zzz", ENTER)
        t.wait_for("How to replace?")
        t.keys(key)
        t.wait_for("Not found: zzz")
    t.keys(CTRL_F, "\x15", ENTER)
    t.wait_for("Nothing typed")
    t.quit()


def test_list_with_nothing_left_by_the_filter_stays(term, tmp_path):
    t = term(make(tmp_path), cfg=OFF)
    t.keys(F10, "r")
    t.wait_for("Recent files")
    t.keys("zzz", ENTER)
    t.wait_for("Nothing found")
    t.keys("\x7f\x7f\x7f")
    t.wait_for("a.txt")
    t.keys(ESC)
    t.quit()


def test_write_block_and_export_do_not_replace_by_enter(term, tmp_path):
    f, other = make(tmp_path), make(tmp_path, "a.html", "precious")
    t = term(f, cfg=OFF)
    t.keys(CTRL_A, F10, "w")
    t.wait_for("Write block to file")
    t.keys("a.html", ENTER)
    t.wait_for("File exists")
    t.keys(ENTER)
    t.wait_for("Nothing was written")
    t.keys(F10, "m")
    t.wait_for("Export")
    t.keys(ENTER, ENTER)
    t.wait_for("already exists")
    t.keys(ENTER, ESC)
    t.wait_for("Nothing was written")
    t.quit()
    assert other.read_text() == "precious"


@needs_crypt
def test_password_steps_with_enter_only(term, tmp_path):
    f = make(tmp_path)
    t = term(f, cfg=OFF, lang="ru")
    t.keys(F10, "ш", ENTER)
    t.wait_for("Введите пароль или нажмите Esc")
    t.keys("12345678", ENTER, "12345678")           # Enter goes to the second field
    click(t, "Показать пароль")
    t.wait_for("12345678")
    t.keys(ENTER)
    t.wait_for("Сохранён с паролем", SLOW)
    t.keys(F10, "ш", DOWN, ENTER)
    t.wait_for("может прочитать любой")
    t.keys(ENTER)
    t.wait_for("Остался прежний пароль")
    assert crypt.is_encrypted_file(str(f))
    t.keys(F10, "ш", ENTER)
    t.wait_for("Новый пароль")
    t.keys(ESC)
    t.wait_for("Остался прежний пароль")
    t.keys(F10, "ш", DOWN, ENTER)
    click(t, "[ Да ]")
    t.wait_for("Пароль снят")
    assert f.read_text() == "text\n"
    t.keys(F10, "ш")
    t.wait_for("Новый пароль")
    t.keys(ESC)
    t.wait_for("Файл НЕ зашифрован")
    t.quit()


@needs_crypt
def test_password_for_a_new_document_and_no_name(term, tmp_path):
    t = term(cfg=OFF)
    t.keys("text", F10, "y", "12345678", ENTER, "12345678", ENTER)
    t.wait_for("Save as")
    t.keys(ESC)
    t.wait_for("The file is NOT encrypted")
    assert "CRYPT" not in t.text()
    t.quit()


@needs_crypt
def test_unread_encrypted_copy_is_not_deleted(term, tmp_path):
    f = tmp_path / "a.txt"
    f.write_bytes(crypt.Lock("old password").seal(b"text"))
    t = term(f, cfg=OFF)
    t.wait_for("Password")
    t.keys("old password", ENTER)
    t.wait_for("CRYPT", SLOW)
    t.keys("unsaved ")
    t.wait_for("unsaved text")
    crash(t)
    f.write_bytes(crypt.Lock("new password").seal(b"text"))
    t = term(f, cfg=OFF)
    t.wait_for("Password")
    t.keys("new password", ENTER)
    t.wait_for("Unsaved copy of", SLOW)
    t.keys(ESC)
    t.wait_for("Not opened")
    t.quit()
    assert list((tmp_path / "state" / "ded" / "autosave").glob("*.age"))


@needs_crypt
def test_buttons_on_a_narrow_screen_keep_their_words(term, tmp_path):
    f = make(tmp_path)
    t = term(f, cfg=OFF, lang="ru", cols=32, rows=20)
    t.keys(F10, "ш", "123", ENTER, "123", ENTER)
    t.wait_for("[ Всё равно использовать ]")
    click(t, "[ Ввести другой ]")
    t.wait_for("подлиннее")
    t.keys(ESC)
    t.quit()


def test_killed_while_another_window_has_the_same_file(term, tmp_path):
    f = make(tmp_path)
    one = term(f, cfg=OFF)
    one.keys("first ")
    one.pump(7)                             # the recovery copy is written after a pause
    two = term(f, cfg=OFF)
    assert "Restore" not in two.text()      # the first window is open, there is nothing to restore
    two.wait_for("Another ded window")
    two.keys("second ")
    two.quit()                              # its text is refused, not that of the first window
    one.kill()
    t = term(f, cfg=OFF)
    t.wait_for("Restore it?")
    t.answer("y", "first text")
    t.quit()


def test_typing_does_not_answer_a_sudden_question(term, tmp_path):
    for attempt in range(10):
        f = make(tmp_path, "%d.txt" % attempt)
        t = term(f, cfg=OFF)
        t.keys("unsaved ")
        t.wait_for("unsaved text")
        crash(t)
        t = term(f, cfg=OFF)
        assert "Restore it?" in t.text()
        crash(t)                            # an unanswered question deletes nothing
        t = term(f, cfg=OFF, wait=0.2)
        end = time.time() + 20
        last, pause = time.time(), 0
        more = 3                            # still typing, not looking at the screen
        while more and time.time() < end:
            t.keys("n", wait=0.02)
            last, pause = time.time(), max(pause, time.time() - last)
            more -= "Restore it?" in t.text()
        t.pump(0.6)
        if "Restore it?" in t.text() or pause < 0.2:
            break                           # or this computer was too slow to type without pauses: once more
        crash(t)
    assert "Restore it?" in t.text()
    t.answer("y", "unsaved text")
    t.quit()


def test_ded_without_a_file_tells_about_unsaved_changes(term, tmp_path):
    f = make(tmp_path)
    t = term(f, cfg=OFF)
    t.keys("unsaved ")
    t.wait_for("unsaved text")
    crash(t)
    t = term(cfg=OFF)
    t.wait_for("restore them?")
    assert "a.txt" in t.text()
    t.answer("y", "unsaved text")
    t.quit()
