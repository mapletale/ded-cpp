#include "text_format.h"

#include <utility>

namespace ded {
namespace {

struct Counts {
    size_t lf = 0;
    size_t crlf = 0;
    size_t cr = 0;
};

Counts count_line_ends(TextView text) {
    Counts counts;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == U'\n') {
            ++counts.lf;
        } else if (text[i] == U'\r') {
            if (i + 1 < text.size() && text[i + 1] == U'\n') {
                ++counts.crlf;
                ++i;
            } else {
                ++counts.cr;
            }
        }
    }
    return counts;
}

// A lone \r in a file with other line ends is a part of the text, so that such a file is saved
// byte for byte.
std::vector<Text> split(TextView text, LineEnd end) {
    std::vector<Text> lines;
    size_t start = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const bool pair = text[i] == U'\r' && i + 1 < text.size() && text[i + 1] == U'\n';
        const bool is_end =
            text[i] == U'\n' || (pair && end != LineEnd::lf) || (text[i] == U'\r' && end == LineEnd::cr);
        if (!is_end) {
            continue;
        }
        lines.emplace_back(text.substr(start, i - start));
        i += pair ? 1 : 0;
        start = i + 1;
    }
    lines.emplace_back(text.substr(start));
    return lines;
}

}  // namespace

const char* to_string(LineEnd end) {
    switch (end) {
        case LineEnd::crlf:
            return "\r\n";
        case LineEnd::cr:
            return "\r";
        default:
            return "\n";
    }
}

DecodedText decode_text(ByteView data, std::optional<Encoding> encoding) {
    DecodedText out;
    out.format.encoding = encoding ? *encoding : encodings::detect(data);
    out.format.big_endian = out.format.encoding == Encoding::utf16 && encodings::has_big_endian_bom(data);
    const Text text = encodings::decode(data, out.format.encoding);
    out.lossy = !encodings::is_lossless(data, text, out.format.encoding);

    const Counts counts = count_line_ends(text);
    if (counts.crlf > 0 && counts.crlf >= counts.lf && counts.crlf >= counts.cr) {
        out.format.line_end = LineEnd::crlf;
        out.mixed_line_ends = counts.lf > 0;
    } else if (counts.cr > counts.lf) {
        out.format.line_end = LineEnd::cr;
        out.mixed_line_ends = counts.lf > 0 || counts.crlf > 0;
    }
    out.lines = split(text, out.format.line_end);
    return out;
}

Bytes encode_text(const std::vector<Text>& lines, const TextFormat& format) {
    size_t size = 0;
    for (const Text& line : lines) {
        size += line.size() + 2;
    }
    Text text;
    text.reserve(size);
    bool first = true;
    for (const Text& line : lines) {
        if (!std::exchange(first, false)) {
            for (const char* c = to_string(format.line_end); *c != '\0'; ++c) {
                text.push_back(static_cast<char32_t>(*c));
            }
        }
        text += line;
    }
    return encodings::encode(text, format.encoding, format.big_endian);
}

}  // namespace ded
