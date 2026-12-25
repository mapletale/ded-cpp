// The same key in the Latin and the Russian keyboard layout (QWERTY and ЙЦУКЕН), so that shortcuts
// work in both.
#pragma once

namespace ded::layout {

char32_t to_latin(char32_t ch);  // the character itself if there is no such key
char32_t to_cyrillic(char32_t ch);

}  // namespace ded::layout
