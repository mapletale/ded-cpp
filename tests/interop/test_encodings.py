"""Files are read and written exactly as the original ded does it."""

import random

import pytest
from ded import encodings
from ded.buffer import Buffer

from conftest import OUT

WORDS = ("Съешь же ещё этих мягких булок «Ёлки» — №5 Où est café naïve Zoë brûlée œuvre plain ASCII x²y ½ "
         "Straße 100€ Вася+Petя").split()
CODECS = ["utf-8", "utf-8-sig", "cp1251", "koi8_r", "cp866", "utf-16", "iso8859_5", "cp1252", "latin-1"]
ENDS = {"\n": "0", "\r\n": "1", "\r": "2"}


def samples():
    rnd = random.Random(7)
    for i in range(150):
        words = [rnd.choice(WORDS) for _i in range(rnd.randint(1, 30))]
        text = "".join(w + rnd.choice([" ", " ", ", ", "\n", "\r\n", "\r"][:rnd.choice([3, 4, 6])]) for w in words)
        yield text.encode(rnd.choice(CODECS), "replace")
    hard = b"\xd0\xd1\x80\x81\xb0\xbf\xc0\xe0\xff\xfe\x00\r\n az\xe9\xf1\x98"
    for i in range(150):
        yield bytes(rnd.choice(hard) for _i in range(rnd.randint(0, 80)))
    for i in range(60):     # UTF-8 with a few wrong bytes, on both sides of the limit
        data = bytearray(("Привет, мир! " * rnd.randint(1, 12)).encode())
        for _i in range(rnd.randint(1, 5)):
            data[rnd.randrange(len(data))] = rnd.choice(hard)
        yield bytes(data)


SAMPLES = list(samples())


@pytest.mark.parametrize("part", range(6))
def test_the_same_text_and_the_same_file(tool, part, tmp_path):
    for i, data in enumerate(SAMPLES[part::6]):
        b = Buffer()
        b.set_data(data)
        where = (part, i, data)
        said, text = tool.run("text", data, "auto", OUT)
        codec, end, mixed, lossy = said.split()
        assert codec == b.encoding, where
        assert (end, mixed, lossy) == (ENDS[b.eol], str(int(b.mixed_eol)), str(int(b.lossy))), where
        if not b.lossy:
            assert text == b.text().encode("utf-32-le", "surrogatepass"), where
            assert tool.run("save", data, "auto", OUT)[1] == b.encode(), where


@pytest.mark.parametrize("codec", CODECS)
def test_a_chosen_encoding(tool, codec):
    for data in SAMPLES[::12]:
        b = Buffer()
        b.set_data(data, codec)
        if b.lossy:
            continue
        said, text = tool.run("text", data, codec, OUT)
        assert said.split()[0] == codec
        assert text == b.text().encode("utf-32-le", "surrogatepass"), data
        assert tool.run("save", data, codec, OUT)[1] == b.encode(), data


def test_the_code_pages(tool):
    data = bytes(range(256))
    for codec in ("cp1251", "koi8_r", "cp866", "iso8859_5", "cp1252", "latin-1"):
        text = tool.run("text", data, codec, OUT)[1]
        assert text.decode("utf-32-le", "surrogatepass") == encodings.decode(data, codec)[0], codec
