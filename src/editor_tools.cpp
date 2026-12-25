// Colors of programs, spelling, AutoCorrect, sums, the calculator, hex view and comparing texts.
#include <algorithm>
#include <iterator>

#include "calc.h"
#include "calc_window.h"
#include "cells.h"
#include "compare.h"
#include "editor.h"
#include "hex_view.h"
#include "i18n.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

using std::filesystem::path;

struct SpellingLanguage {
    const char* id;  // in config.json
    const char* name;
};
constexpr SpellingLanguage kSpellingLanguages[] = {{"en", "English"}, {"ru", "Русский"}, {"fr", "Français"}};

Text on_or_off(bool on) {
    return say(on ? N_("on") : N_("off"));
}

Text error_text(const std::system_error& error) {
    return unicode::from_utf8(error.code().message());
}

// "2+2" and its answer in one line
Text equation(TextView expression, const Text& answer) {
    Text out;
    for (const Text& word : textutil::split_words(expression)) {
        out += (out.empty() ? U"" : U" ") + word;
    }
    return out + U" = " + answer;
}

}  // namespace

// ------------------------------------------------------------ colors of programs
void Editor::set_language_of(OpenText& text, std::optional<Language> language) {
    text.language = language;
    text.doc.outline_style = !language                        ? outline::Style::prose
                             : language == Language::markdown ? outline::Style::markdown
                                                              : outline::Style::code;
}

void Editor::cmd_toggle_syntax() {
    toggle(&Config::syntax);
}

void Editor::cmd_syntax_lang() {
    Ui::List list{say("Syntax"), {say("Plain text")}};
    for (int i = 0; i < kLanguageCount; ++i) {
        list.items.push_back(unicode::from_utf8(syntax::name_of(static_cast<Language>(i))));
    }
    OpenText& text = current();
    list.selected = text.language ? static_cast<Index>(*text.language) + 1 : 0;
    if (const auto i = ui_.choose(list)) {
        set_language_of(text, *i > 0 ? std::optional(static_cast<Language>(*i - 1)) : std::nullopt);
        text.prose = !text.language;
    }
}

// ------------------------------------------------------------ spelling
Speller& Editor::speller() {
    if (!speller_) {
        std::vector<std::string> languages;
        for (const std::string& id : config_.spell_languages) {
            if (std::any_of(std::begin(kSpellingLanguages), std::end(kSpellingLanguages),
                            [&](const SpellingLanguage& language) { return language.id == id; })) {
                languages.push_back(id);
            }
        }
        if (languages.empty()) {
            languages.emplace_back("en");
        }
        speller_ = std::make_unique<Speller>(languages, config::file("dictionary.txt"));
    }
    return *speller_;
}

void Editor::cmd_toggle_spell() {
    toggle(&Config::spell_check);
    if (config_.spell_check) {
        speller();
    }
    message(say("Spell check as you type: %s", on_or_off(config_.spell_check)));
}

void Editor::cmd_spell_languages() {
    const auto& chosen = config_.spell_languages;
    std::vector<Field> fields;
    for (const SpellingLanguage& language : kSpellingLanguages) {
        fields.push_back({Field::Kind::check,
                          language.id,
                          U"&" + unicode::from_utf8(language.name),
                          {},
                          std::find(chosen.begin(), chosen.end(), language.id) != chosen.end()});
    }
    if (!ui_.fill_in({say("Spelling languages"), 40}, fields)) {
        return;
    }
    std::vector<std::string> languages;
    Text names;
    for (const SpellingLanguage& language : kSpellingLanguages) {
        if (field(fields, language.id).checked) {
            languages.emplace_back(language.id);
            names += (names.empty() ? U"" : U", ") + unicode::from_utf8(language.name);
        }
    }
    if (languages.empty()) {
        message(say("No language chosen, nothing changed"), true);
        return;
    }
    config_.spell_languages = languages;
    config_.save();
    message(say("Spelling languages") + U": " + names);
    speller_.reset();
    speller();
}

// From the cursor to the end, with suggestions for each mistake
void Editor::cmd_spell_check() {
    Speller& spelling = speller();
    if (!spelling.is_ready()) {
        busy(say("Loading dictionaries..."));
        spelling.wait();
    }
    if (!spelling.has_dictionaries()) {
        ui_.message(say("Spelling"), say("No dictionaries could be loaded."), true);
        return;
    }
    Document& d = doc();
    Position at = d.has_selection() ? d.selection_range().second : d.cursor();
    while (at.row < d.buffer.size()) {
        std::vector<textutil::Range> mistakes;
        if (!d.buffer.filter || d.buffer.filter->rows[static_cast<size_t>(at.row)] == 0) {
            mistakes = spelling.mistakes(d.buffer.line(at.row));
        }
        const auto mistake =
            std::find_if(mistakes.begin(), mistakes.end(),
                         [&](const textutil::Range& range) { return range.begin >= at.col; });
        if (mistake == mistakes.end()) {
            at = {at.row + 1, 0};
            continue;
        }
        const Position begin{at.row, mistake->begin};
        const Position end{at.row, mistake->end};
        const Text word = d.buffer.line(at.row).substr(static_cast<size_t>(begin.col),
                                                       static_cast<size_t>(end.col - begin.col));
        d.select(begin, end);
        follow_ = true;
        busy(say("Looking for suggestions..."));
        const auto replace = [&](const Text& with) {
            d.in_one_step([&] { d.replace_range(begin, end, with); });
            at.col = begin.col + std::ssize(with);
        };

        Ui::List list{say("Not in dictionary: %s", word), spelling.suggest(word)};
        const Index suggestions = std::ssize(list.items);
        if (suggestions > 0) {
            list.items.emplace_back();
        }
        enum Action : Index { skip, ignore, add, edit, stop };
        for (const char* action :
             {N_("Skip"), N_("Ignore all"), N_("Add to dictionary"), N_("Edit by hand"), N_("Stop")}) {
            list.items.push_back(say(action));
        }
        message_.reset();
        const auto choice = ui_.choose(list);
        if (!choice) {
            return;
        }
        const Index action = *choice - (suggestions > 0 ? suggestions + 1 : 0);
        if (action == stop) {
            return;
        }
        if (*choice < suggestions) {
            replace(list.items[static_cast<size_t>(*choice)]);
            d.clear_selection();
            d.set_cursor(at);
            continue;
        }
        at.col = end.col;
        if (action == ignore) {
            spelling.ignore(word);
        } else if (action == add) {
            spelling.add(word);
        } else if (action == edit) {
            if (const auto typed = ui_.prompt(say("Spelling"), say("Replace with:"), word);
                typed && !typed->empty()) {
                replace(*typed);
            }
            d.clear_selection();
            d.set_cursor(at);
        }
    }
    d.clear_selection();
    message(say("Spell check complete"));
}

// ------------------------------------------------------------ AutoCorrect
bool Editor::is_autocorrected(const OpenText& text) const {
    return config_.autocorrect && !text.language && !drawing_ && !text.doc.is_column_selection() &&
           text.prose.value_or(syntax::is_prose(text.doc.buffer.path));
}

void Editor::type(char32_t ch) {
    Document& d = doc();
    if (!is_autocorrected(current())) {
        d.type(ch);
        return;
    }
    const char32_t typed = autocorrect_.capitalize(d, ch);
    d.type(typed);
    autocorrect_.after_type(d, typed);
}

void Editor::cmd_newline() {
    Document& d = doc();
    if (is_autocorrected(current()) && !d.has_selection()) {
        autocorrect_.fix_word(d, d.cursor().col);
    }
    d.newline();
}

void Editor::cmd_toggle_autocorrect() {
    toggle(&Config::autocorrect);
    message(say("AutoCorrect: %s", on_or_off(config_.autocorrect)));
}

void Editor::cmd_autocorrect_list() {
    const path file = AutoCorrect::file();
    if (!paths::find(file)) {
        try {
            std::filesystem::create_directories(file.parent_path());
            files::store(file,
                         "# AutoCorrect: one replacement per line, \"wrong=right\".\n"
                         "# Save this file (F2) to apply.\n"
                         "teh=the\nсдесь=здесь\n");
        } catch (const std::system_error& error) {
            ui_.message(say("Error"), error_text(error), true);
            return;
        }
    }
    open_path(file);
    message(say("Add \"wrong=right\" lines and save (F2) to apply"));
}

// ------------------------------------------------------------ numbers
void Editor::cmd_sum_block() {
    Document& d = doc();
    const Text text = d.has_selection() ? d.selection_text() : d.line();
    const std::vector<calc::Decimal> numbers = calc::numbers(text);
    if (numbers.empty()) {
        message(say("No numbers in the block"), true);
        return;
    }
    const bool comma = text.find(U',') != Text::npos && text.find(U'.') == Text::npos;
    const Text sum = calc::sum(numbers).to_text(comma);
    const auto [least, greatest] = std::minmax_element(
        numbers.begin(), numbers.end(), [](const auto& a, const auto& b) { return calc::compare(a, b) < 0; });
    offer_result(say("Sum of numbers"),
                 say("Numbers: %d", numbers.size()) + U"\n" + say("Sum: %s", sum) + U"\n" +
                     say("Average: %s", calc::average(numbers).to_text(comma)) + U"\n" +
                     say("Min: %s   Max: %s", least->to_text(comma), greatest->to_text(comma)),
                 sum, U" ");
}

void Editor::offer_result(const Text& title, const Text& text, const Text& result, const Text& separator) {
    const int button = ui_.ask({title, text, {say("&Insert"), say("&Copy"), say("Clo&se")}});
    if (button == 1) {
        set_clipboard(PackedText(result), false);
        message(say("Copied: %s", result));
    }
    if (button != 0) {
        return;
    }
    Document& d = doc();
    if (d.has_selection() && d.is_column_selection()) {
        // The total goes on a new line below the block, in the same column
        const Document::Rectangle block = d.rectangle();
        d.clear_selection();
        d.set_cursor({block.bottom, d.buffer.length(block.bottom)});
        d.insert_text(U"\n" + Text(static_cast<size_t>(block.left), U' ') + result);
    } else if (d.has_selection()) {
        const Position end = d.selection_range().second;
        d.clear_selection();
        d.set_cursor(end);
        d.insert_text(separator + result);
    } else {
        d.insert_text(result);
    }
    d.buffer.close_group();
}

void Editor::cmd_calc() {
    Document& d = doc();
    if (d.has_selection() && !d.is_column_selection()) {
        const Text expression = d.selection_text();
        try {
            const Text answer = calc::evaluate(expression);
            offer_result(say("Calculator"), equation(expression, answer), answer, U" = ");
        } catch (const calc::Error&) {
            message(say("Cannot calculate: %s", textutil::strip(expression).substr(0, 40)), true);
        }
        return;
    }
    const Text before = d.line().substr(0, static_cast<size_t>(d.cursor().col));
    const auto found = calc::evaluate_tail(before);
    if (found && textutil::strip(before).ends_with(U'=')) {
        d.insert_text((before.ends_with(U' ') ? U"" : U" ") + found->answer);
        d.buffer.close_group();
        return;
    }
    const Text here = found ? found->expression : Text();
    if (config_.calc_buttons && CalcWindow::fits(ui_)) {
        calculate_in_window(here);
        return;
    }
    Text expression = here;
    while (true) {
        const auto typed = ui_.prompt(say("Calculator"), say("&Expression (+ - * / ^ %, sqrt, sin, pi...):"),
                                      expression, state_.history("calc"));
        if (!typed || typed->empty()) {
            return;
        }
        expression = *typed;
        add_history("calc", expression);
        try {
            const Text answer = calc::evaluate(expression);
            offer_result(say("Calculator"), Text(textutil::strip(expression)) + U" = " + answer, answer,
                         U" ");
            return;
        } catch (const calc::Error&) {
            ui_.message(say("Calculator"), say("Cannot calculate: %s", expression), true);
        }
    }
}

void Editor::calculate_in_window(const Text& expression) {
    CalcWindow window(ui_, expression, state_.history("calc"));
    const auto result = window.run();
    for (const Text& used : window.used()) {
        add_history("calc", used);
    }
    if (!result) {
        return;
    }
    if (result->copy) {
        set_clipboard(PackedText(result->answer), false);
        message(say("Copied: %s", result->answer));
        return;
    }
    Document& d = doc();
    d.clear_selection();
    // "12*3" before the cursor was calculated as it is: "12*3 = 36"
    const bool as_it_is = !expression.empty() && window.expression() == expression;
    d.insert_text((as_it_is ? U" = " : U"") + result->answer);
    d.buffer.close_group();
}

// ------------------------------------------------------------ hex view
void Editor::view_hex(const path& file) {
    try {
        hex::show(ui_, paths::base_name(file), hex::Source(file));
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), say("Cannot open file:\n%s\n%s", paths::to_text(file), error_text(error)),
                    true);
    }
}

void Editor::cmd_hex_view() {
    const Buffer& buffer = doc().buffer;
    if (const auto entry = paths::find(buffer.path);
        !buffer.path.empty() && entry && !entry->folder && !buffer.modified()) {
        view_hex(buffer.path);
        return;
    }
    Bytes data;
    try {
        data = buffer.encode();
    } catch (const encodings::CannotEncode&) {
        data = unicode::to_utf8(buffer.text());
    }
    hex::show(ui_, current().name(), hex::Source(std::move(data)));
}

void Editor::cmd_hex_open() {
    if (const auto file = ui_.choose_file({say("Hex view"), folder_of_text()})) {
        view_hex(*file);
    }
}

// ------------------------------------------------------------ comparing
void Editor::cmd_compare() {
    const TextPtr left = text();
    std::vector<TextPtr> others = texts_;
    std::erase(others, left);
    if (!others.empty()) {
        Ui::List list{say("Compare \"%s\" with", clip_end(left->name(), 40)), {}};
        for (const TextPtr& other : others) {
            const path& file = other->doc.buffer.path;
            list.items.push_back(file.empty() ? other->name() : paths::to_text(file));
        }
        list.items.push_back(say("Another file..."));
        const auto last = std::find(others.begin(), others.end(), compared_.lock());
        list.selected = last == others.end() ? 0 : last - others.begin();
        const auto i = ui_.choose(list);
        if (!i) {
            return;
        }
        if (*i < std::ssize(others)) {
            compare(left, others[static_cast<size_t>(*i)]);
            return;
        }
    }
    const auto file = ui_.choose_file({say("Compare with file"), folder_of_text()});
    if (!file) {
        return;
    }
    const TextPtr right = make_text();
    right->doc.buffer.path = *file;
    try {
        if (load(right->doc.buffer, *file)) {
            compare(left, right);
        }
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), say("Cannot open file:\n%s\n%s", paths::to_text(*file), error_text(error)),
                    true);
    }
}

void Editor::compare(const TextPtr& left, const TextPtr& right) {
    compared_ = right;
    const Buffer& a = left->doc.buffer;
    const Buffer& b = right->doc.buffer;
    if (a.lines() == b.lines()) {
        ui_.message(say("Compare"), say("The texts are the same."));
        return;
    }
    busy(say("Comparing..."));
    message_.reset();
    const auto name = [](const TextPtr& text) {
        const path& file = text->doc.buffer.path;
        return file.empty() ? text->name() : paths::to_text(file);
    };
    const auto place =
        show_comparison(ui_, {name(left), a.lines()}, {name(right), b.lines()}, settings_->tab_width);
    if (!place) {
        return;
    }
    TextPtr chosen = place->side == 0 ? left : right;
    if (is_open(chosen)) {
        show_text(chosen);
    } else {
        const Buffer& buffer = chosen->doc.buffer;
        chosen = open_path(buffer.path,
                           {.encoding = buffer.format.encoding, .by_person = false, .locks = {buffer.lock}});
    }
    if (chosen) {
        chosen->doc.go_to_line(place->line + 1);
    }
}

}  // namespace ded
