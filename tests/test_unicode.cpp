#include <doctest/doctest.h>

#include "helpers.h"
#include "unicode.h"

using namespace ded;

TEST_CASE("every character survives UTF-8") {
    for (char32_t ch = 0; ch <= 0x10FFFF; ++ch) {
        if (ch >= 0xD800 && ch <= 0xDFFF) {
            continue;
        }
        Bytes out;
        unicode::append_utf8(out, ch);
        const Text back = unicode::from_utf8(out);
        if (back.size() != 1 || back[0] != ch || !unicode::is_utf8(out)) {
            FAIL("U+" << std::hex << static_cast<uint32_t>(ch));
        }
    }
}

TEST_CASE("any bytes survive UTF-8") {
    std::mt19937 random(1);
    static constexpr ByteView kHard = "\xD0\xD1\x80\x81\xBF\xC0\xC1\xE0\xED\xA0\xF0\xF4\xF5\x90\xFF\n az";
    for (int i = 0; i < 20000; ++i) {
        Bytes data(random() % 12, '\0');
        for (char& c : data) {
            c = kHard[random() % kHard.size()];
        }
        CHECK(unicode::to_utf8(unicode::from_utf8(data)) == data);
    }
}

TEST_CASE("wrong forms of UTF-8 are not characters") {
    for (const ByteView bad : {ByteView("\xC0\x80", 2), ByteView("\xE0\x80\x80", 3), ByteView("\xED\xA0\x80"),
                               ByteView("\xF4\x90\x80\x80"), ByteView("\xF5\x80\x80\x80"), ByteView("\x80"),
                               ByteView("\xD0"), ByteView("\xE2\x82"), ByteView("\xF0\x9F\x98")}) {
        CHECK_FALSE(unicode::is_utf8(bad));
        for (const char32_t ch : unicode::from_utf8(bad)) {
            CHECK((ch >= 0xDC80 && ch <= 0xDCFF));
        }
    }
}

TEST_CASE("composed form") {
    CHECK(unicode::nfc("и\u0306е\u0308") == "йё");
    CHECK(unicode::nfc("йё") == "йё");
    CHECK(unicode::nfc("\xFF") == "\xFF");
    CHECK(unicode::nfc("").empty());
}
