// Random editing. Whatever is done, undo brings back every state of the text, and redo too.
#include <algorithm>

#include "document.h"
#include "fuzz.h"

using namespace ded;

namespace {

void check(const Document& d) {
    const Buffer& b = d.buffer;
    REQUIRE(b.size() >= 1);
    REQUIRE(d.cursor().row >= 0 && d.cursor().row < b.size());
    REQUIRE(d.cursor().col >= 0 && d.cursor().col <= b.length(d.cursor().row));
    if (const auto anchor = d.anchor()) {
        REQUIRE(anchor->row >= 0 && anchor->row < b.size());
        REQUIRE(anchor->col >= 0 && anchor->col <= b.length(anchor->row));
    }
    for (const Text& line : b.lines()) {
        REQUIRE(line.find(U'\n') == Text::npos);
    }
    REQUIRE(!b.filter || std::ssize(b.filter->rows) == b.size());
    REQUIRE(!b.folds || std::ssize(b.folds->rows) == b.size());
    REQUIRE(std::is_sorted(b.marks.begin(), b.marks.end()));
    REQUIRE(b.marks.empty() || (b.marks.front() >= 0 && b.marks.back() < b.size()));
    d.selection_text();
    if (d.has_selection()) {
        d.selection_size();
        d.selected_spans();
    }
    d.word_at_cursor();
    d.virtual_x();
}

Pattern take_pattern(FuzzedDataProvider& input) {
    static constexpr TextView kPatterns[] = {U"a",    U"",     U".",  U"$",       U"^",
                                             U"\\s+", U"\\w*", U"x*", U"(a)|(b)", U"\\b"};
    return {
        input.PickValueInArray(kPatterns),
        {.match_case = input.ConsumeBool(), .whole_word = input.ConsumeBool(), .regex = input.ConsumeBool()}};
}

void act(Document& d, FuzzedDataProvider& input) {
    const auto number = [&](int from, int to) { return input.ConsumeIntegralInRange(from, to); };
    const auto flag = [&] { return input.ConsumeBool(); };
    // These are not offered while lines are hidden by the filter
    const bool all_lines = !d.buffer.filter;
    switch (number(0, 58)) {
        case 0:
            d.set_cursor({number(-1, 40), number(-1, 80)});
            break;
        case 1:
            d.move_left();
            break;
        case 2:
            d.move_right();
            break;
        case 3:
            d.move_vertically(number(-5, 5));
            break;
        case 4:
            d.move_home();
            break;
        case 5:
            d.move_end();
            break;
        case 6:
            d.move_word_left();
            break;
        case 7:
            d.move_word_right();
            break;
        case 8:
            d.move_to_start();
            break;
        case 9:
            d.move_to_end();
            break;
        case 10:
            d.move_paragraph(flag() ? 1 : -1);
            break;
        case 11:
            d.go_to_line(number(-1, 50));
            break;
        case 12:
            d.match_bracket();
            break;
        case 13:
            d.move_virtually(number(-9, 20));
            break;
        case 14:
            d.clear_selection();
            break;
        case 15:
            d.start_selection(flag());
            break;
        case 16:
            d.select_all();
            break;
        case 17:
            d.select_word();
            break;
        case 18:
            d.select_line();
            break;
        case 19:
            d.type(text_from("\xFF" + std::string(1, input.ConsumeIntegral<char>()))[0]);
            break;
        case 20:
            d.type(static_cast<char32_t>(number(32, 126)));
            break;
        case 21:
            d.insert_text(take_text(input, 60));
            break;
        case 22:
            d.paste_column(take_text(input, 60));
            break;
        case 23:
            d.newline();
            break;
        case 24:
            d.tab();
            break;
        case 25:
            d.backspace();
            break;
        case 26:
            d.erase_right();
            break;
        case 27:
            d.erase_word_left();
            break;
        case 28:
            d.erase_word_right();
            break;
        case 29:
            d.erase_to_line_end();
            break;
        case 30:
            d.erase_selection();
            break;
        case 31:
            d.erase_line();
            break;
        case 32:
            d.duplicate();
            break;
        case 33:
            if (all_lines) {
                d.move_lines(flag() ? 1 : -1);
            }
            break;
        case 34:
            d.indent(flag() ? 1 : -1);
            break;
        case 35:
            d.strip_trailing();
            break;
        case 36:
            if (all_lines) {
                d.sort_lines(flag());
            }
            break;
        case 37:
            d.change_case(static_cast<LetterCase>(number(0, 4)));
            break;
        case 38:
            d.plain_letters();
            break;
        case 39:
            d.set_text(take_text(input, 200));
            break;
        case 40:
            if (all_lines) {
                d.format_paragraph(flag());
            }
            break;
        case 41:
            if (all_lines) {
                d.format_all(flag());
            }
            break;
        case 42:
            d.align(static_cast<Alignment>(number(0, 3)));
            break;
        case 43:
            d.find(take_pattern(input), flag(), flag());
            break;
        case 44: {
            const Pattern pattern = take_pattern(input);
            d.replace_current(pattern, {U"b\\n", pattern, flag()});
            break;
        }
        case 45: {
            const Pattern pattern = take_pattern(input);
            d.replace_all(pattern, {flag() ? U"" : U"b\\n", pattern, flag()}, flag());
            break;
        }
        case 46:
            if (all_lines) {
                d.draw(static_cast<boxdraw::Direction>(number(0, 3)), number(0, 2));
            }
            break;
        case 47:
            if (all_lines) {
                d.draw_box(number(1, 2));
            }
            break;
        case 48:
            d.undo();
            break;
        case 49:
            d.redo();
            break;
        case 50:
            if (!d.buffer.folds) {
                d.filter_lines(take_pattern(input), flag());
            }
            break;
        case 51:
            d.show_all();
            break;
        case 52:
            if (all_lines) {
                d.toggle_fold();
            }
            break;
        case 53:
            if (all_lines) {
                d.fold_all();
            }
            break;
        case 54:
            d.unfold_all();
            break;
        case 55:
            d.overwrite = !d.overwrite;
            break;
        case 56:
            d.insert_lines(U"one\ntwo\n");
            break;
        case 57:
            if (!std::binary_search(d.buffer.marks.begin(), d.buffer.marks.end(), d.cursor().row)) {
                d.buffer.marks.push_back(d.cursor().row);
                std::sort(d.buffer.marks.begin(), d.buffer.marks.end());
            }
            break;
        default:
            d.outline_style = static_cast<outline::Style>(number(0, 2));
            break;
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    FuzzedDataProvider input(bytes, size);
    Trash trash;
    const auto settings = std::make_shared<EditSettings>();
    settings->tab_width = input.ConsumeIntegralInRange(1, 8);
    settings->expand_tabs = input.ConsumeBool();
    settings->auto_indent = input.ConsumeBool();
    settings->auto_wrap = input.ConsumeBool();
    settings->right_margin = input.ConsumeIntegralInRange(10, 40);
    settings->trash = &trash;
    Document d(settings);
    Buffer::Clock::time_point now;
    d.buffer.now = [&] { return now; };
    const Text start = take_text(input, 400);
    d.buffer.reset(textutil::split_lines(start));
    for (int steps = 0; input.remaining_bytes() > 0 && steps < 300; ++steps) {
        now += std::chrono::milliseconds(input.ConsumeBool() ? 100 : 4000);
        const uint64_t state = d.buffer.state_id();
        const uint64_t edits = d.buffer.edit_count();
        const Text before = d.buffer.text();
        act(d, input);
        d.reveal();
        check(d);
        // Otherwise a recovery copy would not be written, or closing would not ask
        REQUIRE(d.buffer.text() == before || d.buffer.state_id() != state || d.buffer.edit_count() != edits);
        if (d.buffer.size() > 3000 || d.buffer.text().size() > 100000) {
            break;
        }
    }
    const Text end = d.buffer.text();
    std::vector<Text> states{end};
    while (d.undo()) {
        check(d);
        states.push_back(d.buffer.text());
    }
    REQUIRE(states.back() == textutil::join(textutil::split_lines(start), U"\n"));
    states.pop_back();
    for (; !states.empty(); states.pop_back()) {
        REQUIRE(d.redo());
        check(d);
        REQUIRE(d.buffer.text() == states.back());
    }
    return 0;
}
