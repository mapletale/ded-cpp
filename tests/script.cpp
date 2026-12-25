// Text goes in both directions as arrays of code points: JSON has no place for lone surrogates.
#include "script.h"

#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "autocorrect.h"
#include "books.h"
#include "calc.h"
#include "cells.h"
#include "compare.h"
#include "document.h"
#include "exporting.h"
#include "hex_view.h"
#include "page_layout.h"
#include "paths.h"
#include "spell.h"
#include "syntax.h"
#include "themes.h"
#include "unicode.h"

using namespace ded;
using Json = nlohmann::json;

namespace {

Text text_of(const Json& json) {
    Text out;
    for (const Json& ch : json) {
        out += static_cast<char32_t>(ch.get<uint32_t>());
    }
    return out;
}

Json json_of(TextView text) {
    Json out = Json::array();
    for (const char32_t ch : text) {
        out.push_back(static_cast<uint32_t>(ch));
    }
    return out;
}

Json json_of(Position at) {
    return {at.row, at.col};
}

Json state_of(const Document& d, const Trash& trash) {
    Json out;
    out["text"] = json_of(d.buffer.text());
    out["cursor"] = json_of(d.cursor());
    out["virtual_x"] = d.virtual_x();
    out["anchor"] = d.anchor() ? json_of(*d.anchor()) : Json();
    out["column"] = d.is_column_selection();
    out["selected"] = json_of(d.selection_text());
    if (d.has_selection()) {
        const auto size = d.selection_size();
        out["size"] = {size.lines, size.characters};
    } else {
        out["size"] = nullptr;
    }
    out["marks"] = d.buffer.marks;
    Json spots = Json::array();
    for (const Position& spot : d.buffer.spots) {
        spots.push_back(json_of(spot));
    }
    out["spots"] = spots;
    out["filter"] = d.buffer.filter ? Json(d.buffer.filter->rows) : Json();
    out["folds"] = d.buffer.folds ? Json(d.buffer.folds->rows) : Json();
    out["modified"] = d.buffer.modified();
    out["blocked"] = d.blocked();
    out["overwrite"] = d.overwrite;
    out["trash"] = Json::array();
    for (const Trash::Item& item : trash.items()) {
        out["trash"].push_back({json_of(item.text.text()), static_cast<int>(item.kind), item.where});
    }
    const auto statistics = d.statistics();
    out["statistics"] = {statistics.lines, statistics.words, statistics.characters};
    out["word"] = json_of(d.word_at_cursor());
    return out;
}

Pattern pattern_of(const Json& a) {
    return {
        text_of(a.at(0)),
        {.match_case = a.at(1).get<bool>(), .whole_word = a.at(2).get<bool>(), .regex = a.at(3).get<bool>()}};
}

using Command = std::function<Json(Document&, const Json& arguments)>;

template <typename Function>
Command simple(Function function) {
    return [function](Document& d, const Json&) {
        std::invoke(function, d);
        return Json();
    };
}

const std::map<std::string, Command>& commands() {
    using D = Document;
    static const std::map<std::string, Command> all = {
        {"move_left", simple(&D::move_left)},
        {"move_right", simple(&D::move_right)},
        {"move_home", simple(&D::move_home)},
        {"move_end", simple(&D::move_end)},
        {"move_word_left", simple(&D::move_word_left)},
        {"move_word_right", simple(&D::move_word_right)},
        {"move_to_start", simple(&D::move_to_start)},
        {"move_to_end", simple(&D::move_to_end)},
        {"clear_selection", simple(&D::clear_selection)},
        {"select_all", simple(&D::select_all)},
        {"select_word", simple(&D::select_word)},
        {"select_line", simple(&D::select_line)},
        {"erase_selection", simple([](D& d) { d.erase_selection(); })},
        {"newline", simple(&D::newline)},
        {"tab", simple(&D::tab)},
        {"backspace", simple(&D::backspace)},
        {"erase_right", simple(&D::erase_right)},
        {"erase_word_left", simple(&D::erase_word_left)},
        {"erase_word_right", simple(&D::erase_word_right)},
        {"erase_to_line_end", simple(&D::erase_to_line_end)},
        {"duplicate", simple(&D::duplicate)},
        {"show_all", simple(&D::show_all)},
        {"unfold_all", simple(&D::unfold_all)},
        {"reveal", simple(&D::reveal)},
        {"match_bracket", [](D& d, const Json&) { return Json(d.match_bracket()); }},
        {"set_cursor", [](D& d, const Json& a) { return d.set_cursor({a[0], a[1]}), Json(); }},
        {"move_vertically", [](D& d, const Json& a) { return d.move_vertically(a[0]), Json(); }},
        {"move_virtually", [](D& d, const Json& a) { return d.move_virtually(a[0]), Json(); }},
        {"move_paragraph", [](D& d, const Json& a) { return d.move_paragraph(a[0]), Json(); }},
        {"go_to_line", [](D& d, const Json& a) { return d.go_to_line(a[0]), Json(); }},
        {"start_selection", [](D& d, const Json& a) { return d.start_selection(a[0]), Json(); }},
        {"type", [](D& d, const Json& a) { return d.type(text_of(a[0])[0]), Json(); }},
        // With AutoCorrect, for the language of the menu
        {"write",
         [](D& d, const Json& a) {
             AutoCorrect correct;
             correct.load();
             correct.language = a[1].get<std::string>();
             const char32_t ch = text_of(a[0])[0];
             if (ch == U'\n') {
                 correct.fix_word(d, d.cursor().col);
                 d.newline();
                 return Json();
             }
             const char32_t typed = correct.capitalize(d, ch);
             d.type(typed);
             correct.after_type(d, typed);
             return Json();
         }},
        {"insert_text", [](D& d, const Json& a) { return d.insert_text(text_of(a[0])), Json(); }},
        {"paste_column", [](D& d, const Json& a) { return d.paste_column(text_of(a[0])), Json(); }},
        {"erase_line", [](D& d, const Json&) { return json_of(d.erase_line()); }},
        {"move_lines", [](D& d, const Json& a) { return d.move_lines(a[0]), Json(); }},
        {"indent", [](D& d, const Json& a) { return d.indent(a[0]), Json(); }},
        {"strip_trailing", [](D& d, const Json&) { return Json(d.strip_trailing()); }},
        {"sort_lines", [](D& d, const Json& a) { return d.sort_lines(a[0]), Json(); }},
        {"change_case",
         [](D& d, const Json& a) { return d.change_case(static_cast<LetterCase>(a[0].get<int>())), Json(); }},
        {"plain_letters", [](D& d, const Json&) { return Json(d.plain_letters()); }},
        {"set_text", [](D& d, const Json& a) { return d.set_text(text_of(a[0])), Json(); }},
        {"format_paragraph", [](D& d, const Json& a) { return d.format_paragraph(a[0]), Json(); }},
        {"format_all", [](D& d, const Json& a) { return d.format_all(a[0]), Json(); }},
        {"align",
         [](D& d, const Json& a) { return d.align(static_cast<Alignment>(a[0].get<int>())), Json(); }},
        {"find",
         [](D& d, const Json& a) { return Json(static_cast<int>(d.find(pattern_of(a[0]), a[1], a[2]))); }},
        {"replace_current",
         [](D& d, const Json& a) {
             const Pattern pattern = pattern_of(a[0]);
             return Json(d.replace_current(pattern, {text_of(a[1]), pattern, a[0][3]}));
         }},
        {"replace_all",
         [](D& d, const Json& a) {
             const Pattern pattern = pattern_of(a[0]);
             return Json(d.replace_all(pattern, {text_of(a[1]), pattern, a[0][3]}, a[2]));
         }},
        {"draw",
         [](D& d, const Json& a) {
             d.draw(static_cast<boxdraw::Direction>(a[0].get<int>()),
                    a[1].is_null() ? std::nullopt : std::optional<int>(a[1].get<int>()));
             return Json();
         }},
        {"draw_box", [](D& d, const Json& a) { return Json(d.draw_box(a[0])); }},
        {"undo", [](D& d, const Json&) { return Json(d.undo()); }},
        {"redo", [](D& d, const Json&) { return Json(d.redo()); }},
        {"filter_lines", [](D& d, const Json& a) { return Json(d.filter_lines(pattern_of(a[0]), a[1])); }},
        {"toggle_fold", [](D& d, const Json&) { return Json(static_cast<int>(d.toggle_fold())); }},
        {"fold_all", [](D& d, const Json&) { return Json(d.fold_all()); }},
        {"overwrite", [](D& d, const Json&) { return d.overwrite = !d.overwrite, Json(); }},
        {"bookmark",
         [](D& d, const Json&) {
             Marks& marks = d.buffer.marks;
             const auto at = std::lower_bound(marks.begin(), marks.end(), d.cursor().row);
             if (at == marks.end() || *at != d.cursor().row) {
                 marks.insert(at, d.cursor().row);
             }
             return Json();
         }},
    };
    return all;
}

Json json_of(const std::vector<textutil::Range>& ranges) {
    Json out = Json::array();
    for (const auto& [begin, end] : ranges) {
        out.push_back({begin, end});
    }
    return out;
}

std::vector<Text> lines_of(const Json& json) {
    std::vector<Text> out;
    for (const Json& line : json) {
        out.push_back(text_of(line));
    }
    return out;
}

Json evaluated(const Text& expression) {
    try {
        return json_of(calc::evaluate(expression));
    } catch (const calc::Error&) {
        return {};
    }
}

Json summed(const Text& text, bool comma) {
    const auto numbers = calc::numbers(text);
    if (numbers.empty()) {
        return {};
    }
    Json out = Json::array(
        {json_of(calc::sum(numbers).to_text(comma)), json_of(calc::average(numbers).to_text(comma))});
    for (const calc::Decimal& number : numbers) {
        out.push_back(json_of(number.to_text(comma)));
    }
    return out;
}

Json highlighted(const Text& line, Language language) {
    static syntax::Highlighter highlighter;
    Json out = Json::array();
    for (const syntax::Piece& piece : highlighter.highlight(line, language)) {
        out.push_back({piece.begin, piece.end, static_cast<int>(piece.kind)});
    }
    return out;
}

Json compared(const std::vector<Text>& left, const std::vector<Text>& right) {
    const Comparison comparison = compare_texts(left, right);
    Json rows = Json::array();
    for (const ComparedRow& row : comparison.rows) {
        rows.push_back({static_cast<int>(row.kind), row.left, row.right});
    }
    return {rows, comparison.starts};
}

// For every word: is it correct?
Json bytes_of(ByteView data) {
    Json out = Json::array();
    for (const char byte : data) {
        out.push_back(static_cast<unsigned char>(byte));
    }
    return out;
}

// Lines [text, style, chapter, block, new page, column] and pages of a book given as read_book() does
Json paged(const Json& source, Index width, Index height, bool justify) {
    books::Book book{text_of(source.at(0)), text_of(source.at(1)), {}};
    for (const Json& chapter : source.at(2)) {
        books::Chapter& added = book.chapters.emplace_back(text_of(chapter.at(0)));
        for (const Json& block : chapter.at(1)) {
            added.blocks.push_back(
                {static_cast<books::Block::Kind>(block.at(0).get<int>()), text_of(block.at(1))});
        }
    }
    const std::vector<books::Line> lines = books::lay_out(book, width, justify);
    Json shown = Json::array();
    for (const books::Line& line : lines) {
        shown.push_back({json_of(line.text), static_cast<int>(line.style), line.chapter, line.block,
                         line.new_page, line.col});
    }
    Json pages = Json::array();
    for (const textutil::Range& page : books::paginate(lines, height)) {
        pages.push_back({page.begin, page.end});
    }
    return {shown, pages};
}

// [title, author, [[chapter, [[kind, text]...]]...]], or an error message
Json read_book(const Text& name, const Json& bytes) {
    Bytes data;
    for (const Json& byte : bytes) {
        data += static_cast<char>(byte.get<int>());
    }
    try {
        const books::Book book = books::read(paths::from_text(name), data);
        Json chapters = Json::array();
        for (const books::Chapter& chapter : book.chapters) {
            Json blocks = Json::array();
            for (const books::Block& block : chapter.blocks) {
                blocks.push_back({static_cast<int>(block.kind), json_of(block.text)});
            }
            chapters.push_back({json_of(chapter.title), blocks});
        }
        return {json_of(book.title), json_of(book.author), chapters};
    } catch (const books::Error& error) {
        return error.what();
    }
}

Json spelled(const Json& words, const std::string& language) {
    Speller speller({language}, "");
    speller.wait();
    Json out = Json::array();
    for (const Json& word : words) {
        out.push_back(speller.is_correct(text_of(word)));
    }
    return out;
}

Json ranges(const std::vector<Text>& lines, outline::Style style, int tab_width) {
    Json out = Json::array();
    for (const auto& section : outline::sections(lines, style, tab_width)) {
        out.push_back({section.heading, section.last});
    }
    return out;
}

}  // namespace

Bytes run_script(ByteView json) {
    const Json script = Json::parse(json);
    Trash trash;
    const Json& s = script.at("settings");
    const auto settings = std::make_shared<EditSettings>(EditSettings{.tab_width = s.at("tab_width"),
                                                                      .expand_tabs = s.at("expand_tabs"),
                                                                      .auto_indent = s.at("auto_indent"),
                                                                      .right_margin = s.at("right_margin"),
                                                                      .auto_wrap = s.at("auto_wrap"),
                                                                      .trash = &trash});
    Document d(settings);
    Buffer::Clock::time_point now;
    d.buffer.now = [&] { return now; };
    d.buffer.reset(textutil::split_lines(text_of(script.at("text"))));
    d.outline_style = static_cast<outline::Style>(script.at("style").get<int>());
    Json out = Json::array({state_of(d, trash)});
    for (const Json& step : script.at("steps")) {
        now += std::chrono::milliseconds(step.at(0).get<int>());
        const Json result = commands().at(step.at(1))(d, step.at(2));
        out.push_back(state_of(d, trash));
        out.back()["result"] = result;
    }
    return out.dump();
}

Bytes run_functions(ByteView json) {
    Json out = Json::array();
    for (const Json& call : Json::parse(json)) {
        const std::string name = call.at(0);
        const Json& a = call.at(1);
        const auto numbers = [](const auto& values) { return Json(values); };
        if (name == "widths") {
            Json widths = Json::array();
            for (uint32_t ch = a.at(0); ch < a.at(1).get<uint32_t>(); ++ch) {
                widths.push_back(unicode::width(ch));
            }
            out.push_back(widths);
        } else if (name == "kinds") {
            Json kinds = Json::array();
            for (uint32_t ch = a.at(0); ch < a.at(1).get<uint32_t>(); ++ch) {
                kinds.push_back((unicode::is_letter(ch) ? 1 : 0) | (unicode::is_digit(ch) ? 2 : 0) |
                                (unicode::is_space(ch) ? 4 : 0) | (unicode::is_upper(ch) ? 8 : 0) |
                                (unicode::is_lower(ch) ? 16 : 0) | (unicode::is_word(ch) ? 32 : 0));
            }
            out.push_back(kinds);
        } else if (name == "cases") {
            Json cases = Json::array();
            for (uint32_t ch = a.at(0); ch < a.at(1).get<uint32_t>(); ++ch) {
                const char32_t one = ch;
                const TextView text(&one, 1);
                cases.push_back({json_of(unicode::upper(text)), json_of(unicode::lower(text)),
                                 json_of(unicode::fold_case(text)),
                                 static_cast<uint32_t>(unicode::plain(ch))});
            }
            out.push_back(cases);
        } else if (name == "case") {
            const Text text = text_of(a.at(0));
            out.push_back({json_of(change_case(text, LetterCase::upper)),
                           json_of(change_case(text, LetterCase::lower)),
                           json_of(change_case(text, LetterCase::title)),
                           json_of(change_case(text, LetterCase::sentence)),
                           json_of(change_case(text, LetterCase::swap))});
        } else if (name == "columns") {
            const Text text = text_of(a.at(0));
            const int tab_width = a.at(1);
            std::vector<Index> x;
            std::vector<Index> col;
            for (Index i = 0; i <= std::ssize(text); ++i) {
                x.push_back(textutil::col_to_x(text, i, tab_width));
            }
            for (Index i = 0; i <= x.back() + 2; ++i) {
                col.push_back(textutil::x_to_col(text, i, tab_width));
            }
            out.push_back({x, col});
        } else if (name == "cells") {
            Json cells = Json::array();
            for_each_cell(text_of(a.at(0)), 0, 0, a.at(1), a.at(2), [&](const CellPiece& piece) {
                cells.push_back(
                    {piece.index, piece.x, piece.width, json_of(piece.text), static_cast<int>(piece.look)});
                return true;
            });
            out.push_back(cells);
        } else if (name == "theme") {
            Palette palette;
            palette.apply(a.at(0).get<std::string>(), static_cast<ColorDepth>(a.at(1).get<int>()), a.at(2));
            const auto style = [](const Style& s) {
                return Json{s.foreground, s.background, s.bold, s.underline, s.reverse};
            };
            Json styles = Json::array();
            for (int i = 0; i < static_cast<int>(Role::count); ++i) {
                styles.push_back(style(palette[static_cast<Role>(i)]));
            }
            for (int i = 0; i < static_cast<int>(Syntax::count); ++i) {
                styles.push_back(style(palette.syntax(static_cast<Syntax>(i), false)));
                styles.push_back(style(palette.syntax(static_cast<Syntax>(i), true)));
            }
            const auto& b = palette.border();
            out.push_back({styles,
                           json_of(Text{b.top_left, b.top_right, b.bottom_left, b.bottom_right, b.horizontal,
                                        b.vertical, b.tee_left, b.tee_right}),
                           palette.tiles(), palette.name()});
        } else if (name == "wrap_points") {
            out.push_back(numbers(textutil::wrap_points(text_of(a.at(0)), a.at(1), a.at(2))));
        } else if (name == "words") {
            const Text text = text_of(a.at(0));
            Json words = Json::array();
            for (Index i = 0; i <= std::ssize(text); ++i) {
                const auto word = textutil::word_bounds(text, i);
                words.push_back(
                    {textutil::word_left(text, i), textutil::word_right(text, i), word.begin, word.end});
            }
            out.push_back(words);
        } else if (name == "find") {
            Json found = Json::array();
            for (const auto& match : pattern_of(a.at(0)).find_all(text_of(a.at(1)))) {
                found.push_back({match.begin, match.end});
            }
            out.push_back(found);
        } else if (name == "sections") {
            out.push_back(ranges(textutil::split_lines(text_of(a.at(0))),
                                 static_cast<outline::Style>(a.at(1).get<int>()), a.at(2)));
        } else if (name == "evaluate") {
            out.push_back(evaluated(text_of(a.at(0))));
        } else if (name == "evaluate_tail") {
            const auto found = calc::evaluate_tail(text_of(a.at(0)));
            out.push_back(found ? Json{json_of(found->expression), json_of(found->answer)} : Json());
        } else if (name == "numbers") {
            out.push_back(summed(text_of(a.at(0)), a.at(1)));
        } else if (name == "highlight") {
            out.push_back(highlighted(text_of(a.at(0)), static_cast<Language>(a.at(1).get<int>())));
        } else if (name == "detect") {
            const auto file = paths::from_text(text_of(a.at(0)));
            const auto language = syntax::detect(file, text_of(a.at(1)));
            out.push_back({language ? static_cast<int>(*language) : -1, syntax::is_prose(file)});
        } else if (name == "compare") {
            out.push_back(compared(lines_of(a.at(0)), lines_of(a.at(1))));
        } else if (name == "compare_lines") {
            const auto parts = compare_lines(text_of(a.at(0)), text_of(a.at(1)));
            out.push_back({json_of(parts.left), json_of(parts.right)});
        } else if (name == "parse_bytes") {
            Json bytes = Json::array();
            for (const char byte : hex::parse_bytes(text_of(a.at(0)))) {
                bytes.push_back(static_cast<unsigned char>(byte));
            }
            out.push_back(bytes);
        } else if (name == "parse_offset") {
            const auto offset = hex::parse_offset(text_of(a.at(0)), a.at(1));
            out.push_back(offset ? Json(*offset) : Json());
        } else if (name == "spelling_words") {
            out.push_back(json_of(spell::words_of(text_of(a.at(0)))));
        } else if (name == "book") {
            out.push_back(read_book(text_of(a.at(0)), a.at(1)));
        } else if (name == "pages") {
            out.push_back(paged(a.at(0), a.at(1), a.at(2), a.at(3)));
        } else if (name == "export") {
            const Text text = text_of(a.at(0));
            out.push_back({bytes_of(exporting::to_html(text, U"<\"name'>")),
                           bytes_of(exporting::to_rtf(text)), bytes_of(exporting::to_docx(text))});
        } else if (name == "spell") {
            out.push_back(spelled(a.at(0), a.at(1)));
        } else {
            throw std::invalid_argument("unknown function " + name);
        }
    }
    return out.dump();
}
