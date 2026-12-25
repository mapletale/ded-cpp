// The content of a text file: lines, encoding and line endings.
#pragma once

#include <optional>
#include <vector>

#include "bytes.h"
#include "encodings.h"
#include "packed_text.h"

namespace ded {

enum class LineEnd { lf, crlf, cr };

const char* to_string(LineEnd end);  // the characters themselves

// Everything needed to write a file back the way it was.
struct TextFormat {
    Encoding encoding = Encoding::utf8;
    LineEnd line_end = LineEnd::lf;
    bool big_endian = false;  // UTF-16 with the high byte first
};

struct DecodedText {
    Lines lines;  // at least one, without line ends
    TextFormat format;
    bool mixed_line_ends = false;  // the file had different line ends; saving makes them the same
    bool lossy = false;            // the file has bytes that saving cannot write back
};

// Take the content of a file apart. Without an encoding it is guessed.
DecodedText decode_text(ByteView data, std::optional<Encoding> encoding = std::nullopt);

// The content of a file with these lines. Throws encodings::CannotEncode.
Bytes encode_text(const Lines& lines, const TextFormat& format);

}  // namespace ded
