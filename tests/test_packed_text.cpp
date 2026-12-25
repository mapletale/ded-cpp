#include <doctest/doctest.h>

#include <algorithm>
#include <random>

#include "helpers.h"
#include "packed_text.h"

using namespace ded;

namespace {

// Characters of one, two and four bytes, and those on the borders between them.
Text random_text(std::mt19937& random) {
    static constexpr TextView kSets[] = {U"ab \n\u00FF",
                                         U"aя\u0100\uFFFF\xDC80"
                                         U"\n",
                                         U"aя\U00010000\U0010FFFF\n"};
    const TextView set = kSets[random() % 3];
    Text text(random() % 40, U' ');
    for (char32_t& ch : text) {
        ch = set[random() % set.size()];
    }
    return text;
}

}  // namespace

TEST_CASE("packed text is the same text") {
    std::mt19937 random(1);
    for (int i = 0; i < 20000; ++i) {
        const Text text = random_text(random);
        const PackedText packed(text);
        REQUIRE(packed.text() == text);
        REQUIRE(packed.size() == text.size());
        REQUIRE(packed.count(U'\n') == static_cast<size_t>(std::count(text.begin(), text.end(), U'\n')));
        const size_t from = random() % (text.size() + 1);
        const size_t count = random() % (text.size() + 2);
        REQUIRE(packed.find(U'\n', from) == text.find(U'\n', from));
        if (from < text.size()) {
            REQUIRE(packed[from] == text[from]);
        }
        Text part = U"я";
        packed.append_to(part, from, count);
        REQUIRE(part == U"я" + text.substr(from, count));

        // A change gives the same as packing the changed text: also when the widest character goes
        const Text other = random_text(random);
        const PackedText joined =
            PackedText::join({packed.part(0, from), PackedText(other).part(0), packed.part(from)});
        REQUIRE(joined.text() == text.substr(0, from) + other + text.substr(from));
        const PackedText cut = PackedText::join({packed.part(from, count)});
        REQUIRE(cut == PackedText(text.substr(from, count)));
        REQUIRE(cut.hash() == PackedText(text.substr(from, count)).hash());
        REQUIRE((cut == packed) == (text.substr(from, count) == text));

        const std::vector<Text> lines = textutil::split_lines(text);
        REQUIRE((Lines(packed.split_lines()) == Lines(lines)));
    }
}

TEST_CASE("packed text is copied and moved") {
    for (const Text& text : {Text(), Text(U"short"), Text(100, U'я')}) {
        PackedText first(text);
        PackedText second = first;
        CHECK((second == first));
        const PackedText third = std::move(first);
        CHECK(third.text() == text);
        second = PackedText(U"another text that is long enough");
        second = third;
        CHECK(second.text() == text);
        const PackedText& same = second;
        second = same;
        CHECK(second.text() == text);
    }
    CHECK(sizeof(PackedText) == 16);
}
