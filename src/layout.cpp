#include "layout.h"

#include "bytes.h"

namespace ded::layout {
namespace {
constexpr TextView kCyrillic = U"ёйцукенгшщзхъфывапролджэячсмитьбю.ЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,";
constexpr TextView kLatin = U"`qwertyuiop[]asdfghjkl;'zxcvbnm,./~QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>?";
static_assert(kCyrillic.size() == kLatin.size());

char32_t change(char32_t ch, TextView from, TextView to) {
    const size_t at = from.find(ch);
    return at == TextView::npos ? ch : to[at];
}
}  // namespace

char32_t to_latin(char32_t ch) {
    return change(ch, kCyrillic, kLatin);
}
char32_t to_cyrillic(char32_t ch) {
    return change(ch, kLatin, kCyrillic);
}

}  // namespace ded::layout
