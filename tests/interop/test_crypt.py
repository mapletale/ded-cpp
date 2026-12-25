"""Encrypted files go both ways between this program, the original ded and age."""

import hashlib
import os
import shutil
import subprocess
import sys
import time
import zipfile
import zlib

import pytest
from ded import crypt

from conftest import DED

KIT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "age-testkit.zip")
PASSWORD = "correct horse Пароль й é"
SIZES = [0, 1, crypt.CHUNK - 1, crypt.CHUNK, crypt.CHUNK + 1, 3 * crypt.CHUNK + 5]


@pytest.fixture(autouse=True)
def cheap(request, monkeypatch):
    if "real_work" not in request.keywords:
        monkeypatch.setattr(crypt, "WORK", 10)


@pytest.mark.parametrize("armored", [False, True])
@pytest.mark.parametrize("size", SIZES)
def test_original_ded_opens_our_files(tool, size, armored):
    text = os.urandom(size)
    plain, lock = crypt.unlock(tool.seal(text, PASSWORD, armored=armored), PASSWORD)
    assert plain == text and lock.armored == armored


@pytest.mark.parametrize("armored", [False, True])
@pytest.mark.parametrize("size", SIZES)
def test_we_open_files_of_original_ded(tool, size, armored):
    text = os.urandom(size)
    data = crypt.Lock(PASSWORD, armored=armored).seal(text)
    assert tool.open(data, PASSWORD) == ("success", text)
    assert tool.open(data, "other")[0] == "password"


@pytest.mark.real_work
def test_files_with_the_real_cost_of_a_password(tool):
    text = "Привет, мир\n".encode()
    assert crypt.unlock(tool.seal(text, PASSWORD, work=0), PASSWORD)[0] == text
    assert tool.open(crypt.Lock(PASSWORD).seal(text), PASSWORD) == ("success", text)


def test_recovery_copies_of_original_ded(tool):
    lock = crypt.Lock(PASSWORD)
    for text in (b"one", b"two"):
        assert tool.open(lock.seal_copy(text), PASSWORD) == ("success", text)


def _vectors():
    with zipfile.ZipFile(KIT) as z:
        return z.namelist()


@pytest.mark.parametrize("name", _vectors())
def test_official_age_vectors(tool, name):
    """https://github.com/C2SP/CCTV/tree/main/age. The same answer as the original ded, which is
    checked against the expected answers in its own tests, and the expected answer itself."""
    with zipfile.ZipFile(KIT) as z:
        info, _x, data = z.read(name).partition(b"\n\n")
    info = dict(line.split(": ", 1) for line in info.decode().split("\n"))
    if info.get("compressed") == "zlib":
        data = zlib.decompress(data)
    password = info.get("passphrase", "none")
    try:
        expected = "success", crypt.unlock(data, password)[0]
    except crypt.Damaged as e:
        expected = "damaged", e.plain
    except crypt.CryptError as e:
        expected = e.kind, None
    result, plain = tool.open(data, password)
    assert (result, plain) == expected
    if "passphrase" in info:
        assert (result == "success") == (info["expect"] == "success")
        if result == "success":
            assert hashlib.sha256(plain).hexdigest() == info["payload"]


# ---------------------------------------------------------------- in a terminal
posix = pytest.mark.skipif(sys.platform == "win32", reason="needs a pseudo-terminal")


def talk(command, answers, timeout=60):
    """Run a command in a terminal and type an answer after each question that ends with ": "."""
    import pty
    import select
    pid, fd = pty.fork()
    if pid == 0:
        os.execvp(str(command[0]), [str(c) for c in command])
    seen, asked, end = b"", 0, time.time() + timeout
    answers = list(answers)
    while time.time() < end:
        if not select.select([fd], [], [], 0.2)[0]:
            continue
        try:
            part = os.read(fd, 65536)
        except OSError:         # Linux says so when the program has ended
            break
        if not part:
            break
        seen += part
        if answers and seen.count(b": ") > asked and seen.endswith(b": "):
            asked = seen.count(b": ")
            time.sleep(0.2)     # the program has to switch the echo off first
            os.write(fd, answers.pop(0).encode() + b"\r")
    os.close(fd)
    return os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]), seen.decode("utf-8", "replace")


@posix
def test_check_asks_in_the_terminal(tool, tmp_path):
    a, b, c = (tmp_path / n for n in ("a.txt", "b.txt", "открытый.txt"))
    a.write_bytes(tool.seal(b"12345", PASSWORD))
    b.write_bytes(tool.seal(b"123", PASSWORD))
    c.write_text("open")
    code, text = talk([DED, "--check", a, b, c], [PASSWORD, ""])
    assert code == 0 and "OK, 5 bytes" in text and "OK, 3 bytes" in text and "открытый.txt" in text
    assert "Пароль" not in text and "correct" not in text       # it is never shown
    code, text = talk([DED, "--check", a], ["wrong"])
    assert code == 1 and "[password]" in text


@posix
@pytest.mark.skipif(shutil.which("age") is None, reason="the age program is not installed")
def test_age_program(tool, tmp_path):
    text = os.urandom(200000)
    ours = tmp_path / "ours.age"
    ours.write_bytes(tool.seal(text, "four random words"))
    code, said = talk(["age", "-d", "-o", tmp_path / "plain", ours], ["four random words"])
    assert code == 0, said
    assert (tmp_path / "plain").read_bytes() == text

    (tmp_path / "in").write_bytes(text)
    for options in ([], ["-a"]):
        theirs = tmp_path / "theirs.age"
        theirs.unlink(missing_ok=True)
        code, said = talk(["age", "-p"] + options + ["-o", theirs, tmp_path / "in"],
                          ["four random words"] * 2)
        assert code == 0, said
        assert tool.open(theirs.read_bytes(), "four random words") == ("success", text)


def test_check_without_a_file():
    done = subprocess.run([DED, "--check"], capture_output=True, text=True, timeout=30)
    assert done.returncode == 2 and "--check" in done.stderr
