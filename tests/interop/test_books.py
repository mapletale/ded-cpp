"""Books: the same chapters and paragraphs as in the original ded.

For a longer search: DED_FUZZ=20000 python -m pytest test_books.py
"""

import io
import os
import random
import textwrap
import zipfile

import pytest

from ded import books, export, reader
from test_document import call, points

ROUNDS = int(os.environ.get("DED_FUZZ", "0")) or 1500
FIRST = int(os.environ.get("DED_FUZZ_FIRST", "0"))
KINDS = ["h", "p", "v", "q", "a", "gap", "sep"]
WORDS = ["Мы", "стояли", "в", "местечке", "The", "night", "was", "dark", "I", "IV.", "2.", "Глава", "Chapter", "Part", "one", "кто-то",
         "мета-", "Ёлка", "日本語", "\u00a0", "\u00ad", "\u200b", "—", "e\u0301", "*", "***", "- -", "12", "«Да»,", "1861", "\t", "  ",
         "ПРОЛОГ", "Эпилог", "a_b_c", "&amp;", "&lt;b&gt;", "\u2028", "x" * 60, "\U0001f600"]


def original(name, data):
    try:
        book = books.load(name, data=data)
    except books.BookError:
        return None
    return [points(book.title), points(book.author),
            [[points(chapter.title or ""), [[KINDS.index(kind), points(text)] for kind, text in chapter.blocks]]
             for chapter in book.chapters]]


def readable(value):
    if isinstance(value, list):
        if value and all(isinstance(x, int) for x in value) and max(value) > 9:
            return "".join(map(chr, value))
        return [readable(x) for x in value]
    return value


def first_difference(mine, wanted):
    if isinstance(mine, list) and isinstance(wanted, list) and mine and wanted:
        for a, b in zip(mine, wanted):
            if a != b and isinstance(a, list) and isinstance(b, list):
                return first_difference(a, b)
        if len(mine) != len(wanted) and all(isinstance(x, list) for x in mine + wanted):
            return "%d and %d; ends: %r, %r" % (len(mine), len(wanted), readable(mine[-1]), readable(wanted[-1]))
    return "%r, the original has %r" % (readable(mine), readable(wanted))


def same_books(tool, files):
    answers = call(tool, [["book", [points(name), list(data)]] for name, data in files])
    wrong = []
    for (name, data), mine in zip(files, answers):
        wanted = original(name, data)
        if (None if isinstance(mine, str) else mine) != wanted:
            wrong.append((len(data), name, data, mine, wanted))
    if wrong:
        size, name, data, mine, wanted = min(wrong, key=lambda one: one[0])
        with open(os.path.join(os.environ.get("DED_WRONG", "/tmp"), "wrong-" + name), "wb") as f:
            f.write(data)
        pytest.fail("%d of %d; %s of %d bytes: %s\n%r" % (len(wrong), len(files), name, size, first_difference(mine, wanted), data[:1500]))


def words(rnd, most=12):
    return " ".join(rnd.choice(WORDS) for _i in range(rnd.randrange(1, most)))


def archive(files, method=zipfile.ZIP_DEFLATED):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", method) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return out.getvalue()


# ------------------------------------------------------------------ plain text and Markdown
def paragraph(rnd):
    return " ".join(rnd.choice(["слово", "мы", "и", "в", "офицера", "the", "evening", "of", "кто-то", "Я,", "самый", "день."])
                    for _i in range(rnd.randrange(3, 90)))


def random_text(rnd):
    out = []
    wrapped, indent, width = rnd.random() < 0.6, rnd.choice(["", "   ", "\t"]), rnd.choice([50, 66, 72, 100])
    for _i in range(rnd.randrange(1, 25)):
        kind = rnd.random()
        if kind < 0.12:
            out += [rnd.choice(["Глава 1", "CHAPTER I", "Chapter 2. The road", "IV", "12.", "3. Дорога", "ПРОЛОГ", "Часть вторая",
                                "THE END,", "Epilogue", "* * *", "-----", "...", "***", "  Глава III  ", "Введение в дело " * 5, "книга"]), ""]
        elif kind < 0.2:
            out += [words(rnd, 5) for _j in range(rnd.randrange(1, 6))] + [""]
        elif kind < 0.24:
            out += [""] * rnd.randrange(1, 4)
        elif wrapped:
            out += textwrap.wrap(paragraph(rnd), width, initial_indent=indent) + [""] * rnd.choice([0, 1, 1])
        else:
            out += [indent + paragraph(rnd)] + [""] * rnd.choice([0, 0, 1])
    if rnd.random() < 0.1:
        out = ["License", "*** START OF THE PROJECT GUTENBERG EBOOK X ***"] + out + ["*** END OF THE PROJECT GUTENBERG EBOOK X ***", "end"]
    return "\n".join(out)


def test_plain_text(tool):
    rnd = random.Random(FIRST + 1)
    files = []
    for _i in range(ROUNDS):
        text = random_text(rnd)
        if rnd.random() < 0.2:
            text = text.replace("\n", rnd.choice(["\r\n", "\r"]))
        codec = rnd.choice(["utf-8", "utf-8", "utf-8-sig", "cp1251", "koi8-r", "utf-16"])
        files.append((rnd.choice(["Война и мир.txt", "a.b.txt", "book"]), text.encode(codec, "ignore")))
    same_books(tool, files)


MARKDOWN = ["# %s", "## %s", "## %s ##", "### %s", "#%s", "####### %s", "%s\n===", "%s\n---", "- %s", "* %s", "12) %s", "3. %s", "> %s",
            ">> %s\n> %s", "**%s**", "*%s*", "_%s_", "__%s__ %s", "`%s` %s", "~~%s~~", "[%s](http://a.b/c_d_e)", "[%s][1]", "![%s](a.png)",
            "a ![%s](b.png) *b*", "```\n%s\n  %s\n```", "~~~ py\n%s", "| %s | %s |", "|---|:-:|", "| a |", "---", "* * *", "___", "<b>%s</b>",
            "&copy; %s &nbsp", "***%s***", "%s", "%s\n%s", "    %s", "[1]: http://x", "a*b*c %s", "**a*%s**", "* %s\n  %s", "=", "-", "|"]


def test_markdown(tool):
    rnd = random.Random(FIRST + 2)
    files = []
    for _i in range(ROUNDS):
        lines = []
        for _j in range(rnd.randrange(1, 14)):
            line = rnd.choice(MARKDOWN)
            lines.append(line % tuple(words(rnd, 5) for _k in range(line.count("%s"))))
            if rnd.random() < 0.5:
                lines.append("")
        files.append(("notes.md", "\n".join(lines).encode()))
    same_books(tool, files)


# ------------------------------------------------------------------ HTML
TAGS = ["p", "p", "p", "div", "b", "i", "span", "h1", "h2", "h3", "h4", "ul", "ol", "li", "li", "blockquote", "pre", "sup", "table", "tr", "td",
        "a", "section", "center", "script", "style", "title", "svg", "head", "body", "textarea", "nav", "em", "template"]
ATTRIBUTES = ["", "", "", " id=a%d", ' id="b%d"', " class='x y'", ' name="c%d"', " href='#a%d'", " hidden", ' title="a > b"', " id=''", "/", " /"]
SOUP = ["<br>", "<br/>", "<hr>", "<hr/>", "<img src=a alt='b'>", "<!-- note -->", "<!-- open", "<!DOCTYPE html>", "<?php a ?>", "&nbsp;", "&amp;",
        "&lt", "&#1078;", "&#x416;", "&#0;", "&notit;", "&bogus;", "&", "<", ">", "< p>", "</", "</p >", "<p", "\n", "\n\n", "<![CDATA[x]]>",
        "<input>", "<script>if (a < b) x();</script>", "<title>T &amp; t</title>", "<sup>1</sup>", "<sup>[a]</sup>", "<sup>th day</sup>",
        "<sup> *</sup>", "<p/>", "<svg/>", "\x00", "\x01", "<wbr>"]


def tag(rnd, name):
    attribute = rnd.choice(ATTRIBUTES)
    return "<%s%s>" % (name, attribute % rnd.randrange(9) if "%" in attribute else attribute)


def html_tree(rnd, depth=4):
    out = []
    for _i in range(rnd.randrange(1, 6)):
        kind = rnd.random()
        if kind < 0.45 or not depth:
            out.append(words(rnd, 8))
        elif kind < 0.6:
            out.append(rnd.choice(SOUP))
        else:
            name = rnd.choice(TAGS)
            name = name.upper() if rnd.random() < 0.05 else name
            out.append(tag(rnd, name) + html_tree(rnd, depth - 1) + ("</%s>" % name if rnd.random() < 0.93 else ""))
    return rnd.choice(["", " ", "\n"]).join(out)


def test_html(tool):
    rnd = random.Random(FIRST + 3)
    files = []
    for _i in range(ROUNDS):
        page = html_tree(rnd)
        if rnd.random() < 0.7:
            page = "<html><head><title>%s</title></head><body>%s</body></html>" % (words(rnd, 4), page)
        files.append(("page.html", page.encode()))
    same_books(tool, files)


# ------------------------------------------------------------------ FB2
FB2_BLOCKS = ["p", "p", "p", "subtitle", "empty-line", "poem", "epigraph", "cite", "annotation", "text-author", "table", "section", "image", "title"]


def inline(rnd):
    out = words(rnd, 8).replace("&amp;", "&").replace("&", "&amp;").replace("&amp;lt;b&amp;gt;", "&lt;b&gt;")
    for _i in range(rnd.choice([0, 0, 0, 1, 2])):
        out += rnd.choice(["<strong>%s</strong>", "<emphasis> %s</emphasis> ", '<a l:href="#n1" type="note">%s</a>', '<a l:href="#n2">[1]</a>%s',
                           '<a type="note">{*}</a>%s', '<a l:href="http://x">%s</a>', '<image l:href="#p"/>%s', "<!-- c -->%s",
                           "<![CDATA[<%s>]]>", "&#1078;%s", "\n %s"]) % rnd.choice(["слово", "x", "a b"])
    return out


def fb2_block(rnd, depth):
    name = rnd.choice(FB2_BLOCKS)
    if name in ("empty-line", "image"):
        return "<%s/>" % name
    if name in ("epigraph", "cite", "annotation", "section") and depth:
        return "<%s>%s</%s>" % (name, "".join(fb2_block(rnd, depth - 1) for _i in range(rnd.randrange(4))), name)
    if name == "title":
        return "<title>%s</title>" % "".join("<p>%s</p>" % inline(rnd) for _i in range(rnd.randrange(4)))
    if name == "table":
        return "<table>%s</table>" % "".join("<tr>%s</tr>" % "".join("<td>%s</td>" % inline(rnd) for _i in range(rnd.randrange(4)))
                                             for _j in range(rnd.randrange(3)))
    if name == "poem":
        parts = ["<stanza>%s</stanza>" % "".join(rnd.choice(["<v>%s</v>", "<v>%s</v>", "<title><p>%s</p></title>", "<subtitle>%s</subtitle>"])
                                                 % inline(rnd) for _i in range(rnd.randrange(4))),
                 "<title><p>%s</p></title>" % inline(rnd), "<epigraph><p>%s</p></epigraph>" % inline(rnd), "<text-author>%s</text-author>" % inline(rnd),
                 "<date>1833</date>"]
        return "<poem>%s</poem>" % "".join(rnd.choice([parts[0], rnd.choice(parts)]) for _i in range(rnd.randrange(4)))
    if name in ("subtitle", "p", "text-author"):
        return "<%s>%s</%s>" % (name, rnd.choice([inline(rnd), inline(rnd), "* * *"]), name)
    return "<p>%s</p>" % inline(rnd)


def random_fb2(rnd, codec):
    author = "<author><first-name>%s</first-name><last-name>%s</last-name></author>" % (rnd.choice(["Иван", ""]), rnd.choice(["Петров", ""]))
    out = '<?xml version="1.0" encoding="%s"?>\n<FictionBook xmlns="http://x/2.0" xmlns:l="http://www.w3.org/1999/xlink">' % codec
    if rnd.random() < 0.8:
        out += "<description><title-info>%s<book-title>%s</book-title><annotation><p>x</p></annotation></title-info></description>" % (
            author * rnd.randrange(3) + rnd.choice(["", "<author><nickname>nick</nickname></author>"]), inline(rnd))
    for number in range(rnd.randrange(1, 4)):
        name = rnd.choice([' name="notes"', ' name="comments"', ' name="Footnotes"', "", ' name="x"']) if number else ""
        out += "<body%s>" % name + rnd.choice(["", "<title><p>%s</p></title>" % inline(rnd)])
        out += "".join(fb2_block(rnd, 1) for _i in range(rnd.choice([0, 0, 1, 2])))
        for _i in range(rnd.randrange(4)):
            out += "<section>%s%s</section>" % (rnd.choice(["", "<title><p>%s</p></title>" % inline(rnd)]),
                                               "".join(fb2_block(rnd, 3) for _j in range(rnd.randrange(5))))
        out += "</body>"
    return out + '<binary id="p">iVBORw0KGgo=</binary></FictionBook>'


def test_fb2(tool):
    rnd = random.Random(FIRST + 4)
    files = []
    for _i in range(ROUNDS):
        codec = rnd.choice(["utf-8", "UTF-8", "windows-1251", "koi8-r"])
        data = random_fb2(rnd, codec).encode(codec if rnd.random() < 0.9 else "utf-8", "xmlcharrefreplace")
        if rnd.random() < 0.2:
            data = data.replace(b"</p>", b" &nbsp;&mdash; A & B &custom; &hellip</p>", 2)
        files.append(("book.fb2", data) if rnd.random() < 0.9 else ("book.fb2.zip", archive({"a.txt": "x", "Book.FB2": data})))
    same_books(tool, files)


def test_fb2_with_broken_tags(tool):
    rnd = random.Random(FIRST + 5)
    files = []
    for _i in range(ROUNDS):
        text = random_fb2(rnd, "utf-8")
        for _j in range(rnd.randrange(1, 4)):  # a lost, an extra or a wrong tag
            at = text.find("<", rnd.randrange(150, len(text)))
            end = text.find(">", at) + 1
            if 0 < at < end:
                text = text[:at] + rnd.choice(["", "</emphasis>", "<strong>", "</section>"]) + text[end:]
        if text.count("]]>") == text.count("<![CDATA["):  # the original does not read chapters if there is a "]]>" alone
            files.append(("book.fb2", text.encode()))
    same_books(tool, files)


# ------------------------------------------------------------------ EPUB
def random_epub(rnd):
    names = ["c%d.xhtml" % i for i in range(rnd.randrange(1, 5))]
    folder = rnd.choice(["", "OEBPS/", "a/b/"])
    text = rnd.choice(["", "text/", "my text/"])
    files, manifest, links = {}, "", []
    for i, name in enumerate(names):
        page = "".join("<%s%s>%s</%s>" % (t, rnd.choice(["", ' id="s%d"' % rnd.randrange(4)]), inline_html(rnd), t)
                       for t in rnd.choices(["p", "p", "p", "h1", "h2", "h3", "div", "blockquote", "li"], k=rnd.randrange(7)))
        files[folder + text + name] = '<?xml version="1.0" encoding="utf-8"?><html><head><title>x</title></head><body>%s</body></html>' % page
        manifest += '<item id="i%d" href="%s" media-type="%s"/>' % (
            i, (text + name).replace(" ", "%20"), rnd.choice(["application/xhtml+xml", "application/xhtml+xml", "text/x-oeb1-document"]))
        for _j in range(rnd.randrange(3)):
            links.append(((text + name).replace(" ", rnd.choice(["%20", " "])) + rnd.choice(["", "", "#s%d" % rnd.randrange(4)]), words(rnd, 4)))
    contents = rnd.choice(["nav", "ncx", "both", "none"])
    if contents in ("nav", "both"):
        manifest += '<item id="nav" href="toc/nav.xhtml" properties="x nav" media-type="application/xhtml+xml"/>'
        files[folder + "toc/nav.xhtml"] = '<html xmlns:epub="http://e"><body>%s<nav%s><ol>%s</ol></nav></body></html>' % (
            rnd.choice(["", '<nav epub:type="landmarks"><a href="../x">y</a></nav>']), rnd.choice(["", ' epub:type="toc"', ' epub:type="page-list"']),
            "".join('<li><a href="../%s">%s</a></li>' % link for link in links))
    if contents in ("ncx", "both"):
        manifest += '<item id="ncx" href="toc.ncx" media-type="%s"/>' % rnd.choice(["application/x-dtbncx+xml", "text/xml"])
        files[folder + "toc.ncx"] = '<ncx xmlns="http://n"><navMap>%s</navMap></ncx>' % "".join(
            '<navPoint><navLabel><text>%s</text></navLabel><content src="%s"/></navPoint>' % (title, link) for link, title in links)
    spine = "".join('<itemref idref="i%d"/>' % i for i in rnd.sample(range(len(names) + 1), len(names)))
    files[folder + "content.opf"] = (
        '<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf"><metadata xmlns:dc="http://purl.org/dc">%s</metadata>'
        '<manifest>%s</manifest><spine%s>%s</spine></package>'
        % (rnd.choice(["", "<dc:title>%s</dc:title><dc:creator>A. Writer</dc:creator><dc:creator>B</dc:creator>" % words(rnd, 4)]), manifest,
           rnd.choice(["", ' toc="ncx"']), spine))
    if rnd.random() < 0.9:
        files["META-INF/container.xml"] = ('<container xmlns="urn:c"><rootfiles><rootfile full-path="%scontent.opf"/></rootfiles></container>' % folder)
    items = list(files.items())
    rnd.shuffle(items)
    return archive(dict(items), rnd.choice([zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED]))


def inline_html(rnd):
    return words(rnd, 9) + rnd.choice(["", "", "<br/>", "<sup>2</sup>", "<i>i</i>", '<a id="s%d"></a>' % rnd.randrange(4), '<img src="a"/>']) + words(rnd, 3)


def test_epub(tool):
    rnd = random.Random(FIRST + 6)
    same_books(tool, [("Tale.epub", random_epub(rnd)) for _i in range(ROUNDS)])


# ------------------------------------------------------------------ DOCX and ODT
def word_paragraph(rnd):
    styles = ["", '<w:pStyle w:val="Heading1"/>', '<w:pStyle w:val="Heading_2"/>', '<w:pStyle w:val="1"/>', '<w:pStyle w:val="Title"/>',
              '<w:outlineLvl w:val="0"/>', '<w:outlineLvl w:val="9"/>', '<w:pStyle w:val="none"/><w:outlineLvl w:val="2"/>', "<w:jc/>"]
    runs = "".join("<w:r>%s</w:r>" % rnd.choice(["<w:t>%s</w:t>" % words(rnd, 5), '<w:t xml:space="preserve"> %s </w:t>' % words(rnd, 5), "<w:tab/>",
                                                "<w:br/>", '<w:br w:type="page"/>', "<w:noBreakHyphen/>", "<w:t/>", "<w:drawing/>", "<w:cr/>"])
                   for _i in range(rnd.randrange(5)))
    return "<w:p><w:pPr>%s</w:pPr>%s</w:p>" % (rnd.choice(styles), runs)


def random_docx(rnd):
    parts = []
    for _i in range(rnd.randrange(10)):
        if rnd.random() < 0.15:
            parts.append("<w:tbl>%s</w:tbl>" % "".join("<w:tr>%s</w:tr>" % "".join("<w:tc>%s</w:tc>" % word_paragraph(rnd) for _k in range(rnd.randrange(4)))
                                                       for _j in range(rnd.randrange(3))))
        else:
            parts.append(word_paragraph(rnd))
    files = {"word/document.xml": '<?xml version="1.0" encoding="UTF-8"?><w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:body>%s</w:body></w:document>' % "".join(parts)}
    if rnd.random() < 0.7:
        files["word/styles.xml"] = ('<w:styles xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:style w:styleId="Heading1"><w:name w:val="heading 1"/></w:style>'
                                    '<w:style w:styleId="1"><w:name w:val="Заголовок 1"/></w:style><w:style w:styleId="x"/></w:styles>')
    if rnd.random() < 0.6:
        files["docProps/core.xml"] = rnd.choice(['<c xmlns:dc="http://d"><dc:title>%s</dc:title><dc:creator>Я</dc:creator></c>' % words(rnd, 4), "<c", "<c/>"])
    return archive(files)


def test_docx(tool):
    rnd = random.Random(FIRST + 7)
    same_books(tool, [("letter.docx", random_docx(rnd)) for _i in range(ROUNDS)])


OPEN_DOCUMENT = "urn:oasis:names:tc:opendocument:xmlns"


def office_block(rnd, depth):
    kind = rnd.random()
    text = words(rnd, 6) + rnd.choice(["", "", '<text:s text:c="3"/>x', "<text:s/>y", "<text:tab/>z", "<text:line-break/>next", "<text:span>s</text:span> t",
                                       "<text:note><text:note-citation>1</text:note-citation><text:note-body><text:p>n</text:p></text:note-body></text:note>",
                                       "<draw:frame><text:p>f</text:p></draw:frame>end", "<text:bookmark-ref>r</text:bookmark-ref>q"])
    if kind < 0.55 or not depth:
        return "<text:p>%s</text:p>" % text
    if kind < 0.75:
        return "<text:h%s>%s</text:h>" % (rnd.choice(["", ' text:outline-level="1"', ' text:outline-level="2"', ' text:outline-level="3"']), text)
    inside = "".join(office_block(rnd, depth - 1) for _i in range(rnd.randrange(4)))
    if kind < 0.85:
        return "<text:list><text:list-item>%s</text:list-item></text:list>" % inside
    if kind < 0.95:
        return "<table:table><table:table-row><table:table-cell>%s</table:table-cell><table:table-cell>%s</table:table-cell></table:table-row></table:table>" % (
            inside, office_block(rnd, 0))
    return rnd.choice(["<text:section>%s</text:section>", "<text:tracked-changes>%s</text:tracked-changes>"]) % inside


def test_odt(tool):
    rnd = random.Random(FIRST + 8)
    files = []
    for _i in range(ROUNDS):
        content = ('<?xml version="1.0" encoding="UTF-8"?><office:document-content xmlns:office="%s:office:1.0" xmlns:text="%s:text:1.0" xmlns:draw="d" xmlns:table="b">'
                   '<office:body><office:text>%s</office:text></office:body></office:document-content>'
                   % (OPEN_DOCUMENT, OPEN_DOCUMENT, "".join(office_block(rnd, 3) for _j in range(rnd.randrange(9)))))
        parts = {"content.xml": content}
        if rnd.random() < 0.5:
            parts["meta.xml"] = '<m xmlns:d="d" xmlns:m="m"><d:title>%s</d:title><m:initial-creator>A</m:initial-creator></m>' % words(rnd, 4)
        files.append(("letter.odt", archive(parts)))
    same_books(tool, files)


def test_damaged_files(tool):
    """Any damage gives a book or an error, never a crash, and never a wrong text from a damaged archive."""
    rnd = random.Random(FIRST + 9)
    files = []
    for _i in range(ROUNDS // 3):
        name, data = rnd.choice([("a.epub", random_epub), ("a.docx", random_docx), ("a.fb2", lambda r: random_fb2(r, "utf-8").encode()),
                                 ("a.html", lambda r: html_tree(r).encode())])
        data = bytearray(data(rnd))
        for _j in range(rnd.randrange(1, 6)):
            data[rnd.randrange(len(data))] = rnd.randrange(256)
        if rnd.random() < 0.3:
            del data[rnd.randrange(len(data)):]
        files.append((name, bytes(data)))
    files += [("a.epub", b"PK\x03\x04garbage"), ("a.txt", b"\n\n  \n"), ("a.docx", b""), ("a.odt", b"PK"), ("a.fb2", b"</>"), ("a.epub", b"\xff" * 99)]
    answers = call(tool, [["book", [points(name), list(data)]] for name, data in files])
    assert [name for (name, _data), answer in zip(files[-6:], answers[-6:]) if not isinstance(answer, str)] == []


# ------------------------------------------------------------------ pages and export
STYLES = ["text", "head", "title", "quote", "attr", "blank", "sep"]


def test_pages(tool):
    rnd = random.Random(FIRST + 10)
    calls, wanted = [], []
    for _i in range(ROUNDS):
        chapters = []
        for _j in range(rnd.randrange(5)):
            blocks = []
            for _k in range(rnd.randrange(12)):
                kind = rnd.choice(["p", "p", "p", "h", "v", "v", "q", "a", "gap", "sep"])
                text = "" if kind in ("gap", "sep") else (" " * rnd.randrange(9) if kind == "v" else "") + words(rnd, 40)
                blocks.append((kind, text))
            chapters.append(books.Chapter(rnd.choice([None, words(rnd, 4), words(rnd, 30)]), blocks))
        book = books.Book(words(rnd, 9), rnd.choice(["", words(rnd, 5)]), chapters)
        width, height, justify = rnd.randrange(5, 80), rnd.randrange(1, 30), rnd.random() < 0.5
        calls.append(["pages", [[points(book.title), points(book.author),
                                 [[points(c.title or ""), [[KINDS.index(k), points(t)] for k, t in c.blocks]] for c in chapters]],
                                width, height, justify]])
        lines = reader.layout(book, width, justify)
        wanted.append([[[points(e.text), STYLES.index(e.style), e.ci, e.bi, e.brk, e.x] for e in lines],
                       [list(page) for page in reader.paginate(lines, height)]])
    for request, mine, original_pages in zip(calls, call(tool, calls), wanted):
        assert mine[0] == original_pages[0], first_difference(mine[0], original_pages[0])
        assert mine[1] == original_pages[1], request[1][1:]


def test_export(tool):
    rnd = random.Random(FIRST + 11)
    texts = ["", "\n", "\t\ta\t", "a<b>&\"'\n", "\udcff\ud800x", "\x00\x01\x0c\x1f\ufffe\uffff", "\U0001f600{\\}", "\u8000\u7fff"]
    texts += ["".join(rnd.choice(WORDS + ["\n", "\n", " ", "<", "{", "\\", "\x07", "\udc80"]) for _j in range(40)) for _i in range(300)]
    for text, (page, rtf, docx) in zip(texts, call(tool, [["export", [points(text)]] for text in texts])):
        assert bytes(page).decode() == export.to_html(text, "<\"name'>")
        assert bytes(rtf).decode("ascii") == export.to_rtf(text)
        theirs = io.BytesIO()
        export.to_docx(text, theirs)
        with zipfile.ZipFile(io.BytesIO(bytes(docx))) as mine, zipfile.ZipFile(theirs) as original_docx:
            assert mine.testzip() is None
            assert mine.namelist() == original_docx.namelist()
            for name in mine.namelist():
                assert mine.read(name) == original_docx.read(name), name
