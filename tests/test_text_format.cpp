#include <doctest/doctest.h>

#include "helpers.h"
#include "text_format.h"

using namespace ded;

namespace {
Bytes join(const std::vector<Bytes>& lines, const Bytes& end) {
    Bytes out;
    for (size_t i = 0; i < lines.size(); ++i) {
        out += (i != 0 ? end : "") + lines[i];
    }
    return out;
}
Bytes again(const DecodedText& text) {
    return encode_text(text.lines, text.format);
}
}  // namespace

TEST_CASE("line ends are found and kept") {
    for (const LineEnd end : {LineEnd::lf, LineEnd::crlf, LineEnd::cr}) {
        for (const bool final : {false, true}) {
            const Bytes data = join({"один", "", "два", final ? "" : "три"}, to_string(end));
            const DecodedText text = decode_text(data);
            CHECK(text.format.line_end == end);
            CHECK_FALSE(text.mixed_line_ends);
            CHECK(text.lines.size() == 4);
            CHECK(again(text) == data);
        }
    }
}

TEST_CASE("an empty file is one empty line") {
    const DecodedText text = decode_text("");
    CHECK(text.lines.size() == 1);
    CHECK(text.lines[0].empty());
    CHECK(again(text).empty());
}

TEST_CASE("a lone CR in a file with LF is a part of the text") {
    const Bytes data = "a\rb\nc\nd\r\ne\n";
    const DecodedText text = decode_text(data);
    CHECK(text.format.line_end == LineEnd::lf);
    CHECK(u8(text.lines[0]) == "a\rb");
    CHECK(u8(text.lines[2]) == "d\r");
    CHECK(again(text) == data);
}

TEST_CASE("mixed line ends are reported") {
    const DecodedText text = decode_text("a\r\nb\r\nc\nd");
    CHECK(text.format.line_end == LineEnd::crlf);
    CHECK(text.mixed_line_ends);
    CHECK(text.lines.size() == 4);
    CHECK(again(text) == "a\r\nb\r\nc\r\nd");
}

TEST_CASE("random bytes come back unless the line ends were mixed") {
    std::mt19937 random(5);
    static constexpr ByteView kHard("\xD0\xD1\x80\x81\xB0\xBF\xC0\xE0\xFF\x00\r\n az\xE9\xF1", 17);
    const auto unify = [](const Bytes& data) {
        Bytes out;
        for (size_t i = 0; i < data.size(); ++i) {
            if (data[i] == '\r') {
                out.push_back('\n');
                i += i + 1 < data.size() && data[i + 1] == '\n' ? 1 : 0;
            } else {
                out.push_back(data[i]);
            }
        }
        return out;
    };
    for (int i = 0; i < 5000; ++i) {
        Bytes data(random() % 200, '\0');
        for (char& c : data) {
            c = kHard[random() % kHard.size()];
        }
        const DecodedText text = decode_text(data);
        if (text.lossy) {
            CHECK(text.format.encoding == Encoding::utf16);
        } else if (text.mixed_line_ends) {
            CHECK(unify(again(text)) == unify(data));
        } else {
            CHECK(again(text) == data);
        }
    }
}

TEST_CASE("a big file is read and written in pieces, and nothing is lost between them") {
    std::mt19937 random(7);
    for (const Encoding encoding : encodings::all()) {
        for (const LineEnd end : {LineEnd::lf, LineEnd::crlf, LineEnd::cr}) {
            std::vector<Text> lines;
            size_t size = 0;
            const bool is_unicode = encoding == Encoding::utf8 || encoding == Encoding::utf8_bom;
            while (size < 3'000'000) {
                Text line(random() % 5 == 0 ? random() % 5000 : random() % 60, U'a');
                for (size_t i = 0; i < line.size(); i += 7) {
                    line[i] = is_unicode && i % 3 == 0 ? U'\uFEFF' : U'z';
                }
                size += line.size() + 1;
                lines.push_back(std::move(line));
            }
            const TextFormat format{encoding, end, false};
            const Bytes data = encode_text(lines, format);
            const DecodedText text = decode_text(data, encoding);
            CHECK((text.lines == Lines(lines)));
            CHECK(text.format.line_end == end);
            CHECK_FALSE(text.mixed_line_ends);
            CHECK_FALSE(text.lossy);
            CHECK((encode_text(text.lines, text.format) == data));
        }
    }
}

TEST_CASE("the place of a character that cannot be written, in a big text") {
    std::vector<Text> lines(100000, Text(50, U'a'));
    lines[90000][7] = U'日';
    try {
        encode_text(lines, {Encoding::cp1251, LineEnd::crlf, false});
        FAIL("written");
    } catch (const encodings::CannotEncode& error) {
        CHECK(error.character == U'日');
        CHECK(error.position == 90000 * 52 + 7);
    }
}
