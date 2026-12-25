#include <doctest/doctest.h>

#include <chrono>
#include <random>

#include "books.h"
#include "exporting.h"
#include "helpers.h"
#include "html_text.h"
#include "page_layout.h"
#include "pattern.h"
#include "unicode.h"
#include "xml.h"
#include "zip.h"

using namespace ded;

namespace {

using Kind = books::Block::Kind;

const std::string kPackage =
    R"(<package><metadata><title>Tale</title></metadata><manifest>
<item id="a" href="a.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="a"/></spine></package>)";

Bytes book_archive(const std::string& page) {
    return zip::pack({{"META-INF/container.xml", R"(<c><rootfile full-path="x/b.opf"/></c>)"},
                      {"x/b.opf", kPackage},
                      {"x/a.xhtml", page}});
}

std::string repeated(const std::string& part, size_t count) {
    std::string out;
    out.reserve(part.size() * count);
    for (size_t i = 0; i < count; ++i) {
        out += part;
    }
    return out;
}

}  // namespace

TEST_CASE("archives: what is written can be read") {
    const Bytes large = repeated("a line of text\n", 100'000);
    const Bytes data = zip::pack({{"empty", {}}, {"folder/Имя.txt", "text"}, {"large", large}});
    CHECK(data.size() < 10'000);
    const zip::Reader archive(data);
    CHECK(archive.names() == std::vector<std::string>{"empty", "folder/Имя.txt", "large"});
    CHECK(archive.read("empty") == "");
    CHECK(archive.read("folder/Имя.txt") == "text");
    CHECK(archive.read("large") == large);
    CHECK_FALSE(archive.read("LARGE"));
    // Something before the archive, as in programs that unpack themselves
    const Bytes moved = "#!/bin/sh\n" + data;
    CHECK(zip::Reader(moved).read("folder/Имя.txt") == "text");
}

TEST_CASE("archives: damage is noticed") {
    const Bytes data = zip::pack({{"a.txt", repeated("some text ", 50)}, {"b.txt", "second"}});
    const Bytes text = *zip::Reader(data).read("a.txt");
    size_t errors = 0;
    for (size_t at = 0; at < data.size(); ++at) {
        for (const int change : {1, 0x80, 0xFF}) {
            Bytes damaged = data;
            damaged[at] = static_cast<char>(damaged[at] ^ change);
            try {
                const auto read = zip::Reader(damaged).read("a.txt");
                CHECK((!read || *read == text));
            } catch (const zip::Error&) {
                ++errors;
            }
        }
    }
    CHECK(errors > 100);
    for (size_t size = 0; size < data.size(); ++size) {
        CHECK_THROWS_AS(zip::Reader(ByteView(data).substr(0, size)).read("a.txt"), zip::Error);
    }
}

TEST_CASE("archives: a small file cannot take all the memory") {
    const Bytes data = zip::pack({{"a", Bytes(size_t{100} << 20, ' ')}});
    CHECK(data.size() < 1000000);
    const zip::Reader archive(data);
    CHECK(archive.read("a").has_value());
    CHECK(archive.read("a").has_value());
    CHECK_THROWS_AS(archive.read("a"), zip::Error);
}

TEST_CASE("XML: elements, text and references") {
    const xml::Element root = xml::parse(
        U"<?xml version='1.0'?><!DOCTYPE a [<!ENTITY x 'y'>]><!-- c --><a:b x:n='1 &amp; 2' m=\"é\">"
        U"one<c/>two<c>&#1078;<![CDATA[<x>&amp;]]></c> three </a:b> ");
    CHECK(root.name == "a:b");
    CHECK(root.local_name() == "b");
    CHECK(*root.attribute("x:n") == U"1 & 2");
    CHECK(*root.local_attribute("n") == U"1 & 2");
    CHECK(root.attribute("n") == nullptr);
    CHECK(root.text == U"one");
    REQUIRE(root.children.size() == 2);
    CHECK(root.children[0].tail == U"two");
    CHECK(root.children[1].text == U"ж<x>&amp;");
    CHECK(root.all_text() == U"onetwoж<x>&amp; three ");
    for (const TextView wrong :
         {U"", U"text", U"<a>", U"<a></b>", U"<a><b></a></b>", U"<a/><b/>", U"<a x=1/>", U"<a>&no;</a>",
          U"<a>&</a>", U"<a", U"<a><!-- </a>", U"<a><![CDATA[</a>", U"</a>", U"<>"}) {
        CAPTURE(unicode::to_utf8(wrong));
        CHECK_THROWS_AS(xml::parse(wrong), xml::Error);
    }
}

TEST_CASE("books: very deep and very long pages") {
    // Each of these made a parser of someone overflow the stack or work for hours
    const size_t many = 200'000;
    const auto read = [](const char* name, const Bytes& data) {
        try {
            return books::read(name, data).chapters.size();
        } catch (const books::Error&) {
            return size_t{0};
        }
    };
    CHECK(read("a.fb2", "<FictionBook><body>" + repeated("<section>", many) + "text") > 0);
    CHECK(read("a.fb2", "<FictionBook><body><section>" + repeated("<p>text</p>", many) +
                            "</section></body></FictionBook>") == 1);
    CHECK(read("a.fb2", "<FictionBook><body>" + repeated("<description>&", many)) <= 1);
    CHECK(read("a.html", repeated("<div>", many) + "text") == 1);
    CHECK(read("a.html", "text " + repeated("<", many)) == 1);
    CHECK(read("a.html", "text " + repeated("<a b='", many)) == 1);
    CHECK(read("a.html", "text " + repeated("<!--", many)) == 1);
    CHECK(read("a.html", "text " + repeated("&", many)) == 1);
    CHECK(read("a.html", "text " + repeated("<sup>", many)) == 1);
    CHECK(read("a.html", repeated("<ul><li>x", many)) == 1);
    CHECK(read("a.txt", repeated("слово ", many)) == 1);
    CHECK(read("a.txt", repeated("- ", many) + "\ntext") <= 1);
    CHECK(read("a.md", repeated("*a ", 5000)) == 1);
    CHECK(read("a.md", repeated("[a", 20'000)) == 1);
    CHECK(read("a.md", repeated("> ", 20'000) + "text") == 1);
    CHECK(read("a.md", "# " + repeated("#", 20'000) + " x") <= 1);
}

TEST_CASE("books: line ends of Windows in a long text") {
    Bytes data;
    for (int i = 0; i < 200000; ++i) {
        data += "a line of text\r\n\r\n";
    }
    const auto start = std::chrono::steady_clock::now();
    const books::Book book = books::read("a.txt", data);
    CHECK(book.chapters.at(0).blocks.size() == 200000);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(30));
    CHECK(books::read("a.txt", "one\r\rtwo\r\n\r\nthree\r").chapters.at(0).blocks.size() == 3);
}

TEST_CASE("books: a random damage gives a book or an error") {
    std::mt19937 random(7);
    const std::string page =
        "<html><body><h1>One</h1><p>Text <i>of</i> "
        "the&nbsp;book<sup>1</sup></p><ul><li>a</li></ul></body></html>";
    const std::vector<std::pair<std::string, Bytes>> originals = {
        {"a.epub", book_archive(page)},
        {"a.docx", exporting::to_docx(U"Some text\twith a tab\nand a line")},
        {"a.fb2",
         "<FictionBook><body><title><p>T</p></title><section><p>Text</p><poem><stanza><v>x</v></stanza></"
         "poem></section></body>"
         "</FictionBook>"},
        {"a.html", page}};
    for (const auto& [name, data] : originals) {
        CHECK_FALSE(books::read(name, data).chapters.empty());
        for (int round = 0; round < 3000; ++round) {
            Bytes damaged = data;
            for (int i = 0; i < 4; ++i) {
                damaged[random() % damaged.size()] = static_cast<char>(random());
            }
            damaged.resize(random() % 3 == 0 ? random() % damaged.size() : damaged.size());
            try {
                const books::Book book = books::read(name, damaged);
                for (const Index width : {10, 60}) {
                    const auto lines = books::lay_out(book, width, true);
                    CHECK(books::paginate(lines, 20).back().end <= std::ssize(lines));
                }
            } catch (const books::Error&) {  // NOLINT: this is fine too
            }
        }
    }
}

TEST_CASE("books: names of files") {
    CHECK(books::is_book(u8"Война и мир.FB2"));
    CHECK(books::is_book("a.fb2.zip"));
    CHECK(books::is_book("a.epub"));
    CHECK_FALSE(books::is_book("a.zip"));
    CHECK_FALSE(books::is_book("a.txt"));
    CHECK(books::read(u8"Мой рассказ.txt", "Текст").title == U"Мой рассказ");
    CHECK(
        books::read("a.b.fb2.zip", zip::pack({{"x.fb2", "<FictionBook><body><p>x</p></body></FictionBook>"}}))
            .title == U"a.b");
    CHECK_THROWS_WITH_AS(books::read("a.epub", "text"), "the file is damaged or is not really EPUB",
                         books::Error);
}

TEST_CASE("pages: every line is on one page, no page is too long") {
    books::Book book{U"Title", U"Author", {}};
    std::mt19937 random(3);
    for (int i = 0; i < 20; ++i) {
        books::Chapter& chapter = book.chapters.emplace_back(random() % 3 == 0 ? Text() : Text(U"Chapter"));
        for (int k = 0; k < 15; ++k) {
            chapter.blocks.push_back(
                {static_cast<Kind>(random() % 7),
                 textutil::join(std::vector<Text>(random() % 40, U"слово 日本語"), U" ")});
        }
    }
    for (Index width = 1; width < 90; width += 4) {
        const auto lines = books::lay_out(book, width, width % 2 == 0);
        for (const books::Line& line : lines) {
            CHECK(line.col + textutil::display_width(line.text) <= std::max<Index>(10, width));
        }
        for (Index height = 1; height < 40; height += 5) {
            Index before = 0;
            for (const auto& [begin, end] : books::paginate(lines, height)) {
                for (; before < begin; ++before) {
                    CHECK(lines[static_cast<size_t>(before)].style == books::Line::Style::blank);
                }
                CHECK(end > begin);
                CHECK(end - begin <= std::max<Index>(3, height));
                before = end;
            }
            CHECK(before == std::ssize(lines));
        }
    }
    CHECK(books::paginate({}, 10) == std::vector<textutil::Range>{{0, 0}});
}

TEST_CASE("export: any characters") {
    const Text text = U"<a>\t{\\}\U0001F600\xDC80\x01\n";
    CHECK(exporting::to_html(text, U"&").find("<title>&amp;</title>") != Bytes::npos);
    CHECK(exporting::to_html(text, {}).find("&lt;a&gt;\t{\\}\U0001F600\uFFFD\x01\n") != Bytes::npos);
    CHECK(exporting::to_rtf(text).ends_with("<a>\\tab \\{\\\\\\}\\u-10179?\\u-8704?\\u-3?\x01\\par\n}"));
    const books::Book back = books::read("a.docx", exporting::to_docx(U"One & <two>\n\nthree\xDC80"));
    REQUIRE(back.chapters.size() == 1);
    CHECK(back.chapters[0].blocks ==
          std::vector<books::Block>{{Kind::paragraph, U"One & <two>"}, {Kind::paragraph, U"three\uFFFD"}});
}

TEST_CASE("search: a long piece of text needs more memory than the fast way has") {
    const Pattern pattern(UR"("(?:[^"\\]|\\.)*")", {.match_case = true, .whole_word = false, .regex = true});
    const Text text = U"\"" + Text(100'000, U'a') + U"\"";
    const auto match = pattern.search(text);
    REQUIRE(match);
    CHECK(match->end == std::ssize(text));
}
