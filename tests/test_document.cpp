// Every command is also compared with the original ded on random texts: tests/interop/test_document.py
#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>

#include "document.h"
#include "helpers.h"

using namespace ded;

namespace {

constexpr TextView kFruit = U"apple 1\npear 2\npear 3\napple 4\nplum 5\napple 6";
constexpr TextView kMarkdown = U"# Title\nintro\n## One\na\nb\n## Two\nc\n### Deep\nd\n# End\ne";

struct Doc : Document {
    explicit Doc(TextView text, EditSettings settings = {})
        : Document(std::make_shared<EditSettings>(settings)) {
        buffer.reset(textutil::split_lines(text));
    }
    std::string text() const { return u8(buffer.text()); }
    std::string selected() const { return u8(selection_text()); }
    std::string shown() const {
        Text out;
        for (Index row = 0; row >= 0; row = next_row(row)) {
            const auto& hidden = buffer.filter  ? buffer.filter->rows
                                 : buffer.folds ? buffer.folds->rows
                                                : Rows();
            if (hidden.empty() || hidden[row] == 0) {
                out += out.empty() ? U"" : U"|";
                out += buffer.line(row);
            }
        }
        return u8(out);
    }
    void type_all(TextView keys) {
        for (const char32_t ch : keys) {
            type(ch);
        }
    }
};

Pattern plain(TextView query, bool whole_word = false) {
    return {query, {.match_case = false, .whole_word = whole_word, .regex = false}};
}

Pattern regex(TextView query) {
    return {query, {.match_case = false, .whole_word = false, .regex = true}};
}

}  // namespace

// ------------------------------------------------------------------ typing and undo
TEST_CASE("typing is undone by words") {
    Doc d(U"");
    d.type_all(U"раз два");
    CHECK(d.buffer.modified());
    CHECK(d.undo());
    CHECK(d.text() == "раз ");
    CHECK(d.undo());
    CHECK(d.text() == "раз");
    CHECK(d.undo());
    CHECK(d.text().empty());
    CHECK_FALSE(d.buffer.modified());
    CHECK_FALSE(d.undo());
    while (d.redo()) {
    }
    CHECK(d.text() == "раз два");
    CHECK(d.cursor() == Position{0, 7});
}

TEST_CASE("typing after a pause is another step") {
    Doc d(U"");
    Buffer::Clock::time_point now;
    d.buffer.now = [&] { return now; };
    d.type_all(U"ab");
    now += std::chrono::seconds(4);
    d.type_all(U"cd");
    d.undo();
    CHECK(d.text() == "ab");
}

TEST_CASE("a new edit forgets what was undone") {
    Doc d(U"");
    d.type_all(U"ab");
    d.undo();
    d.type(U'x');
    CHECK_FALSE(d.redo());
    CHECK(d.text() == "x");
}

TEST_CASE("undo has a limit, and the text below it counts as changed") {
    Doc d(U"");
    for (int i = 0; i < 5003; ++i) {
        d.type(U'a');
        d.buffer.close_group();
    }
    while (d.undo()) {
    }
    CHECK(d.text() == "aaa");
    CHECK(d.buffer.modified());
}

TEST_CASE("Enter keeps the indent, Backspace goes back by tab stops") {
    Doc d(U"    abc");
    d.set_cursor({0, 7});
    d.newline();
    CHECK(d.text() == "    abc\n    ");
    CHECK(d.cursor() == Position{1, 4});
    d.backspace();
    CHECK(d.text() == "    abc\n");
    d.backspace();
    CHECK(d.text() == "    abc");
}

TEST_CASE("letters with accents are deleted whole") {
    Doc d(U"ае\u0301б");
    d.set_cursor({0, 3});
    d.backspace();
    CHECK(d.text() == "аб");
    d.undo();
    d.set_cursor({0, 1});
    d.erase_right();
    CHECK(d.text() == "аб");
}

TEST_CASE("overwriting") {
    Doc d(U"abc");
    d.overwrite = true;
    d.type_all(U"xy");
    CHECK(d.text() == "xyc");
    d.move_end();
    d.type(U'z');
    CHECK(d.text() == "xycz");
}

TEST_CASE("words go to the next line at the margin") {
    Doc d(U"", {.right_margin = 10, .auto_wrap = true});
    d.type_all(U"слово слово слово");
    CHECK(d.text() == "слово\nслово\nслово");
    CHECK(d.cursor() == Position{2, 5});
}

TEST_CASE("Tab") {
    Doc d(U"abcdef");
    d.select({0, 1}, {0, 3});
    d.tab();
    CHECK(d.text() == "a   def");
    Doc tabs(U"ab", {.expand_tabs = false});
    tabs.set_cursor({0, 1});
    tabs.tab();
    CHECK(tabs.text() == "a\tb");
}

// ------------------------------------------------------------------ moving
TEST_CASE("moving down keeps the column over short lines") {
    Doc d(U"abcdef\nab\nabcdef");
    d.set_cursor({0, 5});
    d.move_vertically(1);
    CHECK(d.cursor() == Position{1, 2});
    d.move_vertically(1);
    CHECK(d.cursor() == Position{2, 5});
    d.move_vertically(1);  // the last line: to its end
    CHECK(d.cursor() == Position{2, 6});
    d.move_vertically(-9);
    CHECK(d.cursor() == Position{0, 6});
}

TEST_CASE("Home goes to the first letter, then to the start") {
    Doc d(U"  ab");
    d.move_end();
    d.move_home();
    CHECK(d.cursor().col == 2);
    d.move_home();
    CHECK(d.cursor().col == 0);
}

TEST_CASE("the cursor cannot leave the text") {
    Doc d(U"ab\nc");
    d.set_cursor({99, 99});
    CHECK(d.cursor() == Position{1, 1});
    d.set_cursor({-1, -1});
    CHECK(d.cursor() == Position{0, 0});
    d.go_to_line(-5);
    CHECK(d.cursor() == Position{0, 0});
    d.move_left();
    d.move_word_left();
    CHECK(d.cursor() == Position{0, 0});
}

TEST_CASE("a zero-width character is one step") {
    Doc d(U"a\u200Bb");
    d.move_right();
    CHECK(d.cursor().col == 1);
    d.erase_right();
    CHECK(d.text() == "ab");
}

TEST_CASE("the pair of a bracket") {
    Doc d(U"f(a[1],\n (b))");
    d.set_cursor({0, 1});
    CHECK(d.match_bracket());
    CHECK(d.cursor() == Position{1, 4});
    CHECK(d.match_bracket());
    CHECK(d.cursor() == Position{0, 1});
    d.set_cursor({0, 0});
    CHECK_FALSE(d.match_bracket());
    CHECK_FALSE(Doc(U"(a").match_bracket());
}

// ------------------------------------------------------------------ the selection
TEST_CASE("cutting a selection of several lines") {
    Doc d(U"один\nдва\nтри");
    d.set_cursor({0, 2});
    d.start_selection();
    d.set_cursor({2, 1});
    CHECK(d.selected() == "ин\nдва\nт");
    CHECK(d.selection_size().lines == 3);
    CHECK(d.selection_size().characters == 8);
    d.erase_selection();
    CHECK(d.text() == "одри");
    d.undo();
    CHECK(d.text() == "один\nдва\nтри");
}

TEST_CASE("a column block") {
    Doc d(U"abcdef\n123456\nxyz");
    d.set_cursor({0, 1});
    d.start_selection(true);
    d.set_cursor({1, 4});
    CHECK(d.selected() == "bcd\n234");
    d.erase_selection();
    CHECK(d.text() == "aef\n156\nxyz");
    d.set_cursor({2, 3});
    d.paste_column(U"XY\nZW");
    CHECK(d.text() == "aef\n156\nxyzXY\n   ZW");
}

TEST_CASE("a column block may reach past the end of a line") {
    Doc d(U"abcdef\nab\nabcdefgh");
    d.set_cursor({0, 2});
    d.start_selection(true);
    d.move_vertically(1);
    d.move_vertically(1);
    d.move_virtually(2);
    CHECK(d.selected() == "cd\n  \ncd");
    d.erase_selection();
    CHECK(d.text() == "abef\nab\nabefgh");
}

// ------------------------------------------------------------------ whole lines
TEST_CASE("case, moving, copying, deleting and sorting lines") {
    Doc d(U"привет мир\nb\na");
    d.set_cursor({0, 2});
    d.change_case(LetterCase::upper);
    CHECK(d.text() == "ПРИВЕТ мир\nb\na");
    d.move_lines(1);
    CHECK(d.text() == "b\nПРИВЕТ мир\na");
    d.duplicate();
    CHECK(d.text() == "b\nПРИВЕТ мир\nПРИВЕТ мир\na");
    CHECK(u8(d.erase_line()) == "ПРИВЕТ мир");
    CHECK(d.text() == "b\nПРИВЕТ мир\na");
    d.sort_lines();
    CHECK(d.text() == "a\nb\nПРИВЕТ мир");
    d.sort_lines(true);
    CHECK(d.text() == "ПРИВЕТ мир\nb\na");
}

TEST_CASE("the indent of a block") {
    Doc d(U"a\nb\n\nc");
    d.select_all();
    d.tab();
    CHECK(d.text() == "    a\n    b\n\n    c");
    d.indent(-1);
    CHECK(d.text() == "a\nb\n\nc");
}

TEST_CASE("spaces at the ends of lines") {
    Doc d(U"a  \n\t\nb\u00A0");
    CHECK(d.strip_trailing() == 2);
    CHECK(d.text() == "a\n\nb\u00A0");
}

TEST_CASE("kinds of case") {
    const auto changed = [](TextView text, LetterCase to) { return u8(change_case(text, to)); };
    CHECK(changed(U"don't stop", LetterCase::title) == "Don't Stop");
    CHECK(changed(U"ЭТО. он! я", LetterCase::sentence) == "Это. Он! Я");
    CHECK(changed(U"Straße", LetterCase::upper) == "STRASSE");
    CHECK(changed(U"аБ", LetterCase::swap) == "Аб");
    CHECK(changed(U"ΟΔΟΣ", LetterCase::lower) == "οδος");
}

TEST_CASE("styled letters become ordinary") {
    Doc d(U"\U0001D5EA\U0001D5F5\U0001D5EE\U0001D601 you\nDo \U0001D40D\U0001D40E\U0001D413");
    CHECK(d.plain_letters() == 7);
    CHECK(d.text() == "What you\nDo NOT");
}

// ------------------------------------------------------------------ bookmarks
TEST_CASE("bookmarks go with their lines") {
    Doc d(U"a\nb\nc\nd");
    d.buffer.marks = {2};
    d.set_cursor({2, 0});
    d.move_lines(-1);
    CHECK(d.buffer.marks == Marks{1});
    d.undo();
    CHECK(d.buffer.marks == Marks{2});
    d.redo();
    CHECK(d.buffer.marks == Marks{1});

    Doc sorted(U"c\na\nb");
    sorted.buffer.marks = {0};
    sorted.sort_lines();
    CHECK(sorted.buffer.marks == Marks{2});

    Doc upper(U"a\nb\nc");
    upper.buffer.marks = {1};
    upper.select_all();
    upper.change_case(LetterCase::upper);
    CHECK(upper.text() == "A\nB\nC");
    CHECK(upper.buffer.marks == Marks{1});
}

TEST_CASE("undo brings back the bookmark of a deleted line and keeps later ones") {
    Doc d(U"a\nb\nc");
    d.buffer.marks = {1, 2};
    d.set_cursor({1, 0});
    d.erase_line();
    d.undo();
    CHECK(d.buffer.marks == Marks{1, 2});
    Doc later(U"a\nb\nc");
    later.type(U'x');
    later.buffer.marks = {2};
    later.undo();
    CHECK(later.buffer.marks == Marks{2});
}

TEST_CASE("the places of edits follow their lines") {
    Text text;
    for (int i = 0; i < 30; ++i) {
        text += U"line\n";
    }
    Doc d(text);
    d.set_cursor({5, 0});
    d.type(U'A');
    d.set_cursor({20, 0});
    d.type(U'B');
    d.set_cursor({0, 0});
    d.insert_text(U"x\ny\n");
    CHECK(d.buffer.spots == std::vector<Position>{{7, 1}, {22, 1}, {2, 0}});
}

TEST_CASE("new content touches only what differs") {
    std::mt19937 random(7);
    const auto any = [&] {
        Text out;
        for (auto i = random() % 7; i > 0; --i) {
            out += std::vector<Text>{U"a\n", U"b\n", U"\n", U"cc\n"}[random() % 4];
        }
        return out + U"a";
    };
    for (int i = 0; i < 3000; ++i) {
        const Text a = any();
        const Text b = any();
        Doc d(a);
        d.set_cursor({static_cast<Index>(random() % 7), 1});
        d.buffer.marks = {static_cast<Index>(random()) % d.buffer.size()};
        const Marks marks = d.buffer.marks;
        d.set_text(b);
        REQUIRE(d.buffer.text() == b);
        CHECK(std::all_of(d.buffer.marks.begin(), d.buffer.marks.end(),
                          [&](Index m) { return m >= 0 && m < d.buffer.size(); }));
        d.undo();
        REQUIRE(d.buffer.text() == a);
        CHECK(d.buffer.marks == marks);
    }
    Doc d(U"1\n2\n3\n4");
    d.set_cursor({3, 0});
    d.buffer.marks = {3};
    d.set_text(U"0\n1\n2\n3\n4");
    CHECK(d.cursor().row == 4);
    CHECK(d.buffer.marks == Marks{4});
}

// ------------------------------------------------------------------ formatting
TEST_CASE("formatting a paragraph") {
    Doc d(U"   Это очень длинная строка, которую нужно разбить на несколько строк.\nвторая\n\nдалее",
          {.right_margin = 20});
    d.format_paragraph();
    for (const Text& line : d.buffer.lines()) {
        CHECK(line.size() <= 20);
    }
    CHECK(d.text().starts_with("   Это очень длинная\nстрока, которую"));
    CHECK(d.text().ends_with("\n\nдалее"));
    CHECK(u8(d.line()) == "далее");
}

TEST_CASE("aligning a line") {
    Doc d(U"abc", {.right_margin = 11});
    d.align(Alignment::center);
    CHECK(d.text() == "    abc");
    d.align(Alignment::right);
    CHECK(d.text() == "        abc");
    d.align(Alignment::left);
    CHECK(d.text() == "abc");
}

// ------------------------------------------------------------------ search
TEST_CASE("search and replacement") {
    Doc d(U"Кот и кот\nещё КОТ");
    CHECK(d.find(plain(U"кот")) == Found::yes);
    CHECK(d.find(plain(U"кот")) == Found::yes);
    CHECK(d.selection_range() == std::pair<Position, Position>({0, 6}, {0, 9}));
    CHECK(d.find(plain(U"кот")) == Found::yes);
    CHECK(d.find(plain(U"кот"), false, false) == Found::no);
    CHECK(d.find(plain(U"кот")) == Found::wrapped);
    CHECK(d.find(plain(U"собака")) == Found::no);
    const Pattern word = plain(U"кот", true);
    CHECK(d.replace_all(word, {U"пёс", word, false}) == 3);
    CHECK(d.text() == "пёс и пёс\nещё пёс");
    d.undo();
    CHECK(d.text() == "Кот и кот\nещё КОТ");
}

TEST_CASE("search back with an expression") {
    Doc d(U"a1 b22 c333");
    d.move_end();
    const Pattern digits = regex(UR"(\d+)");
    CHECK(d.find(digits, true) == Found::yes);
    CHECK(d.selected() == "333");
    CHECK(d.find(digits, true) == Found::yes);
    CHECK(d.selected() == "22");
    CHECK(d.replace_current(digits, {UR"(<\g<0>>)", digits, true}));
    CHECK(d.text() == "a1 b<22> c333");
}

TEST_CASE("a replacement sees the text after the match") {
    Doc d(U"foobar foo");
    const Pattern pattern = regex(U"foo(?=bar)");
    CHECK(d.find(pattern) == Found::yes);
    CHECK(d.replace_current(pattern, {U"X", pattern, true}));
    CHECK(d.text() == "Xbar foo");
}

TEST_CASE("replacing in a selection") {
    const Pattern a = plain(U"a");
    Doc d(U"a a\na a\na a");
    d.select({0, 2}, {2, 1});
    CHECK(d.replace_all(a, {U"b", a, false}, true) == 4);
    CHECK(d.text() == "a b\nb b\nb a");

    const Pattern start = regex(U"^");
    Doc lines(U"a\nb\nc");
    lines.select({0, 0}, {2, 0});  // nothing of the last line is selected
    CHECK(lines.replace_all(start, {U"> ", start, true}, true) == 2);
    CHECK(lines.text() == "> a\n> b\nc");

    Doc breaks(U"a b\na c");
    CHECK(breaks.replace_all(a, {UR"(x\na)", a, true}) == 2);
    CHECK(breaks.text() == "x\na b\nx\na c");
}

TEST_CASE("thousands of replacements that add lines") {
    // Above a limit all of them are made at once. The result must be the same as of a few.
    const auto check = [](Index lines) {
        Text text;
        Text wanted;
        for (Index i = 0; i < lines; ++i) {
            text += i % 10 == 9 ? U"\n" : U"one two\n";
            wanted += i % 10 == 9 ? U"\n" : U"one\nx\n";
        }
        Doc d(text);
        const Marks marks{0, 5, 9, lines - 1, lines};
        d.buffer.marks = marks;
        d.buffer.spots = {{5, 2}, {lines, 0}};
        d.buffer.folds.emplace(Rows(static_cast<size_t>(lines + 1)));
        d.buffer.folds->fold(10, 12);
        const Pattern pattern = regex(U" two");
        CHECK(d.replace_all(pattern, Replacement(U"\\nx", pattern, true)) == lines / 10 * 9);
        CHECK((d.buffer.text() == wanted));
        const auto place = [](Index row) { return row + row / 10 * 9 + row % 10; };
        CHECK((d.buffer.marks == Marks{0, 10, 18, place(lines - 1), place(lines)}));
        CHECK((d.buffer.spots.front() == Position{place(5) + 1, 2}));
        CHECK(std::ssize(d.buffer.folds->rows) == d.buffer.size());
        CHECK(d.undo());
        CHECK((d.buffer.text() == text));
        CHECK((d.buffer.marks == marks));
        CHECK(d.redo());
        CHECK((d.buffer.text() == wanted));
        d.buffer.marks = {place(20)};  // a bookmark that was set later stays at its line
        CHECK(d.undo());
        CHECK((d.buffer.marks == Marks{20}));
        CHECK_FALSE(d.undo());
    };
    check(100);
    check(2000);
    const auto start = std::chrono::steady_clock::now();
    check(300000);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(30));  // it was hours
}

TEST_CASE("formatting thousands of paragraphs") {
    Text text;
    Text wanted;
    for (int i = 0; i < 100000; ++i) {
        text += U"some words\nhere\n\n";
        wanted += U"some words here\n\n";
    }
    Doc d(text);
    const auto start = std::chrono::steady_clock::now();
    d.format_all();
    CHECK((d.buffer.text() == wanted));
    CHECK(d.undo());
    CHECK((d.buffer.text() == text));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(30));
}

TEST_CASE("a replacement that fails changes nothing") {
    Doc d(Text(U"b b\n") + Text(5000, U'a'));
    const Pattern slow = regex(U"b|(?:a|a)+$(?<!a)");
    CHECK_THROWS_AS(d.replace_all(slow, {U"x", slow, true}), Pattern::Error);
    CHECK_FALSE(d.buffer.modified());
    CHECK_FALSE(d.undo());
}

// ------------------------------------------------------------------ drawing
TEST_CASE("drawing lines") {
    Doc d(U"");
    for (int i = 0; i < 3; ++i) {
        d.draw(boxdraw::right, 1);
    }
    d.draw(boxdraw::down, 1);
    d.draw(boxdraw::down, 1);
    CHECK(d.text() == "───┐\n   │\n   │");
    d.set_cursor({0, 1});
    d.draw(boxdraw::down, 2);
    CHECK(d.buffer.line(0)[1] == U'╥');
    d.draw(boxdraw::up, 0);
    CHECK(d.buffer.line(0)[1] == U'─');
}

TEST_CASE("drawing boxes") {
    Doc d(U"one two\nabcdefghij\nab");
    CHECK_FALSE(d.draw_box());
    d.start_selection(true);
    d.move_vertically(2);
    d.move_virtually(8);
    CHECK(d.draw_box());
    CHECK(d.text() == "┌───────┐\n│bcdefgh│j\n└───────┘");
    Doc tabs(U"\tx\nabcdefgh");
    tabs.start_selection(true);
    tabs.move_vertically(1);
    tabs.move_virtually(6);
    CHECK(tabs.draw_box());
    CHECK(u8(tabs.line()) == "└─────┘h");
}

// ------------------------------------------------------------------ the filter
TEST_CASE("only lines with a word are shown") {
    Doc d(kFruit);
    d.set_cursor({1, 0});
    CHECK(d.filter_lines(plain(U"apple")) == 3);
    CHECK(d.shown() == "apple 1|apple 4|apple 6");
    CHECK(d.cursor().row == 3);
    d.move_vertically(1);
    CHECK(d.cursor().row == 5);
    d.move_to_start();
    d.move_end();
    d.move_right();
    CHECK(d.cursor() == Position{3, 0});
    d.show_all();
    CHECK(d.filter_lines(plain(U"apple"), true) == 3);
    CHECK(d.shown() == "pear 2|pear 3|plum 5");
    d.show_all();
    CHECK(d.filter_lines(plain(U"melon")) == 0);
    CHECK_FALSE(d.buffer.filter.has_value());
}

TEST_CASE("commands leave hidden lines alone") {
    Doc d(kFruit);
    const Pattern p = plain(U"p");
    d.filter_lines(plain(U"apple"));
    CHECK(d.replace_all(p, {U"b", p, false}) == 6);
    d.select_all();
    d.change_case(LetterCase::upper);
    d.select_all();
    d.indent(1);
    d.clear_selection();
    d.set_cursor({3, 0});
    d.erase_line();
    d.show_all();
    CHECK(d.text() == "    ABBLE 1\npear 2\npear 3\nplum 5\n    ABBLE 6");
}

TEST_CASE("deleting a block does not touch the hidden lines in it") {
    Doc d(kFruit);
    d.filter_lines(plain(U"apple"));
    d.select({0, 5}, {5, 5});
    d.erase_right();
    CHECK(d.text() == "apple\npear 2\npear 3\nplum 5\n 6");
    CHECK(d.cursor() == Position{0, 5});
    d.undo();
    CHECK(d.text() == u8(kFruit));
}

TEST_CASE("lines are not joined over a hidden one") {
    Doc d(kFruit);
    d.filter_lines(plain(U"apple"));
    d.set_cursor({3, 0});
    d.backspace();
    CHECK(d.blocked());
    d.move_end();
    d.erase_right();
    CHECK(d.blocked());
    CHECK(d.text() == u8(kFruit));
}

TEST_CASE("deleting very many shown lines") {
    Text text;
    Text odd;
    for (int i = 0; i < 100'000; ++i) {
        text += i % 2 == 0 ? U"a\n" : U"b\n";
        odd += i % 2 == 0 ? U"" : U"b\n";
    }
    Doc d(text);
    d.filter_lines(plain(U"a"));
    d.select_all();
    d.erase_line();
    CHECK(std::ssize(d.buffer.filter->rows) == d.buffer.size());
    d.show_all();
    CHECK(d.buffer.text() == odd);
    d.undo();
    CHECK(d.buffer.text() == text);
}

// ------------------------------------------------------------------ folding
TEST_CASE("folding a section") {
    Doc d(kMarkdown);
    d.outline_style = outline::Style::markdown;
    d.set_cursor({4, 1});
    CHECK(d.toggle_fold() == FoldResult::folded);
    CHECK(d.cursor() == Position{2, 0});
    d.move_vertically(1);
    CHECK(u8(d.line()) == "## Two");
    d.move_vertically(-1);
    CHECK(d.toggle_fold() == FoldResult::unfolded);
    CHECK_FALSE(d.buffer.folds.has_value());
}

TEST_CASE("sections inside a folded one") {
    Doc d(kMarkdown);
    d.outline_style = outline::Style::markdown;
    CHECK(d.fold_all() == 5);
    CHECK(d.shown() == "# Title|# End");
    d.set_cursor({0, 0});
    d.toggle_fold();
    CHECK(d.shown() == "# Title|intro|## One|## Two|# End");
    d.set_cursor({8, 0});  // a jump into a folded section opens it
    d.reveal();
    CHECK(d.shown() == "# Title|intro|## One|## Two|c|### Deep|d|# End");
}

TEST_CASE("a folded section moves, copies and goes as one line") {
    Doc d(kMarkdown);
    d.outline_style = outline::Style::markdown;
    d.set_cursor({2, 0});
    d.toggle_fold();
    d.set_cursor({5, 0});
    d.toggle_fold();
    d.move_lines(-1);
    CHECK(d.shown() == "# Title|intro|## Two|## One|# End|e");
    d.move_lines(1);
    CHECK(d.text() == u8(kMarkdown));
    d.set_cursor({2, 0});
    d.duplicate();
    CHECK(d.shown() == "# Title|intro|## One|## One|## Two|# End|e");
    d.set_cursor({2, 0});
    d.erase_line();
    CHECK(d.text() == u8(kMarkdown));
    while (d.undo()) {
    }
    CHECK(d.text() == u8(kMarkdown));
}

// ------------------------------------------------------------------ deleted text
TEST_CASE("deleted text is kept") {
    Trash trash;
    Doc d(U"one\ntwo\nthree", {.trash = &trash});
    d.buffer.path = std::filesystem::path(u8"папка/имя.txt");
    d.set_cursor({1, 0});
    d.erase_line();
    d.select({0, 0}, {0, 2});
    d.erase_right();
    REQUIRE(trash.items().size() == 2);
    CHECK(u8(trash.items()[0].text.text()) == "on");
    CHECK(trash.items()[0].kind == Trash::Kind::block);
    CHECK(u8(trash.items()[1].text.text()) == "two");
    CHECK(trash.items()[1].where == "имя.txt:2");
}

TEST_CASE("the trash has limits") {
    Trash trash;
    trash.add(U"  \n ", Trash::Kind::lines, "a:1");
    CHECK(trash.items().empty());
    for (char32_t i = 0; i < 150; ++i) {
        trash.add(Text(1, U'a' + i), Trash::Kind::lines, "a:1");
    }
    trash.add(Text(1, U'a' + 149), Trash::Kind::lines, "a:2");
    CHECK(trash.items().size() == 100);
    CHECK(trash.items()[0].where == "a:2");
    trash.add(Text(4'000'000, U'x'), Trash::Kind::block, "a:1");
    trash.add(Text(4'000'000, U'y'), Trash::Kind::block, "a:1");
    CHECK(trash.items().size() == 1);
}

TEST_CASE("counting") {
    const auto counted = Doc(U"Раз, два!\n\nthree_3").statistics();
    CHECK(counted.lines == 3);
    CHECK(counted.words == 3);
    CHECK(counted.characters == 18);
}
