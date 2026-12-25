"""Tests that compare this program with the original ded and with the age program.

The programs come from the environment: DED (the editor) and DED_TESTTOOL (tests/testtool.cpp).
"""

import os
import subprocess

import pytest

DED = os.environ["DED"]
TOOL = os.environ["DED_TESTTOOL"]


class Tool:
    def __init__(self, folder):
        self.folder = folder
        self.count = 0

    def file(self, data=None):
        self.count += 1
        path = self.folder / ("f%d" % self.count)
        if data is not None:
            path.write_bytes(data)
        return path

    def run(self, command, data, *args):
        """Return what the command printed and what it wrote."""
        out = self.file()
        full = [TOOL, command, self.file(data)] + [out if a is OUT else a for a in args]
        done = subprocess.run([str(a) for a in full], capture_output=True, text=True, timeout=1200)
        assert done.returncode == 0, done.stderr
        return done.stdout.strip(), out.read_bytes() if out.exists() else None

    def seal(self, plain, password, work=10, armored=False):
        extra = ["-a"] if armored else []
        return self.run("seal", plain, OUT, self.file(password.encode()), work, *extra)[1]

    def open(self, data, password):
        return self.run("open", data, OUT, self.file(password.encode()))


OUT = object()


@pytest.fixture
def tool(tmp_path):
    return Tool(tmp_path)
