// Functions that get a text as it is in the file: search, calculator, colors, comparing, export.
#include "calc.h"
#include "cells.h"
#include "compare.h"
#include "exporting.h"
#include "fuzz.h"
#include "html_text.h"
#include "outline.h"
#include "pattern.h"
#include "spell.h"
#include "syntax.h"
#include "text_format.h"
#include "textutil.h"

using namespace ded;

namespace {

void search(FuzzedDataProvider& input) {
    const Text query = take_text(input, 60);
    const PatternOptions options{input.ConsumeBool(), input.ConsumeBool(), input.ConsumeBool()};
    const Text replacement = take_text(input, 30);
    const Text text = take_text(input, 300);
    try {
        const Pattern pattern(query, options);
        const Replacement change(replacement, pattern, options.regex);
        Index last = 0;
        for (const Pattern::Match& match : pattern.find_all(text)) {
            REQUIRE(match.begin >= last && match.begin <= match.end && match.end <= std::ssize(text));
            last = match.end;
            change.expand(text, match);
        }
    } catch (const Pattern::Error&) {  // NOLINT: a wrong expression
    }
}

void calculate(const Text& text) {
    try {
        calc::evaluate(text);
    } catch (const calc::Error&) {  // NOLINT
    }
    calc::evaluate_tail(text);
    const auto numbers = calc::numbers(text);
    if (!numbers.empty()) {
        calc::sum(numbers).to_text(true);
        calc::average(numbers).to_text(false);
    }
}

void look(FuzzedDataProvider& input) {
    static syntax::Highlighter highlighter;
    const auto language = static_cast<Language>(input.ConsumeIntegralInRange(0, kLanguageCount - 1));
    const int tab = input.ConsumeIntegralInRange(1, 16);
    const Index width = input.ConsumeIntegralInRange(1, 100);
    const Text line = take_text(input, 1000);
    Index end = 0;
    for (const syntax::Piece& piece : highlighter.highlight(line, language)) {
        REQUIRE(piece.begin >= end && piece.begin < piece.end && piece.end <= std::ssize(line));
        end = piece.end;
    }
    Index x = 0;
    for_each_cell(line, 0, 0, tab, true, [&](const CellPiece& piece) {
        REQUIRE(piece.x >= 0 && piece.width >= 0 && piece.index < std::ssize(line));
        x = std::max(x, piece.x + piece.width);
        return true;
    });
    REQUIRE(x == textutil::col_to_x(line, std::ssize(line), tab));
    const std::vector<Index> points = textutil::wrap_points(line, width, tab);
    REQUIRE(!points.empty() && points[0] == 0);
    for (size_t i = 1; i < points.size(); ++i) {
        REQUIRE(points[i] > points[i - 1] && points[i] <= std::ssize(line));
    }
    for (Index i = 0; i <= std::min<Index>(std::ssize(line), 100); ++i) {
        const auto word = textutil::word_bounds(line, i);
        REQUIRE(word.begin >= 0 && word.begin <= word.end && word.end <= std::ssize(line));
        REQUIRE(textutil::word_left(line, i) <= i && textutil::word_right(line, i) >= i);
    }
    spell::words_of(line);
    syntax::detect("name", line);
}

void compare(FuzzedDataProvider& input) {
    const std::vector<Text> left = textutil::split_lines(take_text(input, 500));
    const std::vector<Text> right = textutil::split_lines(take_text(input, 500));
    Index a = 0;
    Index b = 0;
    for (const ComparedRow& row : compare_texts(left, right).rows) {  // every line once and in its order
        REQUIRE(row.left < 0 || row.left == a++);
        REQUIRE(row.right < 0 || row.right == b++);
        if (row.kind == Difference::same) {
            REQUIRE(left[static_cast<size_t>(row.left)] == right[static_cast<size_t>(row.right)]);
        } else if (row.kind == Difference::changed) {
            compare_lines(left[static_cast<size_t>(row.left)], right[static_cast<size_t>(row.right)]);
        }
    }
    REQUIRE(a == std::ssize(left) && b == std::ssize(right));
}

void write(const Text& text) {
    const Bytes html = exporting::to_html(text, U"name");
    REQUIRE(unicode::is_utf8(html));
    exporting::to_rtf(text);
    exporting::to_docx(text);
    REQUIRE(html::unescape(html::escape(text)) == text || text.find(U'\0') != Text::npos ||
            text.find(U'\r') != Text::npos);
    html::unescape(text);
    const std::vector<Text> lines = textutil::split_lines(text);
    for (const auto style : {outline::Style::prose, outline::Style::markdown, outline::Style::code}) {
        const auto sections = outline::sections(lines, style, 4);
        for (const outline::Section& section : sections) {
            REQUIRE(section.heading >= 0 && section.heading < section.last &&
                    section.last < std::ssize(lines));
        }
        REQUIRE(outline::fold_rows(sections, std::ssize(lines)).size() == lines.size());
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    FuzzedDataProvider input(bytes, size);
    switch (input.ConsumeIntegralInRange(0, 4)) {
        case 0:
            search(input);
            break;
        case 1:
            calculate(text_from(input.ConsumeRemainingBytesAsString()));
            break;
        case 2:
            look(input);
            break;
        case 3:
            compare(input);
            break;
        default:
            write(text_from(input.ConsumeRemainingBytesAsString()));
            break;
    }
    return 0;
}
