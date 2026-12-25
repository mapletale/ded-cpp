#include <doctest/doctest.h>

#include <algorithm>

#include "encodings.h"
#include "helpers.h"

using namespace ded;

namespace {
constexpr TextView kRussian = U"Съешь же ещё этих мягких французских булок, да выпей чаю. «Ёлки» — №5";
constexpr TextView kRussianPlain =
    U"Съешь же ещё этих мягких французских булок, да выпей чаю. Ёлки, ЖЭКи и ящик!";
constexpr TextView kFrench = U"Où est le café? L'été dernier, naïve Zoë a mangé une crème brûlée à Noël.";
}  // namespace

TEST_CASE("the encoding of a text is guessed") {
    const auto check = [](TextView text, Encoding encoding) {
        const Bytes data = encodings::encode(text, encoding);
        CAPTURE(encodings::codec_name(encoding));
        CHECK(encodings::detect(data) == encoding);
        CHECK(u8(encodings::decode(data, encoding)) == u8(text));
    };
    check(kRussian, Encoding::utf8);
    check(kRussian, Encoding::utf8_bom);
    check(kRussian, Encoding::cp1251);
    check(kRussianPlain, Encoding::cp1251);
    check(kRussianPlain, Encoding::koi8_r);
    check(kRussianPlain, Encoding::cp866);
    check(kRussian, Encoding::utf16);
    check(kFrench, Encoding::cp1252);
    check(U"Plain ASCII", Encoding::utf8);
    check(U"", Encoding::utf8);
}

TEST_CASE("any bytes survive any encoding with one byte or UTF-8") {
    Bytes all;
    for (int i = 0; i < 256; ++i) {
        all.push_back(static_cast<char>(i));
    }
    for (const Encoding encoding : encodings::all()) {
        if (encoding == Encoding::utf16 || encoding == Encoding::utf8_bom) {
            continue;
        }
        CAPTURE(encodings::codec_name(encoding));
        CHECK(encodings::encode(encodings::decode(all, encoding), encoding) == all);
    }
}

TEST_CASE("UTF-16") {
    const Text text = U"Ёж 你好 😀";
    for (const bool big : {false, true}) {
        const Bytes data = encodings::encode(text, Encoding::utf16, big);
        CHECK(encodings::has_big_endian_bom(data) == big);
        const Text back = encodings::decode(data, Encoding::utf16);
        CHECK(u8(back) == u8(text));
        CHECK(encodings::is_lossless(data, back, Encoding::utf16));
        const Bytes cut = data.substr(0, data.size() - 1);
        CHECK_FALSE(encodings::is_lossless(cut, encodings::decode(cut, Encoding::utf16), Encoding::utf16));
    }
    SUBCASE("half of a pair is kept") {
        const Bytes data("\xFF\xFE\x3D\xD8\x41\x00", 6);
        const Text back = encodings::decode(data, Encoding::utf16);
        REQUIRE(back.size() == 2);
        CHECK(back[0] == 0xD83D);
        CHECK(encodings::encode(back, Encoding::utf16) == data);
        CHECK_THROWS_AS(encodings::encode(back, Encoding::utf8), encodings::CannotEncode);
    }
}

TEST_CASE("a character that the encoding does not have is reported with its place") {
    for (const Encoding encoding : {Encoding::cp1251, Encoding::koi8_r, Encoding::cp866, Encoding::iso8859_5,
                                    Encoding::cp1252, Encoding::latin1}) {
        try {
            encodings::encode(U"ab你", encoding);
            FAIL("no error");
        } catch (const encodings::CannotEncode& error) {
            CHECK(error.position == 2);
            CHECK(error.character == U'你');
        }
    }
}

TEST_CASE("broken UTF-8 is still UTF-8") {
    Bytes good;
    for (int i = 0; i < 50; ++i) {
        good += "Привет, мир! ";
    }
    CHECK(encodings::detect(good + "\xFF\xFE bad \x80 bytes " + good) == Encoding::utf8);
}

TEST_CASE("a file changed by another program") {
    const auto cp1251 = encodings::encode(kRussian, Encoding::cp1251);
    CHECK(encodings::detect_again(cp1251, Encoding::koi8_r) == Encoding::koi8_r);
    CHECK(encodings::detect_again("plain", Encoding::cp866) == Encoding::cp866);
    CHECK(encodings::detect_again("plain", Encoding::utf16) == Encoding::utf8);
    CHECK(encodings::detect_again("plain", Encoding::utf8_bom) == Encoding::utf8);
    CHECK(encodings::detect_again("Привет", Encoding::cp1251) == Encoding::utf8);
    CHECK(encodings::detect_again("\xEF\xBB\xBFx", Encoding::cp1251) == Encoding::utf8_bom);
}

TEST_CASE("names of encodings") {
    for (const Encoding encoding : encodings::all()) {
        CHECK(encodings::from_name(encodings::codec_name(encoding)) == encoding);
        CHECK(encodings::from_name(encodings::short_name(encoding)).value_or(encoding) == encoding);
    }
    CHECK(encodings::from_name(" Windows-1251 ") == Encoding::cp1251);
    CHECK(encodings::from_name("KOI8_R") == Encoding::koi8_r);
    CHECK_FALSE(encodings::from_name("utf-99"));
    CHECK_FALSE(encodings::from_name("  "));
}
