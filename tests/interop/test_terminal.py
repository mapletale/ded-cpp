"""A real pseudo-terminal: the keys, the screen, and what is left of the terminal afterwards."""

import os
import re
import signal
import sys
import time

import pytest

if sys.platform == "win32":
    pytest.skip("see test_terminal_windows.py", allow_module_level=True)
import pyte  # noqa: E402
# The child calls exec at once, so the threads of the parent do not matter
pytestmark = pytest.mark.filterwarnings("ignore:.*fork.*:DeprecationWarning")

import fcntl  # noqa: E402
import pty  # noqa: E402
import select  # noqa: E402
import struct  # noqa: E402
import termios  # noqa: E402

TOOL = os.path.join(os.path.dirname(os.environ["DED_TESTTOOL"]), "ded_termtool")


class Term:
    def __init__(self, rows=24, cols=60, term="xterm-256color", command=None, **env):
        self.size = rows, cols
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        self.before = termios.tcgetattr(slave)
        self.pid = os.fork()
        if self.pid == 0:
            os.close(master)
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
            for fd in range(3):
                os.dup2(slave, fd)
            os.closerange(3, 100)
            environment = dict(os.environ, TERM=term, **env)
            environment.pop("COLORTERM", None)
            command = command or [TOOL]
            os.execve(command[0], command, environment)
        self.fd, self.slave = master, slave
        os.set_blocking(master, False)
        self.screen = pyte.Screen(cols, rows)
        self.stream = pyte.ByteStream(self.screen)
        self.raw = b""
        self.status = None

    def pump(self, seconds=0.0):
        end = time.time() + seconds
        while True:
            if select.select([self.fd], [], [], max(0, min(0.02, end - time.time())))[0]:
                data = os.read(self.fd, 65536)
                self.raw += data
                self.stream.feed(data)
                if data:
                    continue
            if time.time() >= end:
                return self

    def keys(self, data):
        data = data if isinstance(data, bytes) else data.encode()
        end = time.time() + 60
        while data:                 # reading meanwhile, or both sides may wait for each other
            assert time.time() < end, "the program does not read:\n" + self.text()
            if select.select([], [self.fd], [], 0.02)[1]:
                try:
                    data = data[os.write(self.fd, data[:1000]):]
                except BlockingIOError:
                    pass
            self.pump()
        return self

    def text(self):
        return "\n".join(line.rstrip() for line in self.screen.display)

    def wait_for(self, needle, seconds=20):
        end = time.time() + seconds
        while needle not in self.text():
            assert time.time() < end, "%r is not on the screen:\n%s" % (needle, self.text())
            self.pump(0.02)
        return self

    def resize(self, rows, cols):
        self.screen.resize(rows, cols)
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))

    def wait(self, seconds=20):
        end = time.time() + seconds
        while self.status is None:
            assert time.time() < end, "still running:\n" + self.text()
            if self.fd is not None:
                self.pump(0.02)
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.status = status
                if self.fd is not None:
                    self.pump(0.05)
        return self.status

    def close(self):
        if self.status is None:
            os.kill(self.pid, signal.SIGKILL)
        # First of all: on macOS a process does not end until the terminal has taken what it has written
        for fd in (self.fd, self.slave):
            if fd is not None:
                os.close(fd)
        if self.status is None:
            os.waitpid(self.pid, 0)


@pytest.fixture
def term():
    made = []

    def start(*args, **kw):
        made.append(Term(*args, **kw))
        return made[-1]
    yield start
    for t in made:
        t.close()


def check_restored(t):
    if sys.platform != "darwin":    # there the terminal is gone together with the first process of its session
        assert termios.tcgetattr(t.slave) == t.before
    left = t.raw[t.raw.rindex(b"\x1b[?1000l"):]
    for command in (b"\x1b[?2004l", b"\x1b[?7h", b"\x1b[?25h", b"\x1b[0m", b"\x1b[0 q"):
        assert command in left


def test_keys_mouse_and_paste(term):
    t = term()
    t.wait_for("ready Привет 日本 24x60")
    t.keys("я").wait_for("key:я")
    t.keys("\x1b[1;5D").wait_for("key:C-Left")
    t.keys("\x1bч").wait_for("key:M-x")
    t.keys("\x1b").wait_for("key:Esc")
    t.keys("\x1a\x03\x13\x1c").wait_for("key:C-\\")
    assert "key:C-z\nkey:C-c\nkey:C-s" in t.text()
    t.keys("\x1b[<0;10;5M").wait_for("mouse:0:1:4:9")
    t.keys("\x1b[200~" + "строка\r" * 20000 + "\x1b[201~").wait_for("paste:140000:строка")
    assert t.screen.cursor.x == 3
    t.keys("\x11")
    assert t.wait() == 0
    assert b"\x1b[?1049l" in t.raw and t.raw.endswith(b"bye\r\n")
    check_restored(t)


def test_the_size_changes(term):
    t = term()
    t.wait_for("24x60")
    t.resize(10, 100)
    t.wait_for("10x100")
    t.wait_for("resize")
    t.resize(1, 1)
    t.pump(0.3)
    t.resize(12, 40)
    t.wait_for("12x40")
    # a resize while the program is busy is not lost
    t.keys("\x17").pump(0.3)
    t.resize(15, 50)
    t.wait_for("15x50")


@pytest.mark.parametrize("number", [signal.SIGTERM, signal.SIGINT, signal.SIGHUP])
def test_asked_to_stop(term, tmp_path, number):
    t = term(TERMTOOL_SAVED=str(tmp_path / "f"))
    t.wait_for("ready")
    os.kill(t.pid, number)
    assert os.waitstatus_to_exitcode(t.wait()) == 128 + number
    assert (tmp_path / "f").read_text() == "saved"
    check_restored(t)


def test_a_second_signal_does_not_cut_saving_short(term, tmp_path):
    t = term(TERMTOOL_SAVED=str(tmp_path / "f"))
    t.wait_for("ready")
    t.keys("\x17").pump(0.2)            # busy for a second
    for _i in range(5):
        os.kill(t.pid, signal.SIGTERM)
        os.kill(t.pid, signal.SIGHUP)
    t.wait()
    assert (tmp_path / "f").read_text() == "saved"


def test_the_window_is_closed(term, tmp_path):
    t = term(TERMTOOL_SAVED=str(tmp_path / "f"))
    t.wait_for("ready")
    os.close(t.fd)
    os.close(t.slave)
    t.fd = t.slave = None
    t.wait()
    assert (tmp_path / "f").read_text() == "saved"


def test_a_crash_leaves_a_usable_terminal(term):
    t = term()
    t.wait_for("ready")
    t.keys("\x18")
    assert os.WTERMSIG(t.wait()) == signal.SIGABRT
    check_restored(t)


@pytest.mark.parametrize("key", ["\x11", "\x18"])
def test_the_shell_gets_its_terminal_back(term, tmp_path, key):
    """The program is started from a shell and ends by itself or crashes."""
    t = term(command=["/bin/sh", "-c", 'stty -g > "$1/before"; "$2"; stty -g > "$1/after"', "sh", str(tmp_path), TOOL])
    t.wait_for("ready")
    assert (tmp_path / "before").read_text().strip()
    t.keys(key)
    t.wait()
    before, after = ((tmp_path / name).read_text() for name in ("before", "after"))
    if sys.platform == "darwin":    # the kernel sets PENDIN by itself: it will look at the unread input again
        after = re.sub("lflag=([0-9a-f]+)", lambda m: "lflag=%x" % (int(m[1], 16) & ~0x20000000), after)
    assert after == before


def test_stopped_and_continued(term):
    t = term()
    t.wait_for("ready")
    os.kill(t.pid, signal.SIGSTOP)
    termios.tcsetattr(t.slave, termios.TCSANOW, t.before)      # as a shell does
    t.stream.feed(b"\x1b[2J\x1b[1;1Hshell")
    os.kill(t.pid, signal.SIGCONT)
    t.wait_for("ready").wait_for("resize")
    assert "shell" not in t.text()
    t.keys("\x03").wait_for("key:C-c")


def test_linux_console(term):
    t = term(term="linux")
    t.wait_for("ready")
    t.keys("\x1b[[A").wait_for("key:F1")
    t.keys("\x11")
    t.wait()
    assert b"1049" not in t.raw and b"38;5" not in t.raw and b" q" not in t.raw
    assert b"\x1b[?6c" not in t.raw and t.raw.endswith(b"\x1b[H\x1b[2Jbye\r\n")


def test_monochrome(term):
    t = term(term="vt220")
    t.wait_for("ready")
    assert set(re.findall(rb"\x1b\[([0-9;]*)m", t.raw)) == {b"0", b"0;7"}


@pytest.mark.parametrize("name", ["dumb", ""])
def test_a_terminal_that_can_do_nothing(term, name):
    t = term(term=name)
    assert os.waitstatus_to_exitcode(t.wait()) == 1
    assert b"termtool: this terminal cannot" in t.raw and b"\x1b" not in t.raw


def test_input_from_a_pipe(term):
    """The keys come from the terminal even if the standard input is something else."""
    t = term(command=["/bin/sh", "-c", "echo text | '%s' | cat" % TOOL])
    t.wait_for("ready")
    t.keys("я").wait_for("key:я")
    t.keys("\x11")
    assert t.wait() == 0
    check_restored(t)
