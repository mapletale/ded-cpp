#!/usr/bin/env python3
"""Runs the fuzzing programs side by side and shows what they have found.

    python tests/fuzz/run.py build/fuzz --minutes 60 [--corpus DIR] [--only books,text]

The corpus grows with every run: keep the folder to go on from the same place. The exit code is 1 if a
program has stopped; the input that did it is in DIR/found, and "build/fuzz/tests/fuzz/fuzz_NAME FILE"
repeats it.
"""

import argparse
import os
import pathlib
import re
import subprocess
import sys

NAMES = ["books", "crypt", "document", "editor", "files", "input", "settings", "text"]
LONGEST = {"books": 6000, "crypt": 3000, "document": 3000, "editor": 4000, "files": 1000, "input": 300, "settings": 1500,
           "text": 1500}

PAGE = """<html><head><title>T &amp; t</title></head><body><h1 id="a">One</h1><p>Text<sup>1</sup> <b>b</b><br/>line</p>
<ol><li>x</li></ol><pre>a
 b</pre><blockquote><p>q</p></blockquote><table><tr><td>1</td><td>2</td></tr></table><h2 id="b">Two</h2><hr/><p>end</p></body></html>"""
FB2 = """<?xml version="1.0" encoding="utf-8"?><FictionBook xmlns:l="x"><description><title-info><author><first-name>A</first-name>
<last-name>B</last-name></author><book-title>T</book-title></title-info></description><body><title><p>T</p></title><epigraph><p>e</p>
<text-author>a</text-author></epigraph><section><title><p>1</p></title><p>text<a l:href="#n1" type="note">1</a></p><subtitle>* * *</subtitle>
<poem><stanza><v>v</v></stanza></poem><cite><p>c</p></cite><table><tr><td>x</td></tr></table><section><p>in</p></section></section></body>
<body name="notes"><section id="n1"><title><p>1</p></title><p>note</p></section></body></FictionBook>"""
EPUB = "\0".join([
    '<container><rootfiles><rootfile full-path="o/p.opf"/></rootfiles></container>',
    '<package><metadata><title>T</title><creator>A</creator></metadata><manifest><item id="a" href="a.xhtml" media-type="x/html"/>'
    '<item id="b" href="b.xhtml" media-type="x/html"/><item id="n" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'
    '<item id="v" href="nav.xhtml" properties="nav"/></manifest><spine toc="n"><itemref idref="a"/><itemref idref="b"/></spine></package>',
    PAGE, PAGE,
    '<ncx><navMap><navPoint><navLabel><text>One</text></navLabel><content src="a.xhtml#a"/></navPoint></navMap></ncx>',
    '<html><body><nav type="toc"><ol><li><a href="a.xhtml#b">Two</a></li><li><a href="b.xhtml">B</a></li></ol></nav></body></html>'])
DOCX = "\0".join([
    '<w:document><w:body><w:p><w:pPr><w:pStyle w:val="H"/></w:pPr><w:r><w:t>One</w:t></w:r></w:p><w:p><w:pPr><w:outlineLvl w:val="1"/></w:pPr>'
    '<w:r><w:t>Two</w:t></w:r></w:p><w:p><w:r><w:t>a</w:t><w:br/><w:tab/><w:t>b</w:t></w:r></w:p><w:tbl><w:tr><w:tc><w:p><w:r><w:t>c</w:t></w:r>'
    '</w:p></w:tc></w:tr></w:tbl></w:body></w:document>',
    '<w:styles><w:style w:styleId="H"><w:name w:val="heading 1"/></w:style></w:styles>', '<x><title>T</title><creator>A</creator></x>'])
ODT = "\0".join([
    '<d><body><text><h outline-level="1">One</h><p>a<s c="3"/>b<line-break/>c<note><note-citation>1</note-citation><note-body><p>n</p>'
    '</note-body></note></p><list><list-item><p>i</p></list-item></list><table><table-row><table-cell><p>x</p></table-cell></table-row></table>'
    '</text></body></d>', '<m><title>T</title></m>', ''])
MARKDOWN = "# One\n\nSome *text* `code` [link](a) **b**\nmore\n\n## Two\n> quote\n- item\n1. item\n\n```\nx\n```\n| a | b |\n|---|---|\nTitle\n===\n"
PLAIN = "CHAPTER I\n\nThe quick brown fox jumps\nover the lazy dog and runs\naway.\n\n* * *\n\nГлава 2\n\n  Verse\n  more\n"
AGE = ("age-encryption.org/v1\n-> scrypt AAAAAAAAAAAAAAAAAAAAAA 10\nAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\n"
       "--- AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\n" + "x" * 40)
JSON = '{"theme": "light", "tab_width": 4, "recent": ["/a"], "positions": {"/a": [1, 2]}, "bookmarks": {"/a": [1]}, "x": [1.5e3, null, "\\udc80\\u0041"]}'

SEEDS = {
    "books": [chr(i) + text for i, text in enumerate([FB2, PAGE, MARKDOWN, PLAIN, EPUB, DOCX, ODT, FB2] * 2)],
    "crypt": ["\0" + AGE, "\1text" * 20, "\2text" * 50],
    "files": ["text\nПривет\r\n", b"\xff\xfea\0\n\0", b"\xef\xbb\xbfx\ry\r", "Привет, мир".encode("cp1251"), "Привет, мир".encode("koi8-r")],
    "input": ["\0\x1b[1;5A\x1b[200~paste\r\n\x1b[201~", "\1\x1b[<0;10;5M\x1b[M abc\x1b[27;5;97~\x1b[97;5u\x1bOP\x1b\x1bxя"],
    "settings": [chr(i) + text for i in range(4) for text in [JSON, "teh=the\nqq\tQ\n", '{"t": "2026-01-05T10:00:00", "path": "/a"}\n' * 2]],
    "text": ["(a+)\\1[^b]{2,3}(?<n>x)", "12*3 + sqrt(4) = 1 234,56 10%", 'if (x == "a\\n") return 1.5; // end', PLAIN, MARKDOWN],
}
WORDS = {
    "books": re.findall(r"</?[\w:]+[^<>]*>", FB2 + PAGE + EPUB + DOCX + ODT) + ["&amp;", "&#1;", "&#x10FFFF;", "&nbsp;", "<!--", "-->", "<![CDATA["],
    "crypt": ["age-encryption.org/v1\n", "-> scrypt ", "-> X25519 ", "\n--- ", "-----BEGIN AGE ENCRYPTED FILE-----\n", "-----END AGE ENCRYPTED FILE-----"],
    "input": ["\x1b[", "\x1bO", "\x1b[<", "\x1b[M", "\x1b[200~", "\x1b[201~", ";5", "~", "\x1b[?1;2c"],
    "settings": re.findall(r'"\w+"', JSON) + ["\\ud800", "\\udc80", "[[", "1e999", "null", "true"],
    "text": ["\\w", "(?<=", "(?P<", "\\g<", "sqrt(", "^", "**", "%", "=", "/*", "*/", '"""', "```", "<!--", "&amp;", "1 000", "1e99"],
}


def data(text):
    return text if isinstance(text, bytes) else text.encode()


def dictionary(words):
    lines = set()
    for word in words:
        lines.add('"%s"' % "".join(chr(b) if 32 <= b < 127 and chr(b) not in '"\\' else "\\x%02X" % b for b in data(word)))
    return "\n".join(sorted(lines)) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=pathlib.Path)
    parser.add_argument("--minutes", type=float, default=10)
    parser.add_argument("--corpus", type=pathlib.Path, default=pathlib.Path("fuzz-corpus"))
    parser.add_argument("--only", default=",".join(NAMES))
    options = parser.parse_args()
    corpus = options.corpus.resolve()
    found = corpus / "found"
    found.mkdir(parents=True, exist_ok=True)
    known = set(found.iterdir())
    running = {}
    for name in options.only.split(","):
        folder = corpus / name
        folder.mkdir(exist_ok=True)
        for i, seed in enumerate(SEEDS.get(name, [])):
            (folder / ("seed%d" % i)).write_bytes(data(seed))
        words = corpus / (name + ".dict")
        words.write_text(dictionary(WORDS.get(name, ["a"])))
        log = open(corpus / (name + ".log"), "wb")
        command = [options.build.resolve() / "tests/fuzz" / ("fuzz_" + name), folder, "-dict=%s" % words, "-timeout=20", "-rss_limit_mb=4096",
                   "-malloc_limit_mb=2048", "-max_len=%d" % LONGEST[name], "-max_total_time=%d" % (options.minutes * 60),
                   "-artifact_prefix=%s/%s-" % (found, name), "-print_final_stats=1", "-reload=0"]
        running[name] = subprocess.Popen([str(part) for part in command], stdout=log, stderr=log, cwd=corpus)
    failed = False
    for name, process in running.items():
        code = process.wait()
        log = (corpus / (name + ".log")).read_text(errors="replace")
        runs = re.search(r"number_of_executed_units: (\d+)", log)
        print("%-9s %12s inputs  %s" % (name, runs[1] if runs else "?", "no mistakes" if code == 0 else "STOPPED, exit code %d" % code))
        if code != 0:
            failed = True
            print("\n".join(log.splitlines()[-60:]))
    for path in sorted(set(found.iterdir()) - known):
        print("found:", os.path.relpath(path))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
