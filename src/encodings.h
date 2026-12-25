// Detecting and converting the encodings of files.
#pragma once

#include <optional>
#include <span>
#include <stdexcept>
#include <string>

#include "bytes.h"

namespace ded {

enum class Encoding { utf8, utf8_bom, cp1251, koi8_r, cp866, utf16, iso8859_5, cp1252, latin1 };

namespace encodings {

// A character of the text does not exist in the encoding.
class CannotEncode : public std::runtime_error {
  public:
    CannotEncode(char32_t ch, size_t where);
    char32_t character;
    size_t position;  // index in the text
};

// All encodings in the order of the menu.
std::span<const Encoding> all();

const char* short_name(Encoding encoding);    // for the status bar: "CP1251"
const char* display_name(Encoding encoding);  // for menus: "Windows-1251"

// The name stored in files shared with the Python version of ded: "cp1251", "koi8_r".
const char* codec_name(Encoding encoding);

// Understand a name typed by a person: "win1251", "KOI8-R", "866".
std::optional<Encoding> from_name(std::string_view name);

// Guess the encoding of a file.
Encoding detect(ByteView data);

// The encoding of a file that was read as `old` and has been changed by another program.
Encoding detect_again(ByteView data, Encoding old);

// Decode. Bytes without a meaning are kept as described in bytes.h.
Text decode(ByteView data, Encoding encoding);

// Encode; throws CannotEncode. big_endian matters only for UTF-16.
Bytes encode(TextView text, Encoding encoding, bool big_endian = false);

// Would saving the text write the same bytes again (not counting a missing BOM)?
bool is_lossless(ByteView data, TextView text, Encoding encoding);

bool has_big_endian_bom(ByteView data);

}  // namespace encodings
}  // namespace ded
