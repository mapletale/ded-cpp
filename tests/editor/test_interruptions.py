"""The program is stopped at any moment, and the disk refuses to write. The text must survive.

DED_FUZZ=N makes more random sessions, DED_FUZZ_FIRST=M starts with another number.
"""

import os
import random
import signal
import sys
import time

import pytest

if sys.platform == "win32":
    pytest.skip("no pty on Windows", allow_module_level=True)

import resource  # noqa: E402
from ded import crypt  # noqa: E402
from test_tui import ENTER, F2, UP, Term  # noqa: E402

FIRST = int(os.environ.get("DED_FUZZ_FIRST") or 0)
SEEDS = range(FIRST, FIRST + int(os.environ.get("DED_FUZZ") or 6))
CFG = {"autocorrect": False, "spell_check": False}
PASSWORD = "секрет 12345"


class Limited(Term):
    """ded that starts with the usual action for too big files, as in a shell. Python ignores them."""

    def execute(self, args, env):
        signal.signal(signal.SIGXFSZ, signal.SIG_DFL)
        super().execute(args, env)

    def limit(self, size):
        """From now on no file can be bigger than this: a disk that is full."""
        hard = resource.prlimit(self.pid, resource.RLIMIT_FSIZE)[1]
        resource.prlimit(self.pid, resource.RLIMIT_FSIZE, (size, hard))


@pytest.fixture
def start(tmp_path):
    made = []

    def run(*args, cls=Term, **kw):
        t = cls(tmp_path, list(args), cfg=CFG, wait=0.2, **kw)
        made.append(t)
        return t
    yield run
    for t in made:
        if t.exited is None:
            t.kill()


def copies(tmp_path):
    folder = tmp_path / "state" / "ded" / "autosave"
    return [f for f in folder.glob("*") if f.suffix in (".txt", ".age")] if folder.exists() else []


def wait_until(t, ready, timeout=30):
    end = time.time() + timeout
    while not ready():
        assert time.time() < end and t.exited is None, t.text()
        t.pump(0.05)


@pytest.mark.parametrize("seed", SEEDS)
def test_stopped_at_any_moment(start, tmp_path, seed):
    """Words are typed and saved, and in the middle of it the program is killed, again and again."""
    rnd = random.Random(seed)
    lines = rnd.choice([1, 1000, 100000])
    base = "строка of the old text\n" * lines
    f = tmp_path / "text.txt"
    f.write_text(base, encoding="utf-8")
    two_names = rnd.random() < 0.3          # such a file is not replaced but written over
    if two_names:
        os.link(f, tmp_path / "second name.txt")
    count = 0
    kept = on_disk = base           # the text that the next window starts with
    for _i in range(4):
        t = start(f)
        wait_until(t, lambda: "Restore it?" in t.text() or "строка" in t.text())
        t.settle()
        if "Restore it?" in t.text():
            t.answer("y", "строка")
        # Everything that the text has been, the newest last. The words of a round are its first line.
        texts = [on_disk, kept, "\n" + kept]
        safe = 1                    # the newest of them that must survive
        line = ""
        t.keys("\x1b[1;5H", ENTER, UP, wait=0.02)       # ded has gone to where the cursor was
        for _j in range(rnd.randrange(1, 12)):
            count += 1
            line += "%d_" % count
            texts.append(line + "\n" + kept)
            t.keys("%d_" % count, wait=rnd.choice([0, 0, 0.02, 0.3]))
            if rnd.random() < 0.3:
                watched = rnd.random() < 0.5
                if watched:     # on a slow machine the message about the last time is still there
                    wait_until(t, lambda: line in t.text())
                    t.pump(0.5)
                    t.keys("\x1b[F", wait=0)        # End: a key hides a message, but not a quite new one
                    wait_until(t, lambda: "Saved" not in t.text())
                t.keys(F2, wait=0)
                if watched:
                    t.wait_for("Saved")
                    safe = len(texts) - 1
                else:
                    t.pump(rnd.random() * 0.3)
        if rnd.random() < 0.3:      # long enough for a copy of the unsaved text
            wait_until(t, lambda: line in t.text())
            t.pump(8 if lines < 100000 else 20)
            safe = len(texts) - 1
        how = rnd.choice([signal.SIGKILL, signal.SIGKILL, signal.SIGTERM, signal.SIGHUP])
        if how != signal.SIGKILL:   # then the text that is on the screen is kept too
            shown = [row.split()[-1] for row in t.text().split("\n") if row.split()]
            safe = max([safe] + [i for i, text in enumerate(texts) if text.split("\n")[0] in shown])
        t.kill(how)
        on_disk = f.read_bytes().decode("utf-8")
        found = [c.read_bytes().decode("utf-8") for c in copies(tmp_path)]

        def last(text):
            return max(i for i, other in enumerate(texts) if other == text)
        # Each copy is one of the texts, never a part of it. The file may be such a part only if it
        # is written over, and then there is a copy.
        assert all(text in texts for text in found), [text[:200] for text in found]
        assert on_disk in texts or two_names and found, on_disk[:200]
        assert max(last(text) for text in [on_disk, *found] if text in texts) >= safe, (
            texts[safe][:200], on_disk[:200], [text[:200] for text in found])
        kept = found[0] if found and found[0] != on_disk else on_disk       # the answer is "yes"
        if on_disk in texts and last(kept) < last(on_disk):   # saved after the copy
            kept = on_disk
            for c in copies(tmp_path):
                c.unlink()
    left = [p.name for p in tmp_path.iterdir() if p.name.endswith(".ded-recover")]
    assert not left


@pytest.mark.skipif(not hasattr(resource, "prlimit"), reason="only Linux changes the limits of another process")
@pytest.mark.parametrize("linked", [False, True])
def test_disk_that_is_full_for_a_while(start, tmp_path, linked):
    f = tmp_path / "text.txt"
    base = "old text\n" * 1000
    f.write_text(base, encoding="utf-8")
    if linked:
        os.link(f, tmp_path / "second name.txt")
    t = start(f, cls=Limited)
    t.wait_for("old text")
    t.keys("новое ")
    t.limit(4000)
    t.keys(F2)
    t.wait_for("Write error")
    t.keys("\x1b")
    t.wait_for("Not saved")
    if not linked:                  # there the old text cannot be put back either
        assert f.read_text(encoding="utf-8") == base
    t.pump(6)
    t.wait_for("No recovery copy")
    t.keys("текст ")
    t.wait_for("новое текст old text")
    t.limit(resource.RLIM_INFINITY)
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "новое текст " + base
    assert not copies(tmp_path)
    assert not [p.name for p in tmp_path.iterdir() if p.name.startswith(".ded-")]


@pytest.mark.skipif(not hasattr(resource, "prlimit"), reason="only Linux changes the limits of another process")
def test_encrypted_file_and_a_full_disk(start, tmp_path):
    f = tmp_path / "secret.txt"
    f.write_bytes(crypt.Lock(PASSWORD).seal(("тайна\n" * 2000).encode("utf-8")))
    old = f.read_bytes()
    t = start(f, cls=Limited)
    t.wait_for("Password")
    t.keys(PASSWORD, ENTER)
    t.wait_for("тайна")
    t.limit(4000)
    t.keys("новая ", F2)
    t.wait_for("Write error")
    t.keys("\x1b")
    t.wait_for("Not saved")
    assert f.read_bytes() == old
    t.limit(resource.RLIM_INFINITY)
    t.kill(signal.SIGTERM)
    for file in tmp_path.rglob("*"):        # nothing readable is left anywhere
        assert not file.is_file() or "новая".encode() not in file.read_bytes(), file
    assert [c.suffix for c in copies(tmp_path)] == [".age"]


def test_state_folder_that_cannot_be_written(start, tmp_path):
    """There is no place for a recovery copy: the text goes next to its file when the program ends."""
    (tmp_path / "state").write_text("a file, not a folder", encoding="utf-8")
    f = tmp_path / "text.txt"
    f.write_text("old text\n", encoding="utf-8")
    t = start(f)
    t.wait_for("old text")
    t.keys("новый ")
    t.kill(signal.SIGTERM)
    assert f.read_text(encoding="utf-8") == "old text\n"
    assert (tmp_path / "text.txt.ded-recover").read_text(encoding="utf-8") == "новый old text\n"


def test_folder_that_has_gone(start, tmp_path):
    folder = tmp_path / "folder"
    folder.mkdir()
    f = folder / "text.txt"
    f.write_text("old text\n", encoding="utf-8")
    t = start(f)
    t.wait_for("old text")
    f.unlink()
    folder.rmdir()
    t.keys("новый ", F2)
    t.wait_for("Write error")
    t.keys("\x1b")
    t.wait_for("Not saved")
    folder.mkdir()
    t.keys(F2)
    t.wait_for("Saved")
    t.quit()
    assert f.read_text(encoding="utf-8") == "новый old text\n"
