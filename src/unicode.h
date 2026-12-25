// Properties of characters and conversion between UTF-8 and text.
#pragma once

#include "bytes.h"

namespace ded::unicode {

// Letters of any alphabet (categories L*).
bool is_letter(char32_t ch);
// Numeric characters that are not decimal digits, such as "²" and "½" (No, Nl).
bool is_other_number(char32_t ch);
bool is_digit(char32_t ch);  // decimal digits of any script (Nd)
// Spaces of all kinds, tabs and line ends, as str.isspace() of Python.
bool is_space(char32_t ch);
bool is_upper(char32_t ch);
bool is_lower(char32_t ch);
// A part of a word: a letter, a number or "_".
bool is_word(char32_t ch);

char32_t to_lower(char32_t ch);
char32_t to_upper(char32_t ch);
// These may change the length: "ß" becomes "SS".
Text upper(TextView text);
Text lower(TextView text);
Text swap_case(TextView text);
// The form for comparing texts without regard to case.
Text fold_case(TextView text);
// The ordinary character behind a compatibility one ("𝗔" is "A"), or the character itself if there
// is no single one.
char32_t plain(char32_t ch);

// The number of cells that a character takes in the terminal; 2 for control characters, which are
// shown as ^X. Tabs are up to the caller.
int width(char32_t ch);
// Characters that cannot be seen: format characters and separators of lines.
bool is_invisible(char32_t ch);
// A space that is not U+0020 (Zs).
bool is_space_separator(char32_t ch);

// Strict check: no overlong forms, no surrogates, nothing above U+10FFFF.
bool is_utf8(ByteView data);

// Decode UTF-8. A byte that is not a part of a valid character becomes U+DC80..U+DCFF.
Text from_utf8(ByteView data);

// The opposite of from_utf8(): U+DC80..U+DCFF become the bytes they stand for. Other surrogates
// have no UTF-8 form; they are written the way Python's "surrogatepass" does, as three bytes.
Bytes to_utf8(TextView text);

// Append one code point (not a surrogate) as UTF-8.
void append_utf8(Bytes& out, char32_t ch);

// Normalization form C: letters with accents as single characters. Bytes that are not valid
// UTF-8 are returned unchanged.
Bytes nfc(ByteView utf8);

}  // namespace ded::unicode
