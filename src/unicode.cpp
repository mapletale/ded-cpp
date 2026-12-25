#include "unicode.h"

#include <utf8proc.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <new>

namespace ded::unicode {
namespace {

struct SpecialUpper {
    char32_t character;
    const char32_t* upper;
};

#include "special_upper.inc"

utf8proc_category_t category_of(char32_t ch) {
    return utf8proc_category(static_cast<utf8proc_int32_t>(ch));
}

void append_upper(Text& out, char32_t ch) {
    if (ch >= 0x80) {
        const auto* special = std::lower_bound(
            std::begin(kSpecialUpper), std::end(kSpecialUpper), ch,
            [](const SpecialUpper& entry, char32_t value) { return entry.character < value; });
        if (special != std::end(kSpecialUpper) && special->character == ch) {
            out += special->upper;
            return;
        }
    }
    out.push_back(to_upper(ch));
}

bool is_cased(char32_t ch) {
    return is_upper(ch) || is_lower(ch) || category_of(ch) == UTF8PROC_CATEGORY_LT;
}

// Characters that do not end a word for the rule about the last sigma: accents, apostrophes.
bool is_skipped(char32_t ch) {
    switch (category_of(ch)) {
        case UTF8PROC_CATEGORY_MN:
        case UTF8PROC_CATEGORY_ME:
        case UTF8PROC_CATEGORY_CF:
        case UTF8PROC_CATEGORY_LM:
        case UTF8PROC_CATEGORY_SK:
            return true;
        default:
            return ch == U'\'' || ch == U'.' || ch == U':' || ch == U'\u00B7' || ch == U'\u2018' ||
                   ch == U'\u2019' || ch == U'\u2024' || ch == U'\u2027';
    }
}

// The Greek letter sigma has another form at the end of a word.
bool is_last_sigma(TextView text, size_t at) {
    size_t before = at;
    while (before > 0 && is_skipped(text[before - 1])) {
        --before;
    }
    if (before == 0 || !is_cased(text[before - 1])) {
        return false;
    }
    size_t after = at + 1;
    while (after < text.size() && is_skipped(text[after])) {
        ++after;
    }
    return after == text.size() || !is_cased(text[after]);
}

void append_lower(Text& out, TextView text, size_t at) {
    if (text[at] == U'\u03A3') {
        out.push_back(is_last_sigma(text, at) ? U'\u03C2' : U'\u03C3');
    } else if (text[at] == U'\u0130') {
        out += U"i\u0307";
    } else {
        out.push_back(to_lower(text[at]));
    }
}

// The length of the valid character at data[pos], or 0. Table 3-7 of the Unicode standard.
size_t valid_length(ByteView data, size_t pos) {
    const auto at = [&](size_t i) -> unsigned {
        return pos + i < data.size() ? static_cast<unsigned char>(data[pos + i]) : 0U;
    };
    const auto tail = [&](size_t i) { return (at(i) & 0xC0U) == 0x80U; };
    const unsigned first = at(0);
    const unsigned second = at(1);
    if (first < 0x80) {
        return 1;
    }
    if (first >= 0xC2 && first <= 0xDF) {
        return tail(1) ? 2 : 0;
    }
    if (first >= 0xE0 && first <= 0xEF) {
        const unsigned low = first == 0xE0 ? 0xA0 : 0x80;
        const unsigned high = first == 0xED ? 0x9F : 0xBF;
        return second >= low && second <= high && tail(2) ? 3 : 0;
    }
    if (first >= 0xF0 && first <= 0xF4) {
        const unsigned low = first == 0xF0 ? 0x90 : 0x80;
        const unsigned high = first == 0xF4 ? 0x8F : 0xBF;
        return second >= low && second <= high && tail(2) && tail(3) ? 4 : 0;
    }
    return 0;
}

}  // namespace

bool is_letter(char32_t ch) {
    switch (utf8proc_category(static_cast<utf8proc_int32_t>(ch))) {
        case UTF8PROC_CATEGORY_LU:
        case UTF8PROC_CATEGORY_LL:
        case UTF8PROC_CATEGORY_LT:
        case UTF8PROC_CATEGORY_LM:
        case UTF8PROC_CATEGORY_LO:
            return true;
        default:
            return false;
    }
}

bool is_other_number(char32_t ch) {
    const auto category = utf8proc_category(static_cast<utf8proc_int32_t>(ch));
    return category == UTF8PROC_CATEGORY_NO || category == UTF8PROC_CATEGORY_NL;
}

char32_t to_lower(char32_t ch) {
    return static_cast<char32_t>(utf8proc_tolower(static_cast<utf8proc_int32_t>(ch)));
}

char32_t to_upper(char32_t ch) {
    return static_cast<char32_t>(utf8proc_toupper(static_cast<utf8proc_int32_t>(ch)));
}

bool is_digit(char32_t ch) {
    return category_of(ch) == UTF8PROC_CATEGORY_ND;
}

bool is_space(char32_t ch) {
    if (ch < 0x80) {
        return ch == U' ' || (ch >= 0x09 && ch <= 0x0D) || (ch >= 0x1C && ch <= 0x1F);
    }
    const auto category = category_of(ch);
    return ch == 0x85 || category == UTF8PROC_CATEGORY_ZS || category == UTF8PROC_CATEGORY_ZL ||
           category == UTF8PROC_CATEGORY_ZP;
}

bool is_upper(char32_t ch) {
    return utf8proc_isupper(static_cast<utf8proc_int32_t>(ch)) != 0;
}
bool is_lower(char32_t ch) {
    return utf8proc_islower(static_cast<utf8proc_int32_t>(ch)) != 0;
}

bool is_word(char32_t ch) {
    if (ch < 0x80) {
        return (ch >= U'a' && ch <= U'z') || (ch >= U'A' && ch <= U'Z') || (ch >= U'0' && ch <= U'9') ||
               ch == U'_';
    }
    return is_letter(ch) || is_digit(ch) || is_other_number(ch);
}

Text upper(TextView text) {
    Text out;
    out.reserve(text.size());
    for (const char32_t ch : text) {
        append_upper(out, ch);
    }
    return out;
}

Text lower(TextView text) {
    Text out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        append_lower(out, text, i);
    }
    return out;
}

Text swap_case(TextView text) {
    Text out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (is_upper(text[i])) {
            append_lower(out, text, i);
        } else if (is_lower(text[i])) {
            append_upper(out, text[i]);
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

Text fold_case(TextView text) {
    Text out;
    out.reserve(text.size());
    for (const char32_t ch : text) {
        if (ch < 0x80) {
            out.push_back(ch >= U'A' && ch <= U'Z' ? ch + 32 : ch);
            continue;
        }
        std::array<utf8proc_int32_t, 8> folded{};
        int boundary = 0;
        const auto count = utf8proc_decompose_char(static_cast<utf8proc_int32_t>(ch), folded.data(),
                                                   folded.size(), UTF8PROC_CASEFOLD, &boundary);
        if (count < 1 || count > static_cast<utf8proc_ssize_t>(folded.size())) {
            out.push_back(ch);
            continue;
        }
        for (size_t i = 0; i < static_cast<size_t>(count); ++i) {
            out.push_back(static_cast<char32_t>(folded.at(i)));
        }
    }
    return out;
}

char32_t plain(char32_t ch) {
    std::array<utf8proc_int32_t, 32> parts{};
    int boundary = 0;
    const auto count = utf8proc_decompose_char(
        static_cast<utf8proc_int32_t>(ch), parts.data(), parts.size(),
        static_cast<utf8proc_option_t>(UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT), &boundary);
    return count == 1 ? static_cast<char32_t>(parts[0]) : ch;
}

int width(char32_t ch) {
    if (ch < 32 || ch == 127) {
        return 2;
    }
    if (ch < 0x300) {
        return 1;
    }
    const utf8proc_property_t* property = utf8proc_get_property(static_cast<utf8proc_int32_t>(ch));
    switch (property->category) {
        case UTF8PROC_CATEGORY_CN:
            return 1;  // unassigned: terminals disagree on its width
        case UTF8PROC_CATEGORY_MN:
        case UTF8PROC_CATEGORY_ME:
            return 0;
        case UTF8PROC_CATEGORY_CF:
        case UTF8PROC_CATEGORY_ZL:
        case UTF8PROC_CATEGORY_ZP:
        case UTF8PROC_CATEGORY_CS:
            return 1;  // always drawn as a mark
        default:
            break;
    }
    if (property->combining_class != 0) {
        return 0;
    }
    return utf8proc_charwidth(static_cast<utf8proc_int32_t>(ch)) == 2 ? 2 : 1;
}

bool is_invisible(char32_t ch) {
    switch (category_of(ch)) {
        case UTF8PROC_CATEGORY_CC:
        case UTF8PROC_CATEGORY_CF:
        case UTF8PROC_CATEGORY_ZL:
        case UTF8PROC_CATEGORY_ZP:
            return true;
        default:
            return false;
    }
}

bool is_space_separator(char32_t ch) {
    return category_of(ch) == UTF8PROC_CATEGORY_ZS;
}

bool is_utf8(ByteView data) {
    for (size_t pos = 0; pos < data.size();) {
        const size_t length = valid_length(data, pos);
        if (length == 0) {
            return false;
        }
        pos += length;
    }
    return true;
}

Text from_utf8(ByteView data) {
    Text out;
    out.reserve(data.size());
    for (size_t pos = 0; pos < data.size();) {
        const size_t length = valid_length(data, pos);
        const auto first = static_cast<unsigned char>(data[pos]);
        if (length == 0) {
            out.push_back(0xDC00U + first);
            ++pos;
            continue;
        }
        static constexpr unsigned kMask[] = {0, 0x7F, 0x1F, 0x0F, 0x07};
        char32_t ch = first & kMask[length];
        for (size_t i = 1; i < length; ++i) {
            ch = (ch << 6U) | (static_cast<unsigned char>(data[pos + i]) & 0x3FU);
        }
        out.push_back(ch);
        pos += length;
    }
    return out;
}

void append_utf8(Bytes& out, char32_t ch) {
    const auto put = [&out](char32_t byte) { out.push_back(static_cast<char>(byte)); };
    if (ch < 0x80) {
        put(ch);
    } else if (ch < 0x800) {
        put(0xC0U | (ch >> 6U));
        put(0x80U | (ch & 0x3FU));
    } else if (ch < 0x10000) {
        put(0xE0U | (ch >> 12U));
        put(0x80U | ((ch >> 6U) & 0x3FU));
        put(0x80U | (ch & 0x3FU));
    } else {
        put(0xF0U | (ch >> 18U));
        put(0x80U | ((ch >> 12U) & 0x3FU));
        put(0x80U | ((ch >> 6U) & 0x3FU));
        put(0x80U | (ch & 0x3FU));
    }
}

Bytes to_utf8(TextView text) {
    Bytes out;
    out.reserve(text.size());
    for (const char32_t ch : text) {
        if (ch >= 0xDC80 && ch <= 0xDCFF) {
            out.push_back(static_cast<char>(ch & 0xFFU));
        } else {
            append_utf8(out, ch);
        }
    }
    return out;
}

Bytes nfc(ByteView utf8) {
    utf8proc_uint8_t* result = nullptr;
    const auto options = static_cast<utf8proc_option_t>(UTF8PROC_STABLE | UTF8PROC_COMPOSE);
    const utf8proc_ssize_t length =
        utf8proc_map(reinterpret_cast<const utf8proc_uint8_t*>(utf8.data()),
                     static_cast<utf8proc_ssize_t>(utf8.size()), &result, options);
    const std::unique_ptr<utf8proc_uint8_t, decltype(&std::free)> owner(result, &std::free);
    if (length == UTF8PROC_ERROR_NOMEM) {
        throw std::bad_alloc();
    }
    if (length < 0) {
        return Bytes(utf8);
    }
    return Bytes(reinterpret_cast<const char*>(result), static_cast<size_t>(length));
}

}  // namespace ded::unicode
