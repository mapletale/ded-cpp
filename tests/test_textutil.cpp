#include <doctest/doctest.h>

#include <chrono>
#include <functional>

#include "helpers.h"
#include "outline.h"
#include "pattern.h"
#include "textutil.h"

using namespace ded;
using namespace ded::textutil;

namespace {

std::vector<Index> begins(const std::vector<Pattern::Match>& matches) {
    std::vector<Index> out;
    for (const auto& match : matches) {
        out.push_back(match.begin);
    }
    return out;
}

Pattern regex(TextView query) {
    return {query, {.match_case = true, .whole_word = false, .regex = true}};
}

double seconds(const std::function<void()>& work) {
    const auto start = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace

TEST_CASE("columns on the screen") {
    const Text line = U"a\tб中c";
    CHECK(col_to_x(line, 2, 4) == 4);
    CHECK(col_to_x(line, 4, 4) == 7);
    CHECK(x_to_col(line, 4, 4) == 2);
    CHECK(x_to_col(line, 5, 4) == 3);
    CHECK(x_to_col(line, 6, 4) == 3);  // the second half of a wide character
    CHECK(x_to_col(line, 7, 4) == 4);
    CHECK(x_to_col(line, 99, 4) == 5);
    CHECK(x_to_col(line, -1, 4) == 0);
}

TEST_CASE("the column of a line that is measured in parts") {
    const Text line = U"a\tж日本\u0301\t\t語 e\u0301\x7F\u00AD\u0483ю\U0001F600\tz";
    for (const int tab : {1, 4, 8}) {
        for (Index i = 0; i <= std::ssize(line); ++i) {
            const TextView view = line;
            const auto at = static_cast<size_t>(i);
            const Index x = textutil::col_to_x(line, i, tab);
            CHECK(textutil::column_after(view.substr(0, at), 0, tab) == x);
            CHECK(textutil::column_after(view.substr(at), x, tab) ==
                  textutil::col_to_x(line, std::ssize(line), tab));
        }
    }
}

TEST_CASE("wrapping by words") {
    CHECK(wrap_points(U"один два три четыре", 10, 4) == std::vector<Index>{0, 9});
    CHECK(wrap_points(Text(25, U'x'), 10, 4) == std::vector<Index>{0, 10, 20});
    CHECK(wrap_points(Text(7, U'中'), 4, 4) == std::vector<Index>{0, 2, 4, 6});
    CHECK(wrap_points(U"", 80, 4) == std::vector<Index>{0});
    CHECK(wrap_points(U"中中", 1, 4) == std::vector<Index>{0, 1});  // never an endless loop
}

TEST_CASE("wrapping a very long line is fast") {
    const Text line(2'000'000, U'中');
    CHECK(seconds([&] { CHECK(wrap_points(line, 80, 4).size() == 50'000); }) < 5);
}

TEST_CASE("lines and words") {
    CHECK(split_lines(U"") == std::vector<Text>{U""});
    CHECK(split_lines(U"a\n") == std::vector<Text>{U"a", U""});
    CHECK(join(split_lines(U"\na\n\nb"), U"\n") == U"\na\n\nb");
    CHECK(split_words(U" a\u00A0b \tc ") == std::vector<Text>{U"a\u00A0b", U"c"});
    CHECK(justify_words({U"a", U"bb", U"c"}, 8) == U"a  bb  c");
    CHECK(justify_words({U"alone"}, 8) == U"alone");
}

TEST_CASE("empty matches") {
    CHECK(begins(regex(U"x*").find_all(U"axb")) == std::vector<Index>{0, 1, 2, 3});
    CHECK(begins(regex(U"$").find_all(U"ab")) == std::vector<Index>{2});
    CHECK(begins(regex(U"").find_all(U"ab")) == std::vector<Index>{0, 1, 2});
}

TEST_CASE("search in any alphabet and in text that is not Unicode") {
    const PatternOptions word{.match_case = false, .whole_word = true, .regex = false};
    CHECK(Pattern(U"ёж", word).search(U"Ёжик ЁЖ")->begin == 5);
    CHECK(Pattern(U"a.b", word).search(U"axb a.b")->begin == 4);
    const Text odd = U"a" + Text(1, char32_t{0xDC98}) + U"b" + Text(1, char32_t{0xD83D});
    CHECK(regex(U"b.").search(odd)->begin == 2);
    CHECK(Pattern(Text(1, char32_t{0xDC98}), {}).search(odd)->begin == 1);
    CHECK(Pattern(Text(1, U'\0'), {}).search(Text(U"a") + Text(1, U'\0'))->begin == 1);
}

TEST_CASE("\\w and \\b mean the same as words of the editor") {
    const auto found = [](TextView pattern, TextView text) { return begins(regex(pattern).find_all(text)); };
    const Text accent = U"e\u0301a\u203F_";  // a mark over a letter and a connector are not in words
    CHECK(found(UR"(\w)", accent) == std::vector<Index>{0, 2, 4});
    CHECK(found(UR"(\W)", accent) == std::vector<Index>{1, 3});
    CHECK(found(UR"([\W])", accent) == std::vector<Index>{1, 3});
    CHECK(found(UR"([^\W_])", accent) == std::vector<Index>{0, 2});
    CHECK(found(UR"(\b)", accent) == std::vector<Index>{0, 1, 2, 3, 4, 5});
    CHECK(found(UR"(\B)", U"ab") == std::vector<Index>{1});
    CHECK(found(UR"([]\w])", U"]-a") == std::vector<Index>{0, 2});
    CHECK(found(UR"([^]\w])", U"]-a") == std::vector<Index>{1});
    CHECK(found(UR"([[:digit:]\b]\w)", U"1a\ba") == std::vector<Index>{0, 2});
    CHECK(found(UR"(\Q\w\E\w)", UR"(a\wb)") == std::vector<Index>{1});
    CHECK(found(UR"((?#\b)\\w)", UR"(\w)") == std::vector<Index>{0});
    CHECK(found(UR"(\w{2})", U"abc") == std::vector<Index>{0});
}

TEST_CASE("wrong expressions") {
    for (const TextView bad : {U"(", U"[a", U"(?P<", U"\\", U"*"}) {
        CHECK_THROWS_AS(regex(bad), Pattern::Error);
    }
    const Pattern one = regex(U"(?<name>a)");
    for (const TextView bad : {UR"(\2)", UR"(\g<other>)", UR"(\g<)", UR"(\g<>)", UR"(\q)", U"\\"}) {
        CHECK_THROWS_AS(Replacement(bad, one, true), Pattern::Error);
    }
    const auto expand = [&](TextView text, bool as_regex) {
        return Replacement(text, one, as_regex).expand(U"a", *one.search(U"a"));
    };
    CHECK(expand(UR"(\1\g<name>\g<1>\t\\)", true) == U"aaa\t\\");
    CHECK(expand(UR"(\1)", false) == UR"(\1)");
}

TEST_CASE("an expression that would never end") {
    const Text line(5000, U'a');
    CHECK(seconds([&] { CHECK_THROWS_AS(regex(U"(a|a)+$(?<!a)").search(line), Pattern::Error); }) < 20);
}

TEST_CASE("sections of prose and code") {
    using outline::Section;
    using outline::Style;
    const auto prose =
        split_lines(U"Preface text.\n\nГлава 1\n\nт\n\nГЛАВА 2. Дорога\n\nт\n\n1. milk\n2. eggs\n");
    CHECK(outline::sections(prose, Style::prose, 4) == std::vector<Section>{{2, 5}, {6, 12}});
    const auto code =
        split_lines(U"def f(x):\n    if x:\n        return 1\n\n    return 2\n\ndef g():\n    pass");
    CHECK(outline::sections(code, Style::code, 4) == std::vector<Section>{{0, 4}, {1, 2}, {6, 7}});
    CHECK(outline::section_at(code, 2, Style::code, 4) == Section{1, 2});
    CHECK(outline::section_at(code, 4, Style::code, 4) == Section{0, 4});
    CHECK(outline::section_at(split_lines(U"\n"), 1, Style::code, 4) == std::nullopt);
    const auto fenced = split_lines(U"# A\n```\n# not a heading\n```\n# B\nx");
    CHECK(outline::sections(fenced, Style::markdown, 4) == std::vector<Section>{{0, 3}, {4, 5}});
}
