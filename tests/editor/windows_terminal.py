"""A console of Windows (ConPTY) with a program in it."""

import ctypes
import os
import queue
import signal
import subprocess
import threading
from ctypes import wintypes

import winpty

_own_clipboard = False


def own_clipboard():
    """Tests that run together would share the clipboard. It belongs to a window station, so this process and
    the programs that it starts get a station of their own."""
    global _own_clipboard
    if _own_clipboard:
        return
    user = ctypes.WinDLL("user32", use_last_error=True)
    user.CreateWindowStationW.restype = wintypes.HANDLE
    user.CreateWindowStationW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p]
    user.SetProcessWindowStation.argtypes = [wintypes.HANDLE]
    user.CreateDesktopW.restype = wintypes.HANDLE
    user.CreateDesktopW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, ctypes.c_void_p, wintypes.DWORD,
                                    wintypes.DWORD, ctypes.c_void_p]
    everything = 0x10000000     # GENERIC_ALL
    station = user.CreateWindowStationW("ded-test-%d" % os.getpid(), 0, everything, None)
    if not station or not user.SetProcessWindowStation(station) or \
            not user.CreateDesktopW("default", None, None, 0, everything, None):
        raise ctypes.WinError(ctypes.get_last_error())
    _own_clipboard = True


class Terminal:
    exited = None       # the exit code

    @staticmethod
    def folders(tmp_path):
        return dict(APPDATA=str(tmp_path / "cfg"), LOCALAPPDATA=str(tmp_path / "state"), TEMP=str(tmp_path / "tmp"),
                    TMP=str(tmp_path / "tmp"), PATH=os.path.join(os.environ["SystemRoot"], "System32"))

    def start(self, command, env, folder):
        own_clipboard()
        self.pty = winpty.PTY(self.cols, self.rows, backend=winpty.Backend.ConPTY)
        self.pty.spawn(command[0], cmdline=" " + subprocess.list2cmdline(command[1:]), cwd=folder,
                       env="".join("%s=%s\0" % pair for pair in env.items()))
        self.pid = self.pty.pid
        self.arrived = queue.SimpleQueue()
        threading.Thread(target=self._read, args=(self.pty, self.arrived), daemon=True).start()

    @staticmethod
    def _read(pty, arrived):
        try:
            while not pty.iseof():
                data = pty.read(blocking=True)
                if data:
                    arrived.put(data.encode("utf-8", "replace"))
        except winpty.WinptyError:
            pass            # the program has ended

    def receive(self, wait=0.0):
        """What the program has sent; b"" if nothing came in time, None if nothing will come any more."""
        try:
            return self.arrived.get(timeout=wait) if wait else self.arrived.get_nowait()
        except queue.Empty:
            return b"" if self.pty is not None and self.pty.isalive() else None

    def transmit(self, text):
        self.pty.write(text)

    def look_at_exit(self):
        if self.exited is None and not self.pty.isalive():
            self.exited = self.pty.get_exitstatus()

    def exit_code(self):
        return self.exited

    def stop(self, number=signal.SIGTERM):
        os.kill(self.pid, signal.SIGTERM)       # ends it at once, whatever the number

    def close_window(self):
        """The person closes the window of the console."""
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        process = kernel.OpenProcess(0x00100000, False, self.pid)       # SYNCHRONIZE
        assert process, "already ended"
        self.pty.cancel_io()                    # the other thread lets it go too
        self.pty = None                         # and with it the console goes away
        ended = kernel.WaitForSingleObject(process, 60000) == 0
        kernel.CloseHandle(process)
        assert ended, "still running"
        self.exited = -1

    def set_size(self, rows, cols):
        self.pty.set_size(cols, rows)

    def close(self):
        self.pty = None
