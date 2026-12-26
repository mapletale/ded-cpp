"""A pseudo-terminal of Linux and macOS with a program in it."""

import fcntl
import os
import pty
import select
import signal
import struct
import termios
import time


class Terminal:
    exited = None       # the status from waitpid()

    @staticmethod
    def folders(tmp_path):
        """Where the program keeps its files, and no other programs: tests that run together would share the clipboard."""
        return dict(XDG_CONFIG_HOME=str(tmp_path / "cfg"), XDG_STATE_HOME=str(tmp_path / "state"),
                    XDG_DATA_HOME=str(tmp_path / "data"), TMPDIR=str(tmp_path / "tmp"), PATH=str(tmp_path / "no programs"))

    def start(self, command, env, folder):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            # Before the program starts, or it may see another size first
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack("HHHH", self.rows, self.cols, 0, 0))
            os.chdir(folder)
            signal.signal(signal.SIGHUP, signal.SIG_DFL)    # "nohup pytest" ignores it, and so would ded
            self.execute(command, env)

    def execute(self, command, env):
        os.execve(command[0], command, env)

    def receive(self, wait=0.0):
        """What the program has sent; b"" if nothing came in time, None if nothing will come any more."""
        if not select.select([self.fd], [], [], wait)[0]:
            return b""
        try:
            return os.read(self.fd, 65536) or None
        except OSError:
            return None

    def transmit(self, text):
        os.write(self.fd, text.encode("utf-8", "surrogateescape"))

    def look_at_exit(self):
        if self.exited is None:
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                self.exited = status

    def exit_code(self):
        return os.waitstatus_to_exitcode(self.exited)

    def stop(self, number=signal.SIGKILL):
        os.kill(self.pid, number)

    def close_window(self):
        """The person closes the window of the terminal."""
        os.close(self.fd)
        end = time.time() + 60
        while self.exited is None and time.time() < end:
            self.look_at_exit()
            time.sleep(0.02)
        assert self.exited is not None, "still running"

    def set_size(self, rows, cols):
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))

    def close(self):
        os.close(self.fd)
