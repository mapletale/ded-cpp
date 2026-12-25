// What the fuzzing programs share. Each of them gets endless random input from libFuzzer; a wrong
// result stops the program, and the input that has caused it is kept.
#pragma once

#include <fuzzer/FuzzedDataProvider.h>

#include <cstdio>
#include <cstdlib>

#include "unicode.h"

// NOLINTNEXTLINE: the line of the caller is needed
#define REQUIRE(condition)                                                                          \
    do {                                                                                            \
        if (!(condition)) {                                                                         \
            std::fprintf(stderr, "%s:%d: this must be true: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                           \
        }                                                                                           \
    } while (false)

// Text that is not only what UTF-8 can hold: "\xFF" and a byte is one of the unusual characters.
inline ded::Text text_from(ded::ByteView data) {
    static constexpr char32_t kUnusual[] = {
        U'\0',  U'\r',  0x85,   0xA0,    0xAD,    0x300,   0x301,    0x345,  0x5D0,  0x627,  0x200B,
        0x200D, 0x202E, 0x2028, 0x3000,  0x65E5,  0xD800,  0xDC00,   0xDC80, 0xDCFF, 0xDFFF, 0xFE0F,
        0xFEFF, 0xFFFD, 0xFFFE, 0x1D400, 0x1F600, 0x1F468, 0x10FFFF, 0x130,  0xDF,   0x1C6};
    ded::Text out;
    while (!data.empty()) {
        const size_t found = std::min(data.find('\xFF'), data.size());
        out += ded::unicode::from_utf8(data.substr(0, found));
        data.remove_prefix(found);
        if (data.size() > 1) {
            out += kUnusual[static_cast<unsigned char>(data[1]) % std::size(kUnusual)];
        }
        data.remove_prefix(std::min<size_t>(data.size(), 2));
    }
    return out;
}

inline ded::Text take_text(FuzzedDataProvider& data, size_t longest) {
    return text_from(data.ConsumeRandomLengthString(longest));
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size);
