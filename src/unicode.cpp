#include "unicode.h"

#include <utf8proc.h>

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>

namespace ded::unicode {
namespace {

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
