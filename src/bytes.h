// Basic data types shared by the whole program.
#pragma once

#include <string>
#include <string_view>

namespace ded {

// Raw content of a file. Every value of a byte is allowed.
using Bytes = std::string;
using ByteView = std::string_view;

// Text inside the editor: one element is one Unicode code point. Two kinds of code points that are
// not characters are allowed, so that nothing is lost between opening and saving a file:
//   U+DC80..U+DCFF  a byte that could not be decoded (the low 8 bits are the byte)
//   U+D800..U+DFFF  half of a UTF-16 pair found alone in a UTF-16 file
using Text = std::u32string;
using TextView = std::u32string_view;

}  // namespace ded
