"""A real console of Windows (ConPTY)."""

import os
import subprocess
import sys
import threading
import time

import pytest

if sys.platform != "win32":
    pytest.skip("Windows only", allow_module_level=True)
pyte = pytest.importorskip("pyte")
winpty = pytest.importorskip("winpty")

TOOL = os.path.join(os.path.dirname(os.environ["DED_TESTTOOL"]), "ded_termtool.exe")


class Term:
    def __init__(self, rows=24, cols=60, **env):
        self.p = winpty.PtyProcess.spawn([TOOL], dimensions=(rows, cols), env=dict(os.environ, **env))
        self.screen = pyte.Screen(cols, rows)
        self.stream = pyte.Stream(self.screen)
        self.raw = ""
        self.lock = threading.Lock()
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        while True:
            try:
                data = self.p.read(65536)
            except (EOFError, OSError):
                return
            with self.lock:
                self.raw += data
                self.stream.feed(data)

    def text(self):
        with self.lock:
            return "\n".join(line.rstrip() for line in self.screen.display)

    def keys(self, data):
        self.p.write(data)
        return self

    def wait_for(self, needle, seconds=20):
        end = time.time() + seconds
        while needle not in self.text():
            assert time.time() < end, "%r is not on the screen:\n%s\n%r" % (needle, self.text(), self.raw[-1500:])
            time.sleep(0.05)
        return self

    def wait(self, seconds=20):
        end = time.time() + seconds
        while self.p.isalive():
            assert time.time() < end, "still running:\n" + self.text()
            time.sleep(0.05)


@pytest.fixture
def term():
    made = []

    def start(**kw):
        made.append(Term(**kw))
        return made[-1]
    yield start
    for t in made:
        if t.p.isalive():
            t.p.terminate(force=True)


def test_keys_and_the_screen(term):
    t = term()
    t.wait_for("ready Привет 日本")
    t.wait_for("24x60")
    t.keys("я").wait_for("key:я")
    t.keys("😀").wait_for("key:😀")
    t.keys("\x1b[1;5D").wait_for("key:C-Left")
    t.keys("\x1b[1;2A").wait_for("key:S-Up")
    t.keys("\x1bx").wait_for("key:M-x")
    t.keys("\x1b[15~").wait_for("key:F5")
    t.keys("\x03").wait_for("key:C-c")
    t.keys("\r").wait_for("key:Enter")
    t.keys("\x7f").wait_for("key:Backspace")
    t.keys("\x11")
    t.wait()


def test_paste(term):
    t = term()
    t.wait_for("ready")
    t.keys("\x1b[200~один\r\nдва\x1b[201~").wait_for("paste:8:один")


def test_the_size_changes(term):
    t = term()
    t.wait_for("24x60")
    with t.lock:
        t.screen.resize(30, 90)
    t.p.setwinsize(30, 90)
    t.wait_for("30x90")


def test_the_window_is_closed(tmp_path):
    """The console goes away: Windows only calls a handler, and the program must save in it."""
    script = """if 1:
        import os, sys, threading, time, winpty
        p = winpty.PtyProcess.spawn([sys.argv[1]], dimensions=(24, 60))
        def drain():
            while True:
                try:
                    p.read(65536)
                except Exception:
                    return
        threading.Thread(target=drain, daemon=True).start()
        time.sleep(2)
        os._exit(0)
    """
    subprocess.run([sys.executable, "-c", script, TOOL], timeout=60, check=True,
                   env=dict(os.environ, TERMTOOL_SAVED=str(tmp_path / "f")))
    end = time.time() + 15
    while not (tmp_path / "f").exists() and time.time() < end:
        time.sleep(0.1)
    assert (tmp_path / "f").read_text() == "saved"
