// Commands of the menu.
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <map>

#include "clipboard.h"
#include "editor.h"
#include "help.h"
#include "i18n.h"
#include "journal.h"
#include "paths.h"
#include "sysinfo.h"
#include "unicode.h"

namespace ded {
namespace {

using std::filesystem::path;

constexpr size_t kRingSize = 20;
constexpr size_t kMostResults = 5000;

constexpr TextView kSymbols =
    U"─│┌┐└┘├┤┬┴┼═║╔╗╚╝╠╣╦╩╬╒╓╕╖╘╙╛╜╞╟╡╢╤╥╧╨╪╫"
    U"╭╮╰╯░▒▓█▀▄▌▐■□▪▫▲►▼◄△▷▽◁●○◆◇◊"
    U"«»„“”‘’—–…№§¶†‡•·°±×÷≈≠≤≥∞√∑∏∫∂∆∇∈∉∩∪⊂⊃"
    U"←↑→↓↔↕⇐⇑⇒⇓⇔©®™€₽$£¥¢¤µ½¼¾²³¹‰ ✓✔✗✘★☆♠♣♥♦♪♫☺☻☼♂♀⌂"
    U"αβγδεζηθικλμνξοπρστυφχψωΔΘΛΞΠΣΦΨΩ";

constexpr std::pair<const char*, const char*> kCursors[] = {
    {"block", N_("Block (steady)")}, {"blink_block", N_("Block (blinking)")}, {"underline", N_("Underline")},
    {"bar", N_("Vertical bar")},     {"terminal", N_("Terminal default")},
};

struct Feature {
    const char* name;  // in config.json
    const char* label;
    bool Config::* setting;
};
constexpr Feature kFeatures[] = {
    {"filter", N_("&Show only lines with a word"), &Config::filter},
    {"trash", N_("List of &deleted text"), &Config::trash},
    {"folding", N_("&Folding of sections"), &Config::folding},
    {"compare", N_("&Comparing two texts"), &Config::compare},
    {"journal", N_("&Journal of files you save"), &Config::journal},
    {"encryption", N_("&Encryption with a password"), &Config::encryption},
    {"calc_buttons", N_("Calculator with &buttons"), &Config::calc_buttons},
};

Text first_letters(TextView text, Index count) {
    return Text(text.substr(0, static_cast<size_t>(count)));
}

std::optional<Index> whole_number(TextView text) {
    const std::string digits = unicode::to_utf8(textutil::strip(text));
    const size_t start = digits.starts_with('-') || digits.starts_with('+') ? 1 : 0;
    if (digits.size() <= start || digits.size() > 15 ||
        digits.find_first_not_of("0123456789", start) != std::string::npos) {
        return std::nullopt;
    }
    return static_cast<Index>(std::atoll(digits.c_str()));
}

const char* on_or_off(bool on) {
    return tr(on ? N_("on") : N_("off"));
}

Field check_box(const char* name, const Text& label, bool checked) {
    return {Field::Kind::check, name, label, {}, checked};
}

}  // namespace

// ------------------------------------------------------------ editing
void Editor::cmd_undo() {
    if (!doc().undo()) {
        message(say("Nothing to undo"));
    }
}

void Editor::cmd_redo() {
    if (!doc().redo()) {
        message(say("Nothing to redo"));
    }
}

// The current line, or the whole section if it is a folded heading.
PackedText Editor::unit_text(Document& d) {
    const Index row = d.cursor().row;
    const Index last = d.unit_end(row);
    clip_lines_ = PackedText::join(
        {d.buffer.packed_text({row, 0}, {last, d.buffer.length(last)}).part(0), PackedText(U"\n").part(0)});
    clip_part_.reset();
    return *clip_lines_;
}

// The end of a line with its line break is not a whole line, see cmd_paste().
void Editor::note_part(const Document& d) {
    clip_part_.reset();
    if (d.selection_range().first.col != 0) {
        clip_part_ = d.packed_selection();
    }
}

void Editor::set_clipboard(const Clip& clip) {
    clip_ = clip;
    if (!clipboard::copy(*clip.text)) {
        terminal_.write(clipboard::terminal_sequence(*clip.text, std::getenv("TMUX") != nullptr));
    }
    push_ring(clip);
}

void Editor::push_ring(const Clip& clip) {
    if (!clip.text->empty()) {
        std::erase_if(ring_, [&](const Clip& other) {
            return other.column == clip.column && *other.text == *clip.text;
        });
        ring_.insert(ring_.begin(), clip);
        ring_.resize(std::min(ring_.size(), kRingSize));
    }
}

void Editor::cmd_copy() {
    Document& d = doc();
    const bool selected = d.has_selection();
    PackedText text = selected ? d.packed_selection() : unit_text(d);
    const size_t size = text.size();
    if (selected) {
        note_part(d);
    }
    set_clipboard(std::move(text), selected && d.is_column_selection());
    message(say("Copied: %d chars", size));
}

void Editor::cmd_cut() {
    Document& d = doc();
    if (!d.has_selection()) {
        set_clipboard(unit_text(d), false);
        d.erase_line(false);
        return;
    }
    note_part(d);
    set_clipboard(d.packed_selection(), d.is_column_selection());
    d.erase_selection(false);
}

void Editor::cmd_paste() {
    Document& d = doc();
    Clip clip = clip_;
    if (const auto outside = clipboard::paste();
        outside && !outside->empty() && PackedText(*outside) != *clip.text) {
        clip = {std::make_shared<const PackedText>(*outside), false};
    }
    const Text text = clip.text->text();
    if (text.empty()) {
        message(say("Clipboard is empty"));
        return;
    }
    const bool one_line = std::count(text.begin(), text.end(), U'\n') == 1;
    if (!clip.column && text.ends_with(U'\n') && !d.has_selection() &&
        (*clip.text == clip_lines_ || (one_line && *clip.text != clip_part_))) {
        d.insert_lines(text);  // whole lines go above the current one, as in classic editors
        return;
    }
    if (clip.column && d.buffer.filter) {
        message(say("Some lines are hidden. Show all lines first (Esc)"), true);
        return;
    }
    if (clip.column) {
        d.paste_column(text);
    } else {
        d.insert_text(text);
    }
}

void Editor::cmd_paste_ring() {
    if (const auto outside = clipboard::paste(); outside && PackedText(*outside) != *clip_.text) {
        push_ring({std::make_shared<const PackedText>(*outside), false});
    }
    if (ring_.empty()) {
        message(say("Clipboard is empty"));
        return;
    }
    Ui::List list{say("Clipboard history"), {}};
    list.hint = say("Enter - paste");
    list.filter = true;
    for (const Clip& clip : ring_) {
        Text line;
        clip.text->append_to(line, 0, 1000);  // only the start of it is shown
        std::replace(line.begin(), line.end(), U'\t', U' ');
        std::replace(line.begin(), line.end(), U'\n', U'¶');
        if (line.size() > 70) {
            line = first_letters(line, 67) + U"...";
        }
        list.items.push_back((clip.column ? say("[block] ") : Text()) + line);
    }
    if (const auto i = ui_.choose(list)) {
        const Clip clip = ring_[static_cast<size_t>(*i)];
        set_clipboard(clip);
        cmd_paste();
    }
}

void Editor::cmd_select_all() {
    doc().select_all();
}
void Editor::cmd_select_word() {
    doc().select_word();
}
void Editor::cmd_select_line() {
    doc().select_line();
}
void Editor::cmd_delete_line() {
    doc().erase_line();
}
void Editor::cmd_duplicate() {
    doc().duplicate();
}
void Editor::cmd_line_up() {
    doc().move_lines(-1);
}
void Editor::cmd_line_down() {
    doc().move_lines(1);
}
void Editor::cmd_delete_eol() {
    doc().erase_to_line_end();
}
void Editor::cmd_delete_word_left() {
    doc().erase_word_left();
}
void Editor::cmd_delete_word_right() {
    doc().erase_word_right();
}

void Editor::cmd_backspace() {
    doc().backspace();
    if (doc().blocked()) {
        message(say("The next line is hidden by the filter"));
    }
}

void Editor::cmd_delete() {
    doc().erase_right();
    if (doc().blocked()) {
        message(say("The next line is hidden by the filter"));
    }
}

void Editor::cmd_tab() {
    doc().tab();
}
void Editor::cmd_toggle_overwrite() {
    doc().overwrite = !doc().overwrite;
}

void Editor::cmd_symbols() {
    if (const auto symbol = symbol_table()) {
        doc().type(*symbol);
    }
}

std::optional<char32_t> Editor::symbol_table() {
    constexpr int kCols = 16;
    const int count = static_cast<int>(kSymbols.size());
    const int rows = (count + kCols - 1) / kCols;
    int selected = static_cast<int>(symbol_);
    const auto take = [&] {
        symbol_ = selected;
        return kSymbols[static_cast<size_t>(selected)];
    };
    while (true) {
        draw();
        const Ui::Box box = ui_.centered(rows + 4, kCols * 3 + 5);
        ui_.draw_frame(box, say("Symbol table"));
        for (int i = 0; i < count; ++i) {
            const Text cell{U' ', kSymbols[static_cast<size_t>(i)], U' '};
            ui_.screen().put(box.row + 1 + i / kCols, box.col + 2 + i % kCols * 3, cell,
                             ui_.style(i == selected ? Role::list_sel : Role::dialog));
        }
        const Text hint = say("U+%04X  Enter - insert, Esc - close",
                              static_cast<uint32_t>(kSymbols[static_cast<size_t>(selected)]));
        ui_.screen().put(box.row + box.height - 2, box.col + 2, hint, ui_.style(Role::dialog_hot),
                         box.width - 4);
        ui_.show();
        const Event event = ui_.read();
        const std::string& key = event.key;
        if (key == "Esc") {
            return std::nullopt;
        }
        if (key == "Enter") {
            return take();
        }
        const int step = key == "Left"    ? -1
                         : key == "Right" ? 1
                         : key == "Up"    ? -kCols
                         : key == "Down"  ? kCols
                                          : 0;
        selected = (selected + step + count) % count;
        if (event.kind == Event::Kind::mouse && event.mouse.action == Mouse::Action::press) {
            const int row = event.mouse.row - box.row - 1;
            const int col = (event.mouse.col - box.col - 2) / 3;
            const int i = row * kCols + col;
            if (row >= 0 && row < rows && event.mouse.col >= box.col + 2 && col < kCols && i < count) {
                if (i == selected) {
                    return take();
                }
                selected = i;
            }
        }
    }
}

Text Editor::now_as_text() const {
    const std::tm now = paths::local_time(std::time(nullptr));
    const Text text = paths::format_time(now, config_.date_format);
    return text.empty() ? paths::format_time(now, "%H:%M %d.%m.%Y") : text;
}

void Editor::cmd_insert_datetime() {
    doc().insert_text(now_as_text());
    doc().buffer.close_group();
}

// Put a deleted line or block back without undoing later edits.
void Editor::cmd_trash() {
    const std::vector<Trash::Item> items = trash_.items();
    if (items.empty()) {
        message(say("Nothing was deleted yet"));
        return;
    }
    Ui::List list{say("Deleted text"), {}};
    list.hint = say("Enter - put back at the cursor");
    list.filter = true;
    for (const Trash::Item& item : items) {
        const Text text = item.text.text();
        const auto start =
            std::find_if(text.begin(), text.end(), [](char32_t ch) { return !unicode::is_space(ch); });
        Text line(start, std::find(start, text.end(), U'\n'));
        line = first_letters(line, 200);
        std::replace(line.begin(), line.end(), U'\t', U' ');
        const auto lines = std::count(text.begin(), text.end(), U'\n') + 1;
        list.items.push_back(unicode::from_utf8(item.where) + U"  " + clip_end(line, 60) +
                             (lines > 1 ? say("  [%d lines]", lines) : Text()));
    }
    const auto i = ui_.choose(list);
    if (!i) {
        return;
    }
    const Trash::Item& item = items[static_cast<size_t>(*i)];
    Document& d = doc();
    if (item.kind == Trash::Kind::column && d.buffer.filter) {
        message(say("Some lines are hidden. Show all lines first (Esc)"), true);
        return;
    }
    d.clear_selection();
    d.buffer.close_group();
    if (item.kind == Trash::Kind::lines) {
        const Index row = d.cursor().row;
        d.insert_lines(item.text.text() + U"\n");
        d.set_cursor({row, 0});
    } else if (item.kind == Trash::Kind::column) {
        d.paste_column(item.text.text());
    } else {
        d.insert_text(item.text.text());
    }
    d.buffer.close_group();
    message(say("Put back. Ctrl+Z removes it again"));
}

// Shift+F5 as in Word: go through the places of the latest edits.
void Editor::cmd_go_back() {
    Document& d = doc();
    std::vector<Position> spots = d.buffer.spots;
    std::erase_if(spots, [&](Position spot) { return spot.row >= d.buffer.size(); });
    if (spots.empty()) {
        message(say("No edits yet"));
        return;
    }
    const size_t last = spots.size() - 1;
    size_t i = last;
    if (previous_command_ == "go_back") {
        i = spot_ == 0 ? last : std::min(spot_ - 1, last);
    } else if (spots[last].row == d.cursor().row && last > 0) {
        i = last - 1;
    }
    spot_ = i;
    d.clear_selection();
    d.set_cursor(spots[i]);
    message(say("Edit location %d of %d", spots.size() - i, spots.size()));
}

// ------------------------------------------------------------ completing words
// Words with this start: nearest to the cursor first, same case first. A word in another case is
// adapted to what was typed ("Bea" becomes "Beautiful").
std::vector<Text> Editor::completions(const Text& prefix) {
    constexpr size_t kEnough = 400;
    const Document& d = doc();
    const Text wanted = unicode::fold_case(prefix);
    std::vector<Text> found;
    const auto words_in = [&](TextView line) {
        std::vector<Text> words;
        for (size_t at = 0; at < line.size();) {
            size_t end = at;
            while (end < line.size() && unicode::is_word(line[end])) {
                ++end;
            }
            const TextView word = line.substr(at, end - at);
            if (word.size() > prefix.size() && unicode::fold_case(word.substr(0, prefix.size())) == wanted) {
                words.emplace_back(word);
            }
            at = std::max(end, at + 1);
        }
        return words;
    };
    const auto add = [&](const std::vector<Text>& words) {
        found.insert(found.end(), words.begin(), words.end());
        return found.size() >= kEnough;
    };
    const auto [row, col] = d.cursor();
    const Text here = d.line();
    std::vector<Text> before = words_in(here.substr(0, static_cast<size_t>(col) - prefix.size()));
    std::reverse(before.begin(), before.end());
    add(before);
    bool enough = false;
    for (Index i = row - 1; i >= 0 && !enough; --i) {
        enough = add(words_in(d.buffer.line(i)));
    }
    if (!enough) {
        add(words_in(here.substr(static_cast<size_t>(col))));
        for (Index i = row + 1; i < d.buffer.size() && !enough; ++i) {
            enough = add(words_in(d.buffer.line(i)));
        }
        for (const TextPtr& other : texts_) {
            for (Index i = 0; other != text() && i < other->doc.buffer.size() && !enough; ++i) {
                enough = add(words_in(other->doc.buffer.line(i)));
            }
        }
    }
    const bool is_upper =
        prefix.size() > 1 && unicode::upper(prefix) == prefix && unicode::lower(prefix) != prefix;
    const bool is_lower = unicode::lower(prefix) == prefix && unicode::upper(prefix) != prefix;
    std::vector<Text> same;
    std::vector<Text> other;
    for (const Text& word : found) {
        if (word.starts_with(prefix)) {
            same.push_back(word);
            continue;
        }
        const Text rest = word.substr(prefix.size());
        const bool shouted = unicode::upper(word) == word && unicode::lower(word) != word;
        other.push_back(prefix + (is_upper              ? unicode::upper(rest)
                                  : is_lower && shouted ? unicode::lower(rest)
                                                        : rest));
    }
    same.insert(same.end(), other.begin(), other.end());
    std::vector<Text> out;
    std::set<Text> known;
    for (const Text& word : same) {
        if (out.size() < 200 && known.insert(word).second) {
            out.push_back(word);
        }
    }
    return out;
}

// Complete a word from words in the open texts (like Ctrl+N in Vim, Alt+/ in Emacs).
void Editor::cmd_complete_word() {
    Document& d = doc();
    const bool again = previous_command_ == "complete_word" && completion_ &&
                       completion_->text == &current() && d.cursor() == completion_->end;
    if (!again) {
        if (d.has_selection()) {
            d.clear_selection();
        }
        const Text& line = d.line();
        const Position cursor = d.cursor();
        Index start = cursor.col;
        while (start > 0 && unicode::is_word(line[static_cast<size_t>(start) - 1])) {
            --start;
        }
        const Text prefix = line.substr(static_cast<size_t>(start), static_cast<size_t>(cursor.col - start));
        if (prefix.empty()) {
            message(say("Type the beginning of a word first"));
            return;
        }
        std::vector<Text> words = completions(prefix);
        if (words.empty()) {
            message(say("No completions for \"%s\"", prefix));
            completion_.reset();
            return;
        }
        const size_t before_first = words.size();
        completion_ =
            Completion{&current(), {cursor.row, start}, cursor, prefix, std::move(words), before_first};
    }
    Completion& c = *completion_;
    const size_t count = c.words.size();
    c.index = (c.index + 1) % (count + 1);
    d.replace_range(c.start, d.cursor(), c.index < count ? c.words[c.index] : c.prefix);
    c.end = d.cursor();
    if (c.index < count) {
        message(say("Completion %d of %d", c.index + 1, count));
    } else {
        message(say("Back to the original"));
    }
}

// ------------------------------------------------------------ search
std::optional<Pattern> Editor::make_pattern() {
    try {
        return Pattern(search_.query, search_.options);
    } catch (const Pattern::Error& error) {
        ui_.message(say("Error in expression"), unicode::from_utf8(error.what()), true);
        return std::nullopt;
    }
}

std::vector<Field> Editor::search_fields(bool replace) {
    const Document& d = doc();
    Text query = d.has_selection() ? d.selection_text() : Text();
    if (query.empty() || query.find(U'\n') != Text::npos) {
        query = search_.query.empty() ? d.word_at_cursor() : search_.query;
    }
    std::vector<Field> fields{
        {Field::Kind::edit, "query", say("Find:"), query, false, state_.history("find")}};
    if (replace) {
        fields.push_back({Field::Kind::edit, "replace", say("Replace with:"), search_.replacement, false,
                          state_.history("replace")});
    }
    fields.push_back(check_box("case", say("&Match case"), search_.options.match_case));
    fields.push_back(check_box("word", say("&Whole words only"), search_.options.whole_word));
    fields.push_back(check_box("regex", say("&Regular expressions"), search_.options.regex));
    return fields;
}

// What is looked for in an encrypted file must not be written to state.json.
void Editor::add_history(const char* key, const Text& value) {
    state_.add_history(key, value, std::any_of(texts_.begin(), texts_.end(), [](const TextPtr& text) {
                           return text->doc.buffer.lock != nullptr;
                       }));
}

bool Editor::ask_query(const Text& title, std::vector<Field>& fields) {
    if (!ui_.fill_in({title}, fields)) {
        return false;
    }
    if (field(fields, "query").value.empty()) {
        message(say("Nothing typed, nothing to look for"), true);
        return false;
    }
    search_.query = field(fields, "query").value;
    search_.options = {field(fields, "case").checked, field(fields, "word").checked,
                       field(fields, "regex").checked};
    add_history("find", search_.query);
    return true;
}

void Editor::cmd_find() {
    std::vector<Field> fields = search_fields(false);
    fields.push_back(check_box("backward", say("Search &backward"), search_.backward));
    if (ask_query(say("Find"), fields)) {
        search_.backward = field(fields, "backward").checked;
        find(search_.backward);
    }
}

void Editor::find(bool backward) {
    if (search_.query.empty()) {
        cmd_find();
        return;
    }
    const auto pattern = make_pattern();
    if (!pattern) {
        return;
    }
    const Found found = doc().find(*pattern, backward);
    if (found == Found::no) {
        // A macro that goes on without its match would edit the wrong place
        stop_macro(say("Not found: %s", search_.query));
    } else if (found == Found::wrapped) {
        message(say("Search wrapped from the %s", tr(backward ? N_("end") : N_("beginning"))));
    }
}

void Editor::cmd_find_next() {
    find(false);
}
void Editor::cmd_find_prev() {
    find(true);
}

void Editor::tell_replaced(Index count, const Text* query) {
    if (count > 0 || query == nullptr) {
        message(say("Replaced: %d", count));
    } else {
        message(say("Not found: %s", *query), true);
    }
}

namespace {

// The block that "Ask each" replaces in; it moves and grows with the replacements.
class Area {
  public:
    explicit Area(const Document& d) : spans_(d.selected_spans()) {}
    Position start() const { return {spans_.begin()->first, spans_.begin()->second.begin}; }

    enum class Where { inside, after, right_of, left_of };
    // left_of: the match starts to the left of the block, which starts at edge there.
    Where where(Position from, Position to, Position& edge) const {
        const Index row = from.row - added_;
        const auto span = spans_.find(row);
        if (span == spans_.end()) {
            return Where::after;
        }
        const Index moved = row == line_ ? moved_ : 0;
        edge = {from.row, span->second.begin + moved};
        if (from.col < edge.col) {
            return Where::left_of;
        }
        return to.col <= span->second.end + moved ? Where::inside : Where::right_of;
    }
    void replaced(Position old_end, Position new_end) {
        const Index row = old_end.row - added_;
        moved_ = (row == line_ ? moved_ : 0) + new_end.col - old_end.col;
        line_ = row;
        added_ += new_end.row - old_end.row;
    }

  private:
    std::map<Index, textutil::Range> spans_;
    Index added_ = 0;  // lines
    Index line_ = -1;
    Index moved_ = 0;  // how far the rest of this line has moved
};

// Going through the matches one by one, around the end of the text up to the place where it started
class Replacing {
  public:
    Replacing(Document& d, const Pattern& pattern, const Replacement& replacement, bool in_selection)
        : d_(d), pattern_(pattern), replacement_(replacement) {
        if (in_selection) {
            area_.emplace(d);
        }
        d.clear_selection();
        if (area_) {
            d.set_cursor(area_->start());
        }
        start_ = d.cursor();
    }

    // Select the next match.
    bool next() {
        const Found found = find();
        if (found == Found::no || (found == Found::wrapped && wrapped_)) {
            return false;
        }
        wrapped_ = wrapped_ || found == Found::wrapped;
        return !wrapped_ || d_.selection_range().first < start_;
    }

    void replace() {
        const auto [from, old_end] = d_.selection_range();
        d_.replace_current(pattern_, replacement_);
        const Position new_end = d_.cursor();
        if (area_) {
            area_->replaced(old_end, new_end);
        }
        // The place where the search started moves when the text before it gets longer or shorter
        if (start_ > from) {
            if (start_.row == old_end.row) {
                start_ = {new_end.row, new_end.col + std::max<Index>(0, start_.col - old_end.col)};
            } else {
                start_.row += new_end.row - old_end.row;
            }
        }
    }

  private:
    Found find() {
        while (true) {
            const Found found = d_.find(pattern_);
            if (!area_ || found == Found::no) {
                return found;
            }
            if (found == Found::wrapped) {
                return Found::no;
            }
            const auto [from, to] = d_.selection_range();
            Position edge;
            switch (area_->where(from, to, edge)) {
                case Area::Where::inside:
                    return found;
                case Area::Where::after:
                    return Found::no;
                case Area::Where::left_of:  // look again from the edge of the block
                    d_.clear_selection();
                    d_.set_cursor(edge);
                    break;
                case Area::Where::right_of:
                    break;
            }
        }
    }

    Document& d_;
    const Pattern& pattern_;
    const Replacement& replacement_;
    std::optional<Area> area_;
    Position start_;
    bool wrapped_ = false;
};

}  // namespace

void Editor::cmd_replace() {
    std::vector<Field> fields = search_fields(true);
    if (!ask_query(say("Replace"), fields)) {
        return;
    }
    search_.replacement = field(fields, "replace").value;
    add_history("replace", search_.replacement);
    const auto pattern = make_pattern();
    if (!pattern) {
        return;
    }
    std::optional<Replacement> replacement;
    try {
        replacement.emplace(search_.replacement, *pattern, search_.options.regex);
    } catch (const Pattern::Error& error) {
        ui_.message(say("Error in replacement"), unicode::from_utf8(error.what()), true);
        return;
    }
    Document& d = doc();
    const auto [first, last] = d.selected_lines();
    const bool in_selection = d.has_selection() && first != last;
    const int mode = ui_.ask(
        {say("Replace"), say("How to replace?"), {say("&Ask each"), say("&All at once"), say("&Cancel")}});
    if (mode == 1) {
        tell_replaced(d.replace_all(*pattern, *replacement, in_selection), &search_.query);
    }
    if (mode != 0) {
        return;
    }
    Replacing replacing(d, *pattern, *replacement, in_selection);
    Index count = 0;
    bool seen = false;
    while (replacing.next()) {
        seen = true;
        follow_ = true;
        const int answer = ui_.ask({say("Replace"),
                                    say("Replace this occurrence?"),
                                    {say("&Yes"), say("&No"), say("&All"), say("&Stop")}});
        if (answer == 0) {
            replacing.replace();
            ++count;
        } else if (answer == 2) {
            d.buffer.close_group();
            d.in_one_step([&] {
                do {
                    replacing.replace();
                    ++count;
                } while (replacing.next());
            });
            break;
        } else if (answer != 1) {
            break;
        }
    }
    d.clear_selection();
    tell_replaced(count, seen ? nullptr : &search_.query);
}

void Editor::cmd_find_all() {
    std::vector<Field> fields = search_fields(false);
    if (!ask_query(say("Find in all windows"), fields)) {
        return;
    }
    const auto pattern = make_pattern();
    if (!pattern) {
        return;
    }
    std::vector<Result> found;
    for (const TextPtr& text : texts_) {
        const Buffer& buffer = text->doc.buffer;
        for (Index row = 0; row < buffer.size() && found.size() < kMostResults; ++row) {
            for (const Pattern::Match& match : pattern->find_all(buffer.line(row))) {
                if (match.end > match.begin && found.size() < kMostResults) {
                    found.push_back({text, row, match.begin, match.end});
                }
            }
        }
    }
    if (found.empty()) {
        message(say("Not found: %s", search_.query), true);
        return;
    }
    results_ = std::move(found);
    show_find_results();
}

void Editor::show_find_results() {
    Ui::List list{say("Found: %d", results_.size()), {}};
    list.filter = true;
    for (const Result& result : results_) {
        const Buffer& buffer = result.text->doc.buffer;
        Text item = result.text->name();
        if (result.line < buffer.size()) {
            item += say(":%d:%d  ", result.line + 1, result.begin + 1) +
                    first_letters(textutil::strip(buffer.line(result.line)), 70);
        }
        list.items.push_back(std::move(item));
    }
    const auto i = ui_.choose(list);
    if (!i) {
        return;
    }
    const Result result = results_[static_cast<size_t>(*i)];
    Document& d = result.text->doc;
    if (is_open(result.text) && result.line < d.buffer.size()) {
        show_text(result.text);
        const Index length = d.buffer.length(result.line);
        d.select({result.line, std::min(result.begin, length)}, {result.line, std::min(result.end, length)});
    }
}

void Editor::cmd_find_results() {
    if (results_.empty()) {
        cmd_find_all();
    } else {
        show_find_results();
    }
}

void Editor::cmd_goto() {
    Text typed;
    Text problem;
    while (true) {
        const auto answer =
            ui_.prompt(say("Go to"), say("Line number (1-%d), or \"line:column\":", doc().buffer.size()),
                       typed, {}, 60, problem);
        if (!answer || answer->empty()) {
            return;
        }
        typed = *answer;
        const size_t colon = typed.find(U':');
        const auto line = whole_number(TextView(typed).substr(0, colon));
        const auto col =
            colon == Text::npos ? std::optional<Index>(1) : whole_number(TextView(typed).substr(colon + 1));
        if (line && col) {
            doc().go_to_line(*line);
            if (colon != Text::npos) {
                doc().set_cursor({doc().cursor().row, *col - 1});
            }
            return;
        }
        problem = say("Invalid line number");
    }
}

void Editor::cmd_match_bracket() {
    if (!doc().match_bracket()) {
        message(say("No matching bracket"));
    }
}

// Show only the lines with a word; a second press shows all lines again.
void Editor::cmd_filter() {
    if (doc().buffer.filter) {
        filter_off();
        return;
    }
    std::vector<Field> fields = search_fields(false);
    fields.push_back(check_box("without", say("Lines wi&thout it"), false));
    if (!ask_query(say("Show only lines with"), fields)) {
        return;
    }
    const auto pattern = make_pattern();
    if (!pattern) {
        return;
    }
    if (doc().filter_lines(*pattern, field(fields, "without").checked) == 0) {
        message(say("Not found: %s", search_.query), true);
        return;
    }
    drawing_ = false;
    message(say("Esc - show all lines"));
}

void Editor::filter_off() {
    doc().show_all();
    message(say("All lines are shown"));
}

void Editor::cmd_toggle_fold() {
    const FoldResult result = doc().toggle_fold();
    if (result == FoldResult::none) {
        message(say("No section here: no heading and no indented lines"));
    } else if (result == FoldResult::folded) {
        message(say("Section folded. The same key opens it"));
    }
}

void Editor::cmd_fold_all() {
    if (doc().buffer.folds) {
        doc().unfold_all();
        message(say("All sections are open"));
        return;
    }
    const Index count = doc().fold_all();
    message(count > 0 ? say("Sections folded: %d", count) : say("No sections in this text"));
}

// ------------------------------------------------------------ blocks
void Editor::cmd_toggle_column() {
    Document& d = doc();
    if (d.has_selection()) {
        d.start_selection(!d.is_column_selection());
    } else {
        message(say("Select a block (Shift+arrows), then Alt+C switches its type"));
    }
}

void Editor::cmd_indent() {
    doc().indent(1);
}
void Editor::cmd_unindent() {
    doc().indent(-1);
}
void Editor::cmd_upper() {
    doc().change_case(LetterCase::upper);
}
void Editor::cmd_lower() {
    doc().change_case(LetterCase::lower);
}
void Editor::cmd_title() {
    doc().change_case(LetterCase::title);
}
void Editor::cmd_sentence() {
    doc().change_case(LetterCase::sentence);
}
void Editor::cmd_swapcase() {
    doc().change_case(LetterCase::swap);
}
void Editor::cmd_sort() {
    doc().sort_lines();
}
void Editor::cmd_sort_rev() {
    doc().sort_lines(true);
}

void Editor::cmd_strip() {
    message(say("Lines cleaned: %d", doc().strip_trailing()));
}

void Editor::draw_box(int style) {
    if (!doc().has_selection()) {
        message(say("Select a rectangle (Alt+Shift+arrows) for the box"), true);
    } else if (!doc().draw_box(style)) {
        message(say("Need a rectangle of at least 2x2"), true);
    }
}

void Editor::cmd_draw_box() {
    draw_box(1);
}
void Editor::cmd_draw_box2() {
    draw_box(2);
}

void Editor::cmd_draw_mode() {
    drawing_ = !drawing_;
    if (drawing_) {
        doc().clear_selection();
        message(say("Drawing: arrows - line, Tab - pen, Shift+arrows - move only, Esc - exit"));
    }
}

// ------------------------------------------------------------ format
void Editor::cmd_format_para() {
    doc().format_paragraph();
}
void Editor::cmd_format_para_justify() {
    doc().format_paragraph(true);
}

void Editor::cmd_format_all() {
    const int answer = ui_.ask({say("Format text"),
                                say("Reformat all paragraphs to width %d?", settings_->right_margin),
                                {say("Align &left"), say("&Justified"), say("&Cancel")}});
    if (answer == 0 || answer == 1) {
        const Position at = doc().cursor();
        doc().format_all(answer == 1);
        doc().set_cursor(at);
    }
}

void Editor::cmd_align_left() {
    doc().align(Alignment::left);
}
void Editor::cmd_align_center() {
    doc().align(Alignment::center);
}
void Editor::cmd_align_right() {
    doc().align(Alignment::right);
}
void Editor::cmd_align_justify() {
    doc().align(Alignment::justify);
}

void Editor::cmd_plain_letters() {
    const Index count = doc().plain_letters();
    message(count > 0 ? say("Styled letters converted: %d", count) : say("No styled letters found"));
}

std::optional<int> Editor::ask_number(const Text& title, const Text& label, int value, int lowest,
                                      int highest) {
    Text typed = unicode::from_utf8(std::to_string(value));
    Text problem;
    while (true) {
        const auto answer = ui_.prompt(title, label, typed, {}, 50, problem);
        if (!answer) {
            return std::nullopt;
        }
        typed = *answer;
        const auto number = whole_number(typed);
        if (!number) {
            problem = say("A number is required");
        } else if (*number < lowest || *number > highest) {
            problem = say("Allowed range: %d to %d", lowest, highest);
        } else {
            return static_cast<int>(*number);
        }
    }
}

void Editor::cmd_set_margin() {
    if (const auto margin = ask_number(say("Right margin"), say("Text width (right margin column):"),
                                       settings_->right_margin, 10, 1000)) {
        config_.right_margin = *margin;
        config_.save();
        apply_edit_settings();
        message(say("Right margin") + say(": %d", *margin));
    }
}

void Editor::cmd_set_tab() {
    if (const auto width = ask_number(say("Tabulation"), say("Tab width:"), settings_->tab_width, 1, 16)) {
        config_.tab_width = *width;
        config_.save();
        apply_edit_settings();
        message(say("Tab width:") + say(" %d", *width));
    }
}

// ------------------------------------------------------------ settings
void Editor::apply_edit_settings() {
    settings_->tab_width = config_.tab_width;
    settings_->expand_tabs = config_.expand_tabs;
    settings_->auto_indent = config_.auto_indent;
    settings_->right_margin = config_.right_margin;
    settings_->auto_wrap = config_.auto_wrap;
}

void Editor::toggle(bool Config::* setting) {
    config_.*setting = !(config_.*setting);
    config_.save();
}

void Editor::toggle_editing(bool Config::* setting, const char* name) {
    toggle(setting);
    apply_edit_settings();
    message(say(name) + say(": %s", on_or_off(config_.*setting)));
}

void Editor::cmd_toggle_wrap() {
    toggle_editing(&Config::auto_wrap, N_("Auto wrap"));
}
void Editor::cmd_toggle_indent() {
    toggle_editing(&Config::auto_indent, N_("Auto indent"));
}
void Editor::cmd_toggle_expand() {
    toggle_editing(&Config::expand_tabs, N_("Spaces instead of Tab"));
}
void Editor::cmd_toggle_numbers() {
    toggle(&Config::line_numbers);
}
void Editor::cmd_toggle_curline() {
    toggle(&Config::highlight_line);
}
void Editor::cmd_toggle_margin() {
    toggle(&Config::show_margin);
}
void Editor::cmd_toggle_ruler() {
    toggle(&Config::ruler);
}
void Editor::cmd_toggle_fkeys() {
    toggle(&Config::fkey_bar);
}
void Editor::cmd_toggle_session() {
    toggle(&Config::restore_session);
}
void Editor::cmd_toggle_autosave() {
    toggle(&Config::autosave);
}

void Editor::cmd_toggle_ws() {
    toggle(&Config::show_whitespace);
    message(say("Invisible characters: %s", tr(config_.show_whitespace ? N_("shown") : N_("hidden"))));
}

void Editor::cmd_toggle_backup() {
    toggle(&Config::backup);
    message(say("Backup copies: %s", on_or_off(config_.backup)));
}

void Editor::cmd_toggle_word_wrap() {
    toggle(&Config::word_wrap);
    for (Pane& p : panes_) {
        p.top_part = 0;
        p.left = 0;
    }
    message(say("Word wrap: %s", on_or_off(config_.word_wrap)));
}

void Editor::cmd_toggle_mouse() {
    toggle(&Config::mouse);
    apply_mouse();
    message(say("Mouse %s",
                tr(config_.mouse ? N_("enabled") : N_("disabled (you can select text with the terminal)"))));
}

void Editor::apply_mouse() {
    terminal_.write(mouse_sequence(config_.mouse));
}

void Editor::apply_theme() {
    ui_.palette().apply(config_.theme, terminal_.kind().colors, config_.bold);
    ui_.screen().invalidate();
}

void Editor::cmd_toggle_bold() {
    toggle(&Config::bold);
    apply_theme();
}

void Editor::cmd_theme() {
    Ui::List list{say("Color theme"), {}};
    const auto themes = theme_names();
    for (size_t i = 0; i < themes.size(); ++i) {
        list.items.push_back(say(themes[i].title));
        if (ui_.palette().name() == themes[i].id) {
            list.selected = static_cast<Index>(i);
        }
    }
    if (const auto i = ui_.choose(list)) {
        config_.theme = themes[static_cast<size_t>(*i)].id;
        config_.save();
        apply_theme();
    }
}

void Editor::cmd_cursor_shape() {
    Ui::List list{say("Cursor shape"), {}};
    for (const auto& [name, label] : kCursors) {
        if (config_.cursor == name) {
            list.selected = std::ssize(list.items);
        }
        list.items.push_back(say(label));
    }
    if (const auto i = ui_.choose(list)) {
        config_.cursor = kCursors[*i].first;
        config_.save();
    }
}

void Editor::apply_language() {
    set_language(config_.language);
    autocorrect_.language = config_.language;
    build_menus();
}

void Editor::cmd_language() {
    Ui::List list{U"Language / Язык / Langue", {}};
    for (const UiLanguage& language : languages()) {
        if (std::string_view(language.code) == ded::language()) {
            list.selected = std::ssize(list.items);
        }
        list.items.push_back(unicode::from_utf8(language.name));
    }
    if (const auto i = ui_.choose(list)) {
        config_.language = languages()[static_cast<size_t>(*i)].code;
        config_.save();
        apply_language();
    }
}

// A feature that is switched off leaves no hidden lines and keeps no text.
void Editor::set_features() {
    settings_->trash = config_.trash ? &trash_ : nullptr;
    if (!config_.trash) {
        trash_ = {};
    }
    for (const TextPtr& text : texts_) {
        if (!config_.filter) {
            text->doc.show_all();
        }
        if (!config_.folding) {
            text->doc.unfold_all();
        }
    }
}

void Editor::cmd_features() {
    std::vector<Field> fields;
    for (const Feature& feature : kFeatures) {
        fields.push_back(check_box(feature.name, say(feature.label), config_.*feature.setting));
    }
    Ui::Form form{say("Features"), 56};
    form.hint = say("Space - on/off   Enter - OK   Esc - cancel");
    if (!ui_.fill_in(form, fields)) {
        return;
    }
    const bool had_journal = config_.journal;
    for (const Feature& feature : kFeatures) {
        config_.*feature.setting = field(fields, feature.name).checked;
    }
    set_features();
    build_menus();
    config_.save();
    message(say("Settings applied"));
    if (had_journal && !config_.journal && !journal::entries().empty() &&
        ui_.ask({say("Journal of files"),
                 say("The journal is switched off.\nDelete what it has collected so far?"),
                 {},
                 1}) == 0) {
        delete_journal(std::nullopt);
    }
}

bool Editor::tell_if_broken(const char* file) {
    const auto problem = config::problem(file);
    if (problem) {
        ui_.message(say("Error"), say("There is a mistake in the file, it was not applied:\n%s", *problem),
                    true);
    }
    return problem.has_value();
}

void Editor::reload_config() {
    if (tell_if_broken("config.json")) {
        return;
    }
    const auto languages = std::exchange(config_, Config::load()).spell_languages;
    if (config_.spell_languages != languages) {
        speller_.reset();
    }
    if (config_.spell_check) {
        speller();
    }
    apply_edit_settings();
    set_features();
    apply_language();
    apply_theme();
    apply_mouse();
    message(say("Settings applied"));
}

void Editor::reload_keys() {
    if (tell_if_broken("keys.json")) {
        return;
    }
    load_key_bindings();
    Text unknown;
    int count = 0;
    for (const auto& [key, command] : config::load_keys()) {
        if (!commands().contains(command) && ++count <= 5) {
            unknown += (unknown.empty() ? U"" : U", ") + unicode::from_utf8(command);
        }
    }
    if (count > 0) {
        message(say("Unknown commands in key bindings: %s", unknown), true);
    } else {
        message(say("Key bindings applied"));
    }
}

void Editor::cmd_settings_file() {
    if (!config::problem("config.json")) {
        config_.save();
    }
    open_path(config::file("config.json"));
}

void Editor::cmd_keybindings() {
    const path file = config::file("keys.json");
    if (!paths::find(file)) {
        std::string names;
        for (const auto& [name, command] : commands()) {
            names += (names.empty() ? "" : ", ") + name;
        }
        Json::Object data{
            {U"_help", unicode::from_utf8("Key: command. Keys look like C-s (Ctrl+S), M-x (Alt+X), S-F7 "
                                          "(Shift+F7), C-M-Up. Save this file (F2) to apply. "
                                          "Available commands: " +
                                          names)}};
        for (const auto& [key, command] : bindings_) {
            data.emplace_back(unicode::from_utf8(key), unicode::from_utf8(command));
        }
        config::save("keys.json", data);
    }
    open_path(file);
    message(say("Edit the bindings and save (F2) to apply"));
}

// ------------------------------------------------------------ windows
void Editor::cmd_next_doc() {
    show_text(texts_[(index_of(text()) + 1) % texts_.size()]);
}
void Editor::cmd_prev_doc() {
    show_text(texts_[(index_of(text()) + texts_.size() - 1) % texts_.size()]);
}

void Editor::cmd_window_list() {
    Ui::List list{say("Windows"), {}};
    for (const TextPtr& text : texts_) {
        const Buffer& buffer = text->doc.buffer;
        list.items.push_back(say("%2d  ", list.items.size() + 1) + (buffer.modified() ? U"* " : U"  ") +
                             (buffer.path.empty() ? text->name() : paths::to_text(buffer.path)));
    }
    list.selected = static_cast<Index>(index_of(text()));
    if (const auto i = ui_.choose(list)) {
        show_text(texts_[static_cast<size_t>(*i)]);
    }
}

void Editor::cmd_split() {
    if (panes_.size() > 1) {
        panes_ = {Pane(pane())};
        active_ = 0;
        return;
    }
    const TextPtr other = texts_[(index_of(text()) + 1) % texts_.size()];
    Pane half;
    half.text = other;
    half.top = other == text() ? pane().top : other->top;
    half.left = other == text() ? pane().left : other->left;
    panes_.push_back(half);
    active_ = 1;
}

void Editor::cmd_other_pane() {
    if (panes_.size() > 1) {
        active_ = 1 - active_;
    } else {
        message(say("Screen is not split (Ctrl+\\)"));
    }
}

// ------------------------------------------------------------ bookmarks
void Editor::cmd_toggle_bookmark() {
    Marks& marks = doc().buffer.marks;
    const Index row = doc().cursor().row;
    const auto it = std::lower_bound(marks.begin(), marks.end(), row);
    if (it != marks.end() && *it == row) {
        marks.erase(it);
        message(say("Bookmark removed"));
    } else {
        marks.insert(it, row);
        message(say("Bookmark set on line %d", row + 1));
    }
}

void Editor::jump_to_bookmark(int direction) {
    const Marks& marks = doc().buffer.marks;
    if (marks.empty()) {
        message(say("No bookmarks (Ctrl+F2 sets one)"));
        return;
    }
    const Index row = doc().cursor().row;
    Index target = 0;
    if (direction > 0) {
        const auto next = std::upper_bound(marks.begin(), marks.end(), row);
        target = next == marks.end() ? marks.front() : *next;
    } else {
        const auto next = std::lower_bound(marks.begin(), marks.end(), row);
        target = next == marks.begin() ? marks.back() : *(next - 1);
    }
    doc().clear_selection();
    doc().set_cursor({target, 0});
}

void Editor::cmd_next_bookmark() {
    jump_to_bookmark(1);
}
void Editor::cmd_prev_bookmark() {
    jump_to_bookmark(-1);
}

void Editor::cmd_bookmark_list() {
    Ui::List list{say("Bookmarks"), {}};
    list.filter = true;
    std::vector<std::pair<TextPtr, Index>> targets;
    for (const TextPtr& text : texts_) {
        for (const Index row : text->doc.buffer.marks) {
            if (row < text->doc.buffer.size()) {
                list.items.push_back(text->name() + say(":%d  ", row + 1) +
                                     first_letters(textutil::strip(text->doc.buffer.line(row)), 60));
                targets.emplace_back(text, row);
            }
        }
    }
    if (targets.empty()) {
        message(say("No bookmarks (Ctrl+F2 sets one)"));
        return;
    }
    if (const auto i = ui_.choose(list)) {
        const auto& [text, row] = targets[static_cast<size_t>(*i)];
        show_text(text);
        text->doc.clear_selection();
        text->doc.set_cursor({row, 0});
    }
}

void Editor::cmd_clear_bookmarks() {
    doc().buffer.marks.clear();
    message(say("Bookmarks cleared"));
}

// ------------------------------------------------------------ macros
namespace {

Json to_json(const Event& event) {
    if (event.kind == Event::Kind::paste) {
        return Json::Array{Text(U"Paste"), event.text};
    }
    return unicode::from_utf8(event.key);
}

std::optional<Event> to_event(const Json& value) {
    Event event;
    if (const Json::Array* pair = value.array();
        pair != nullptr && pair->size() == 2 && (*pair)[1].string() != nullptr) {
        event.kind = Event::Kind::paste;
        event.text = *(*pair)[1].string();
        return event;
    }
    if (const Text* key = value.string(); key != nullptr && !key->empty()) {
        event.key = unicode::to_utf8(*key);
        event.character = key->size() == 1 ? (*key)[0] : U'\0';
        return event;
    }
    return std::nullopt;
}

}  // namespace

void Editor::cmd_macro_record() {
    if (!recording_) {
        if (!keyboard_.playing()) {
            recording_.emplace();
            recorded_secret_ = false;
            message(say("Recording macro... Alt+M stops"));
        }
        return;
    }
    std::vector<Event> keys = std::move(*recording_);
    recording_.reset();
    keys.resize(std::min(keys.size(), recorded_before_));  // without the keys of this command
    std::erase_if(keys, [&](const Event& event) {
        const auto bound = bindings_.find(event.key);
        return event.kind == Event::Kind::key && bound != bindings_.end() &&
               (bound->second == "macro_record" || bound->second == "macro_play" ||
                bound->second == "macro_play_n");
    });
    message(say("Macro recorded: %d keys (Alt+P plays)", keys.size()));
    if (recorded_secret_) {
        secret_macro_ = std::move(keys);
        return;
    }
    secret_macro_.reset();
    Json::Array saved;
    for (const Event& event : keys) {
        saved.push_back(to_json(event));
    }
    state_.set_macro(std::move(saved));
}

void Editor::play_macro(int times) {
    if (recording_) {
        message(say("Stop recording first (Alt+M)"), true);
        return;
    }
    if (keyboard_.playing()) {
        return;
    }
    std::vector<Event> keys;
    if (secret_macro_) {
        keys = *secret_macro_;
    } else if (const Json::Array* saved = state_.macro().array()) {
        for (const Json& value : *saved) {
            if (const auto event = to_event(value)) {
                keys.push_back(*event);
            }
        }
    }
    if (keys.empty()) {
        message(say("No macro recorded (Alt+M starts recording)"));
        return;
    }
    keyboard_.play(keys, times);
}

void Editor::stop_macro(const Text& text) {
    keyboard_.stop_macro();
    message(text, true);
}

void Editor::cmd_macro_play() {
    play_macro(1);
}

void Editor::cmd_macro_play_n() {
    if (const auto times = ask_number(say("Play macro"), say("How many times?"), 10, 1, 100000)) {
        play_macro(*times);
    }
}

// ------------------------------------------------------------ the journal
// Files by the day they were saved on; Enter opens one again.
void Editor::cmd_journal() {
    Index selected = 0;
    while (true) {
        const std::vector<journal::Entry> entries = journal::entries();
        if (entries.empty()) {
            message(say("The journal is empty: files appear here when you save them"));
            return;
        }
        Ui::List list{say("Journal of files"), {}};
        list.selected = selected;
        list.hint = say("Enter - open   Del - clear   Type a date or a name");
        list.filter = list.can_delete = true;
        const int width = ui_.screen().size().cols - 8;
        const std::vector<Text> days = textutil::split_words(say("Mo Tu We Th Fr Sa Su"));
        std::map<Text, bool> exists;
        for (const journal::Entry& entry : entries) {
            if (!exists.contains(entry.path)) {
                const auto found = paths::find(paths::from_text(entry.path));
                exists[entry.path] = found && !found->folder;
            }
            const std::string date = entry.day.substr(8, 2) + "." + entry.day.substr(5, 2) + ".";
            const std::string full_date = date + entry.day.substr(0, 4);
            Text when = unicode::from_utf8(width >= 60 ? full_date : date.substr(0, 5) + " " + entry.last);
            if (width >= 60) {
                std::tm day{};
                day.tm_year = std::atoi(entry.day.substr(0, 4).c_str()) - 1900;
                day.tm_mon = std::atoi(entry.day.substr(5, 2).c_str()) - 1;
                day.tm_mday = std::atoi(entry.day.substr(8, 2).c_str());
                day.tm_hour = 12;
                const std::tm wanted = day;
                // There may be no such date if the line was edited by hand
                if (std::mktime(&day) != -1 && day.tm_mon == wanted.tm_mon && day.tm_mday == wanted.tm_mday) {
                    when += U" " + days[static_cast<size_t>((day.tm_wday + 6) % 7)];
                }
                std::string time = entry.first == entry.last ? entry.first : entry.first + "-" + entry.last;
                time.resize(11, ' ');
                when += unicode::from_utf8("  " + time);
            }
            const Text gone = exists[entry.path] ? Text() : U"  " + say("(no file)");
            const Text name = paths::shorten_home(entry.path);
            const Index room =
                std::max<Index>(6, width - textutil::display_width(when) - 2 - textutil::display_width(gone));
            list.items.push_back(when + U"  " + clip_start(name, room) + gone);
            list.full.push_back(unicode::from_utf8(full_date) + U"  " + name + gone);
        }
        const auto choice = ui_.choose_or_delete(list);
        if (!choice) {
            return;
        }
        const journal::Entry& entry = entries[static_cast<size_t>(choice->index)];
        if (!choice->erase) {
            if (exists[entry.path]) {
                open_path(paths::from_text(entry.path));
            } else {
                message(say("File not found: %s", entry.path), true);
            }
            return;
        }
        selected = choice->index;
        const std::string day =
            entry.day.substr(8, 2) + "." + entry.day.substr(5, 2) + "." + entry.day.substr(0, 4);
        const int answer =
            ui_.ask({say("Clear the journal"),
                     say("What should be deleted from the journal?\nThe files themselves stay."),
                     {say("&Day %s", day), say("&All"), say("&Cancel")},
                     2});
        if (answer == 0 || answer == 1) {
            delete_journal(answer == 0 ? std::optional(entry.day) : std::nullopt);
        }
    }
}

void Editor::delete_journal(const std::optional<std::string>& day) {
    try {
        journal::clear(day);
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), say("Cannot clear the journal:\n%s", error.code().message()), true);
    }
}

// ------------------------------------------------------------ help
void Editor::cmd_help() {
    ui_.view_text(say("Help - keys (Esc - close)"), unicode::from_utf8(help_text(language())));
}

void Editor::cmd_about() {
    const auto rows = sysinfo::rows(terminal_, ui_.screen().size());
    Index width = 0;
    for (const auto& [name, value] : rows) {
        width = std::max(width, textutil::display_width(name) + 2);
    }
    Text text = Text(U"Dornix Editor (ded) ") + unicode::from_utf8(DED_VERSION) + U"\n\n" +
                say("System information:") + U"\n";
    for (const auto& [name, value] : rows) {
        const Index padding = width - textutil::display_width(name);
        text += U"  " + name + Text(static_cast<size_t>(padding), U' ') + value + U"\n";
    }
    ui_.view_text(say("About Dornix Editor"),
                  text + U"\n" + say("Settings: %s", paths::to_text(config::folder())));
}

void Editor::cmd_menu() {
    run_menu(0);
}

}  // namespace ded
