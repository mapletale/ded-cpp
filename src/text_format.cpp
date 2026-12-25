#include "text_format.h"

#include <algorithm>
#include <utility>

namespace ded {
namespace {

struct Counts {
    size_t lf = 0;
    size_t crlf = 0;
    size_t cr = 0;
};

template <typename View>
Counts count_line_ends(View text) {
    Counts counts;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') {
            ++counts.lf;
        } else if (text[i] == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++counts.crlf;
                ++i;
            } else {
                ++counts.cr;
            }
        }
    }
    return counts;
}

// Texts are read and written in pieces: the whole of a big file in Text would take four times its size.
constexpr size_t kPiece = size_t{1} << 20;

// The bytes of a line end are the same in all encodings but one, so a file can be cut after them.
bool has_plain_line_ends(Encoding encoding) {
    return encoding != Encoding::utf16;
}

// Add the lines of a piece of a file; all pieces but the last one end with \n.
// A lone \r in a file with other line ends is a part of the text, so that such a file is saved
// byte for byte.
void split(TextView text, LineEnd end, bool is_last, std::vector<PackedText>& lines) {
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
    if (is_last) {
        lines.emplace_back(text.substr(start));
    }
}

void set_line_end(DecodedText& out, const Counts& counts) {
    if (counts.crlf > 0 && counts.crlf >= counts.lf && counts.crlf >= counts.cr) {
        out.format.line_end = LineEnd::crlf;
        out.mixed_line_ends = counts.lf > 0;
    } else if (counts.cr > counts.lf) {
        out.format.line_end = LineEnd::cr;
        out.mixed_line_ends = counts.lf > 0 || counts.crlf > 0;
    }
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
    std::vector<PackedText>& lines = out.lines.packed;
    if (!has_plain_line_ends(out.format.encoding)) {
        const Text text = encodings::decode(data, out.format.encoding);
        out.lossy = !encodings::is_lossless(data, text, out.format.encoding);
        set_line_end(out, count_line_ends(TextView(text)));
        split(text, out.format.line_end, true, lines);
        return out;
    }
    const Counts counts = count_line_ends(data);
    set_line_end(out, counts);
    lines.reserve(1 + counts.lf + counts.crlf + (out.format.line_end == LineEnd::cr ? counts.cr : 0));
    Encoding kind = out.format.encoding;
    for (bool is_last = false; !is_last;) {
        const size_t end = data.size() > kPiece ? data.find('\n', kPiece) : ByteView::npos;
        is_last = end == ByteView::npos;
        const ByteView piece = data.substr(0, is_last ? end : end + 1);
        split(encodings::decode(piece, kind), out.format.line_end, is_last, lines);
        data.remove_prefix(piece.size());
        if (kind == Encoding::utf8_bom) {
            kind = Encoding::utf8;  // the mark stands only at the start of a file
        }
    }
    return out;
}

Bytes encode_text(const Lines& lines, const TextFormat& format) {
    Encoding encoding = format.encoding;
    size_t size = 0;
    for (const PackedText& line : lines.packed) {
        size += line.size() + 2;
    }
    const size_t most = has_plain_line_ends(encoding) ? kPiece : size;
    Bytes out;
    out.reserve(size);
    Text piece;
    piece.reserve(std::min(size, most * 2));
    size_t done = 0;  // characters before the piece
    const auto flush = [&] {
        try {
            out += encodings::encode(piece, encoding, format.big_endian);
        } catch (const encodings::CannotEncode& error) {
            throw encodings::CannotEncode(error.character, done + error.position);
        }
        done += piece.size();
        piece.clear();
        if (encoding == Encoding::utf8_bom) {
            encoding = Encoding::utf8;  // the mark stands only at the start of a file
        }
    };
    if (encoding == Encoding::utf8_bom) {
        flush();
    }
    bool first = true;
    for (const PackedText& line : lines.packed) {
        if (piece.empty() && has_plain_line_ends(encoding)) {  // most lines of most files
            const size_t before = out.size();
            out += first ? "" : to_string(format.line_end);
            if (line.append_ascii(out)) {
                first = false;
                done += out.size() - before;
                continue;
            }
            out.resize(before);
        }
        if (!std::exchange(first, false)) {
            for (const char* c = to_string(format.line_end); *c != '\0'; ++c) {
                piece.push_back(static_cast<char32_t>(*c));
            }
        }
        line.append_to(piece);
        if (piece.size() > most) {
            flush();
        }
    }
    flush();
    return out;
}

}  // namespace ded
