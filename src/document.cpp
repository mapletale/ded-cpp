// Moving, selecting, typing and whole lines. The rest is in document_text.cpp.
#include "document.h"

#include <algorithm>
#include <numeric>

#include "document_step.h"
#include "unicode.h"

namespace ded {
namespace {

constexpr size_t kSpotLimit = 20;
constexpr size_t kManyRows = 1000;
constexpr TextView kOpening = U"([{<«";
constexpr TextView kClosing = U")]}>»";

Text spaces(Index count) {
    return Text(static_cast<size_t>(std::max<Index>(count, 0)), U' ');
}

}  // namespace

// ================================================================ steps of undo
Document::Step::Step(Document& document, EditKind kind)
    : document_(document), edits_(document.buffer.edit_count()), inner_(document.in_step_) {
    if (inner_) {
        return;
    }
    document.in_step_ = true;
    if (document.anchor_ && !document.has_selection()) {
        document.clear_selection();
    }
    document.buffer.begin(kind, document.cursor_);
}

Document::Step::~Step() {
    Document& d = document_;
    const auto fit = [&](Position at) {
        at.row = std::clamp<Index>(at.row, 0, d.buffer.size() - 1);
        at.col = std::clamp<Index>(at.col, 0, d.buffer.length(at.row));
        return at;
    };
    if (fit(d.cursor_) != d.cursor_) {
        d.set_cursor(d.cursor_);
    }
    if (d.anchor_) {
        d.anchor_ = fit(*d.anchor_);
    }
    if (inner_) {
        return;
    }
    d.in_step_ = false;
    d.buffer.end(d.cursor_);
    if (d.buffer.edit_count() != edits_) {
        d.remember_spot();
    }
}

void Document::remember_spot() {
    auto& spots = buffer.spots;
    const auto near = [&](const Position& spot) { return std::abs(spot.row - cursor_.row) <= 1; };
    if (!spots.empty() && near(spots.back())) {
        spots.back() = cursor_;
        return;
    }
    std::erase_if(spots, near);
    spots.push_back(cursor_);
    if (spots.size() > kSpotLimit) {
        spots.erase(spots.begin());
    }
}

// ================================================================ the cursor
Index Document::cursor_x() const {
    return textutil::col_to_x(*buffer.shared_line(cursor_.row), cursor_.col, tabs());
}

Index Document::virtual_x() const {
    return column_ && anchor_ ? std::max(wanted_x_, cursor_x()) : cursor_x();
}

void Document::set_cursor(Position to) {
    cursor_.row = std::clamp<Index>(to.row, 0, buffer.size() - 1);
    cursor_.col = std::clamp<Index>(to.col, 0, buffer.length(cursor_.row));
    remember_column();
}

void Document::move_left() {
    if (cursor_.col > 0) {
        --cursor_.col;
        while (cursor_.col > 0 && unicode::width(buffer.at(cursor_)) == 0) {
            --cursor_.col;
        }
    } else if (const Index row = previous_row(cursor_.row); row >= 0) {
        place(row, buffer.length(row));
    }
    remember_column();
}

void Document::move_right() {
    if (cursor_.col < buffer.length(cursor_.row)) {
        ++cursor_.col;
        while (cursor_.col < buffer.length(cursor_.row) && unicode::width(buffer.at(cursor_)) == 0) {
            ++cursor_.col;
        }
    } else if (const Index row = next_row(cursor_.row); row >= 0) {
        place(row, 0);
    }
    remember_column();
}

void Document::move_vertically(Index rows) {
    const Index row = step_rows(cursor_.row, rows);
    if (row == cursor_.row && rows != 0) {
        // on the first or the last line go to its start or end
        set_cursor({row, rows < 0 ? 0 : buffer.length(row)});
        return;
    }
    cursor_.row = row;
    cursor_.col = textutil::x_to_col(*buffer.shared_line(cursor_.row), wanted_x_, tabs());
}

void Document::move_home() {
    const Index indent = std::ssize(textutil::leading_space(line()));
    cursor_.col = cursor_.col == indent ? 0 : indent;
    remember_column();
}

void Document::move_end() {
    cursor_.col = buffer.length(cursor_.row);
    remember_column();
}

void Document::move_word_left() {
    const Index above = previous_row(cursor_.row);
    if (cursor_.col == 0 && above >= 0) {
        place(above, buffer.length(above));
    } else {
        cursor_.col = textutil::word_left(*buffer.shared_line(cursor_.row), cursor_.col);
    }
    remember_column();
}

void Document::move_word_right() {
    const Index below = next_row(cursor_.row);
    if (cursor_.col >= buffer.length(cursor_.row) && below >= 0) {
        place(below, 0);
    } else {
        cursor_.col = textutil::word_right(*buffer.shared_line(cursor_.row), cursor_.col);
    }
    remember_column();
}

void Document::move_to_start() {
    set_cursor({shown_ends().first, 0});
}

void Document::move_to_end() {
    const Index last = shown_ends().second;
    set_cursor({last, buffer.length(last)});
}

void Document::move_paragraph(int direction) {
    const auto step = [&](Index row) { return direction > 0 ? next_row(row) : previous_row(row); };
    Index row = step(cursor_.row);
    while (row >= 0 && textutil::is_blank(buffer.line(row))) {
        row = step(row);
    }
    while (row >= 0 && !textutil::is_blank(buffer.line(row))) {
        row = step(row);
    }
    if (row < 0) {
        row = direction > 0 ? shown_ends().second : shown_ends().first;
    }
    set_cursor({row, 0});
}

void Document::go_to_line(Index number) {
    clear_selection();
    set_cursor({number - 1, 0});
}

void Document::move_virtually(Index columns) {
    set_virtual_x(wanted_x_ + columns);
}

void Document::set_virtual_x(Index x) {
    wanted_x_ = std::max<Index>(0, x);
    cursor_.col = textutil::x_to_col(*buffer.shared_line(cursor_.row), wanted_x_, tabs());
}

bool Document::match_bracket() {
    Index col = cursor_.col;
    const auto is_bracket = [&](Index i) {
        return i >= 0 && i < buffer.length(cursor_.row) &&
               (kOpening.find(buffer.at({cursor_.row, i})) != TextView::npos ||
                kClosing.find(buffer.at({cursor_.row, i})) != TextView::npos);
    };
    if (!is_bracket(col) && !is_bracket(--col)) {
        return false;
    }
    const char32_t mine = buffer.at({cursor_.row, col});
    const size_t opening = kOpening.find(mine);
    const Index step = opening != TextView::npos ? 1 : -1;
    const char32_t other = step > 0 ? kClosing[opening] : kOpening[kClosing.find(mine)];
    Index depth = 0;
    for (Index row = cursor_.row; row >= 0 && row < buffer.size();) {
        const Text& text = buffer.line(row);
        for (; col >= 0 && col < std::ssize(text); col += step) {
            if (text[col] == mine) {
                ++depth;
            } else if (text[col] == other && --depth == 0) {
                set_cursor({row, col});
                return true;
            }
        }
        row += step;
        if (row >= 0 && row < buffer.size()) {
            col = step > 0 ? 0 : buffer.length(row) - 1;
        }
    }
    return false;
}

// ================================================================ hidden lines
const Rows* Document::hidden() const {
    if (buffer.filter) {
        return &buffer.filter->rows;
    }
    return buffer.folds ? &buffer.folds->rows : nullptr;
}

Index Document::next_row(Index row) const {
    if (const Rows* rows = hidden()) {
        return find_shown(*rows, row + 1);
    }
    return row + 1 < buffer.size() ? row + 1 : -1;
}

Index Document::previous_row(Index row) const {
    const Rows* rows = hidden();
    return rows != nullptr ? find_shown_before(*rows, row) : row - 1;
}

Index Document::step_rows(Index row, Index count) const {
    if (hidden() == nullptr) {
        return std::clamp<Index>(row + count, 0, buffer.size() - 1);
    }
    for (Index i = 0; i < std::abs(count); ++i) {
        const Index next = count > 0 ? next_row(row) : previous_row(row);
        if (next < 0) {
            break;
        }
        row = next;
    }
    return row;
}

std::vector<Index> Document::shown_rows(Index first, Index last) const {
    std::vector<Index> out;
    for (Index row = first; row <= last; ++row) {
        if (!buffer.filter || buffer.filter->rows[row] == 0) {
            out.push_back(row);
        }
    }
    return out;
}

std::pair<Index, Index> Document::shown_ends() const {
    const Rows* rows = hidden();
    const Index first = rows != nullptr ? find_shown(*rows, 0) : -1;
    return first < 0 ? std::pair<Index, Index>(0, buffer.size() - 1)
                     : std::pair(first, find_shown_before(*rows, std::ssize(*rows)));
}

// Move the cursor off a hidden line, to the nearest shown one.
void Document::snap() {
    const Rows* rows = hidden();
    if (rows == nullptr || (*rows)[cursor_.row] == 0) {
        return;
    }
    Index row = buffer.filter ? next_row(cursor_.row) : -1;
    if (row < 0) {
        row = previous_row(cursor_.row);
    }
    if (row >= 0) {
        set_cursor({row, buffer.filter ? cursor_.col : 0});
    }
}

void Document::reveal() {
    if (!buffer.filter) {
        open_fold();
    } else if (buffer.filter->rows[static_cast<size_t>(cursor_.row)] != 0) {
        buffer.filter->reveal(cursor_.row);
        drop_empty_folds();
    }
}

void Document::open_fold() {
    if (buffer.folds && buffer.folds->rows[static_cast<size_t>(cursor_.row)] != 0) {
        buffer.folds->reveal(cursor_.row);
        drop_empty_folds();
    }
}

Index Document::filter_lines(const Pattern& pattern, bool without) {
    Rows rows;
    rows.reserve(static_cast<size_t>(buffer.size()));
    for (const Text& text : buffer.lines()) {
        rows.push_back(pattern.search(text).has_value() == without ? 1 : 0);
    }
    const auto count = static_cast<Index>(std::count(rows.begin(), rows.end(), uint8_t{0}));
    if (count != 0) {
        buffer.filter.emplace(std::move(rows));
        clear_selection();
        buffer.close_group();
        snap();
    }
    return count;
}

void Document::show_all() {
    buffer.filter.reset();
    open_fold();
}

void Document::drop_empty_folds() {
    if (buffer.folds && !has_hidden(buffer.folds->rows)) {
        buffer.folds.reset();
    }
}

bool Document::is_folded(Index row) const {
    return !buffer.filter && buffer.folds && buffer.folds->folded(row);
}

Index Document::unit_end(Index row) const {
    return is_folded(row) ? buffer.folds->end(row) : row;
}

bool Document::unfold(Index row) {
    if (!is_folded(row)) {
        return false;
    }
    buffer.folds->unfold(row);
    drop_empty_folds();
    return true;
}

FoldResult Document::toggle_fold() {
    if (unfold(cursor_.row)) {
        return FoldResult::unfolded;
    }
    const auto section = outline::section_at(buffer.lines(), cursor_.row, outline_style, tabs());
    if (!section) {
        return FoldResult::none;
    }
    if (!buffer.folds) {
        buffer.folds.emplace(Rows(static_cast<size_t>(buffer.size())));
    }
    if (!buffer.folds->fold(section->heading, section->last)) {
        return FoldResult::none;
    }
    clear_selection();
    if (cursor_.row != section->heading) {
        set_cursor({section->heading, 0});
    }
    return FoldResult::folded;
}

Index Document::fold_all() {
    auto sections = outline::sections(buffer.lines(), outline_style, tabs());
    // One title over the whole text: folding it too would leave a single line
    while (sections.size() > 1 && sections[1].heading <= sections[0].last &&
           sections.back().heading <= sections[0].last) {
        sections.erase(sections.begin());
    }
    if (!sections.empty()) {
        buffer.folds.emplace(outline::fold_rows(sections, buffer.size()));
        clear_selection();
        snap();
    }
    return std::ssize(sections);
}

// ================================================================ the selection
bool Document::has_selection() const {
    return anchor_ && (*anchor_ != cursor_ || (column_ && anchor_x_ != virtual_x()));
}

void Document::clear_selection() {
    anchor_.reset();
    column_ = false;
}

void Document::start_selection(bool column) {
    if (!anchor_) {
        anchor_ = cursor_;
        wanted_x_ = anchor_x_ = cursor_x();
    } else if (column && !column_) {
        anchor_x_ = textutil::col_to_x(buffer.line(anchor_->row), anchor_->col, tabs());
        remember_column();
    }
    column_ = column;
}

void Document::select(Position from, Position to) {
    anchor_ = from;
    column_ = false;
    set_cursor(to);
}

void Document::select_all() {
    const auto [first, last] = buffer.filter ? shown_ends() : std::pair<Index, Index>(0, buffer.size() - 1);
    select({first, 0}, {last, buffer.length(last)});
}

void Document::select_word() {
    const auto word = textutil::word_bounds(line(), cursor_.col);
    if (word.begin != word.end) {
        select({cursor_.row, word.begin}, {cursor_.row, word.end});
    }
}

void Document::select_line() {
    const Index below = next_row(cursor_.row);
    const Position end = below >= 0 ? Position{below, 0} : Position{cursor_.row, buffer.length(cursor_.row)};
    select({cursor_.row, 0}, end);
}

std::pair<Position, Position> Document::selection_range() const {
    return std::minmax(*anchor_, cursor_);
}

Document::Rectangle Document::rectangle() const {
    const auto [top, bottom] = std::minmax(anchor_->row, cursor_.row);
    const Index x = virtual_x();
    return {top, bottom, std::min(anchor_x_, x), std::max(anchor_x_, x)};
}

textutil::Range Document::columns(Index row, Index x1, Index x2) const {
    const Text& text = buffer.line(row);
    return {textutil::x_to_col(text, x1, tabs()), textutil::x_to_col(text, x2, tabs())};
}

PackedText Document::packed_selection() const {
    if (!has_selection()) {
        return {};
    }
    std::vector<Text> out;
    if (column_) {
        const Rectangle r = rectangle();
        for (const Index row : shown_rows(r.top, r.bottom)) {
            const auto [begin, end] = columns(row, r.left, r.right);
            Text piece = buffer.get_text({row, begin}, {row, end});
            piece += spaces(r.right - r.left - textutil::display_width(piece, tabs()));
            out.push_back(std::move(piece));
        }
        return PackedText(textutil::join(out, U"\n"));
    }
    const auto [from, to] = selection_range();
    if (!buffer.filter || from.row == to.row) {
        return buffer.packed_text(from, to);
    }
    for (const Index row : shown_rows(from.row, to.row)) {
        out.push_back(buffer.line(row));
    }
    if (!out.empty()) {
        out.back().resize(std::min(out.back().size(), static_cast<size_t>(to.col)));
        out.front().erase(0, static_cast<size_t>(from.col));
    }
    return PackedText(textutil::join(out, U"\n"));
}

Document::Size Document::selection_size() const {
    if (column_ || buffer.filter) {
        const Text text = selection_text();
        return {static_cast<Index>(std::count(text.begin(), text.end(), U'\n')) + 1, std::ssize(text)};
    }
    // Without building the text: the status line asks after every key, and it may be the whole file
    const auto [from, to] = selection_range();
    Index characters = to.row - from.row - from.col + to.col;
    for (Index row = from.row; row < to.row; ++row) {
        characters += buffer.length(row);
    }
    return {to.row - from.row + 1, characters};
}

std::pair<Index, Index> Document::selected_lines() const {
    if (!has_selection()) {
        return {cursor_.row, cursor_.row};
    }
    const auto [from, to] = selection_range();
    const bool nothing_of_last = to.row > from.row && to.col == 0 && !column_;
    return {from.row, nothing_of_last ? to.row - 1 : to.row};
}

std::pair<Index, Index> Document::selected_unit() const {
    const auto [first, last] = selected_lines();
    return {first, unit_end(last)};
}

std::map<Index, textutil::Range> Document::selected_spans() const {
    std::map<Index, textutil::Range> out;
    if (column_) {
        const Rectangle r = rectangle();
        for (Index row = r.top; row <= r.bottom; ++row) {
            out.emplace(row, columns(row, r.left, r.right));
        }
        return out;
    }
    const auto [from, to] = selection_range();
    const auto [first, last] = selected_lines();
    for (Index row = first; row <= last; ++row) {
        out.emplace(row, textutil::Range{row == from.row ? from.col : 0,
                                         row == to.row ? to.col : buffer.length(row)});
    }
    return out;
}

// ================================================================ removing the selection
void Document::to_trash(PackedText text, Trash::Kind kind, Index row) const {
    if (settings_->trash != nullptr) {
        const std::u8string name = buffer.path.filename().u8string();
        settings_->trash->add(std::move(text), kind,
                              std::string(name.begin(), name.end()) + ":" + std::to_string(row + 1));
    }
}

bool Document::remove_selection(bool keep_in_trash) {
    if (!has_selection()) {
        clear_selection();
        return false;
    }
    if (keep_in_trash && settings_->trash != nullptr) {
        to_trash(packed_selection(), column_ ? Trash::Kind::column : Trash::Kind::block,
                 std::min(anchor_->row, cursor_.row));
    }
    if (column_) {
        const Rectangle r = rectangle();
        std::optional<Index> col;
        for (const Index row : shown_rows(r.top, r.bottom)) {
            const auto [begin, end] = columns(row, r.left, r.right);
            col = col.value_or(begin);
            buffer.erase({row, begin}, {row, end});
        }
        clear_selection();
        set_cursor({r.top, col.value_or(0)});
        return true;
    }
    const auto [from, to] = selection_range();
    if (buffer.filter && std::ssize(shown_rows(from.row, to.row)) != to.row - from.row + 1) {
        remove_shown(from, to);
        return true;
    }
    buffer.erase(from, to);
    clear_selection();
    set_cursor(from);
    return true;
}

// Delete a block with hidden lines inside: those stay, so the first and the last line of the block
// are not joined.
void Document::remove_shown(Position from, Position to) {
    clear_selection();
    const auto rows = shown_rows(from.col == 0 ? from.row : from.row + 1, to.row - 1);
    buffer.erase({to.row, 0}, to);
    remove_rows(rows);
    if (from.col != 0) {
        buffer.erase(from, {from.row, buffer.length(from.row)});
        set_cursor(from);
    } else {
        set_cursor({to.row - std::ssize(rows), 0});
    }
}

// Delete whole lines given by number, in runs of neighbours.
void Document::remove_rows(const std::vector<Index>& rows) {
    if (rows.size() > kManyRows) {
        // Moving a long text up line by line is slow: rebuild this part at once
        const Index first = rows.front();
        const Index last = rows.back();
        std::vector<Text> kept;
        Rows flags;
        auto gone = rows.begin();
        for (Index row = first; row <= last; ++row) {
            if (*gone == row) {
                ++gone;
            } else {
                kept.push_back(buffer.line(row));
                flags.push_back(buffer.filter ? buffer.filter->rows[row] : uint8_t{0});
            }
        }
        const Text block = textutil::join(kept, U"\n");
        if (last + 1 < buffer.size()) {
            buffer.erase({first, 0}, {last + 1, 0});
            if (!kept.empty()) {
                buffer.insert({first, 0}, block + U"\n");
            }
        } else {
            buffer.replace({first, 0}, {last, buffer.length(last)}, block);
        }
        if (buffer.filter) {
            std::copy(flags.begin(), flags.end(), buffer.filter->rows.begin() + first);
        }
        return;
    }
    for (size_t end = rows.size(); end > 0;) {
        size_t begin = end - 1;
        while (begin > 0 && rows[begin - 1] == rows[begin] - 1) {
            --begin;
        }
        const Index first = rows[begin];
        const Index last = rows[end - 1];
        if (last + 1 < buffer.size()) {
            buffer.erase({first, 0}, {last + 1, 0});
        } else if (first > 0) {
            buffer.erase({first - 1, buffer.length(first - 1)}, {last, buffer.length(last)});
        } else {
            buffer.erase({0, 0}, {last, buffer.length(last)});
        }
        end = begin;
    }
}

void Document::erase_selection(bool to_trash) {
    const Step step(*this);
    remove_selection(to_trash);
}

// ================================================================ typing
void Document::insert_text(TextView text, EditKind kind) {
    const Step step(*this, kind);
    remove_selection();
    cursor_ = buffer.insert(cursor_, text);
    remember_column();
}

void Document::insert_lines(TextView lines) {
    const Step step(*this, EditKind::paste);
    const Index col = cursor_.col;
    buffer.insert({cursor_.row, 0}, lines);
    set_cursor({cursor_.row + std::count(lines.begin(), lines.end(), U'\n'), col});
}

void Document::replace_range(Position from, Position to, TextView text) {
    const Step step(*this);
    clear_selection();
    set_cursor(buffer.replace(from, to, text));
}

void Document::in_one_step(const std::function<void()>& edits) {
    const Step step(*this);
    edits();
}

void Document::type(char32_t ch) {
    const bool space = ch == U' ' || ch == U'\t';
    const Step step(*this, space ? EditKind::space : EditKind::type);
    const bool replaced = remove_selection();
    if (overwrite && !replaced && cursor_.col < buffer.length(cursor_.row)) {
        buffer.erase(cursor_, {cursor_.row, cursor_.col + 1});
    }
    cursor_ = buffer.insert(cursor_, TextView(&ch, 1));
    if (settings_->auto_wrap && !space) {
        wrap_while_typing();
    }
    remember_column();
}

void Document::wrap_while_typing() {
    const Index margin = settings_->right_margin;
    const Text text = line();
    if (textutil::display_width(text, tabs()) <= margin) {
        return;
    }
    const Text indent(textutil::leading_space(text));
    const Index limit = textutil::x_to_col(text, margin, tabs());
    const size_t found = text.rfind(U' ', static_cast<size_t>(limit));
    if (found == Text::npos || found <= indent.size()) {
        return;
    }
    const auto space = static_cast<Index>(found);
    Index first = space;  // remove all spaces at the break
    while (first > std::ssize(indent) && text[first - 1] == U' ') {
        --first;
    }
    const Index row = cursor_.row;
    const Index offset = cursor_.col - (space + 1);
    buffer.replace({row, first}, {row, space + 1}, U"\n" + indent);
    if (offset >= 0) {
        place(row + 1, std::ssize(indent) + offset);
    } else {
        cursor_.col = std::min(cursor_.col, first);
    }
}

void Document::newline() {
    const Step step(*this, EditKind::newline);
    remove_selection();
    Text indent;
    if (settings_->auto_indent) {
        indent = textutil::leading_space(line()).substr(0, static_cast<size_t>(cursor_.col));
    }
    // Remove trailing spaces before the break
    const Text old = line();
    Index col = cursor_.col;
    while (col > std::ssize(indent) && col > 0 &&
           (old[static_cast<size_t>(col) - 1] == U' ' || old[static_cast<size_t>(col) - 1] == U'\t')) {
        --col;
    }
    if (col < cursor_.col && !textutil::is_blank(TextView(old).substr(0, static_cast<size_t>(col)))) {
        buffer.erase({cursor_.row, col}, cursor_);
        cursor_.col = col;
    }
    cursor_ = buffer.insert(cursor_, U"\n" + indent);
    remember_column();
}

void Document::tab() {
    const auto [first, last] = selected_lines();
    if (first != last) {
        indent(1);
        return;
    }
    const Step step(*this, EditKind::space);
    remove_selection();
    const int width = settings_->tab_width;
    cursor_ =
        buffer.insert(cursor_, settings_->expand_tabs ? spaces(width - cursor_x() % width) : Text(U"\t"));
    remember_column();
}

// The filter hides the line next to the cursor line: do not join with it.
bool Document::is_hidden_beside(int direction) {
    const Index row = cursor_.row + direction;
    blocked_ =
        buffer.filter && !has_selection() && row >= 0 && row < buffer.size() && buffer.filter->rows[row] != 0;
    return blocked_;
}

void Document::backspace() {
    if (cursor_.col == 0 && is_hidden_beside(-1)) {
        return;
    }
    blocked_ = false;
    const Step step(*this, EditKind::backspace);
    if (remove_selection()) {
        // that is all
    } else if (cursor_.col > 0) {
        Index col = cursor_.col - 1;
        const Text before = line().substr(0, static_cast<size_t>(cursor_.col));
        if (settings_->expand_tabs && before.find_first_not_of(U' ') == TextView::npos) {
            col = col / settings_->tab_width * settings_->tab_width;  // to the previous tab stop
        } else {
            while (col > 0 && unicode::width(buffer.at({cursor_.row, col})) == 0) {
                --col;
            }
        }
        buffer.erase({cursor_.row, col}, cursor_);
        cursor_.col = col;
    } else if (cursor_.row > 0) {
        const Position end{cursor_.row - 1, buffer.length(cursor_.row - 1)};
        buffer.erase(end, cursor_);
        cursor_ = end;
    }
    remember_column();
}

void Document::erase_right() {
    const Index size = buffer.length(cursor_.row);
    if (cursor_.col == size && is_hidden_beside(1)) {
        return;
    }
    blocked_ = false;
    const Step step(*this, EditKind::erase);
    if (remove_selection()) {
        return;
    }
    if (cursor_.col < size) {
        Index end = cursor_.col + 1;
        while (end < size && unicode::width(buffer.at({cursor_.row, end})) == 0) {
            ++end;
        }
        buffer.erase(cursor_, {cursor_.row, end});
    } else if (cursor_.row + 1 < buffer.size()) {
        buffer.erase(cursor_, {cursor_.row + 1, 0});
    }
}

void Document::erase_word_left() {
    if (!has_selection() && cursor_.col == 0) {
        buffer.close_group();
        clear_selection();
        backspace();
        return;
    }
    const Step step(*this);
    if (!remove_selection()) {
        const Index col = textutil::word_left(*buffer.shared_line(cursor_.row), cursor_.col);
        buffer.erase({cursor_.row, col}, cursor_);
        cursor_.col = col;
    }
    remember_column();
}

void Document::erase_word_right() {
    if (!has_selection() && cursor_.col >= buffer.length(cursor_.row)) {
        buffer.close_group();
        clear_selection();
        erase_right();
        return;
    }
    const Step step(*this);
    if (!remove_selection()) {
        buffer.erase(cursor_,
                     {cursor_.row, textutil::word_right(*buffer.shared_line(cursor_.row), cursor_.col)});
    }
}

void Document::erase_to_line_end() {
    const Step step(*this);
    clear_selection();
    buffer.erase(cursor_, {cursor_.row, buffer.length(cursor_.row)});
}

// ================================================================ whole lines
Text Document::erase_line(bool keep_in_trash) {
    const Step step(*this);
    const auto [first, last] = selected_unit();
    clear_selection();
    const auto rows = shown_rows(first, last);
    std::vector<Text> taken;
    for (const Index row : rows) {
        taken.push_back(buffer.line(row));
    }
    Text text = textutil::join(taken, U"\n");
    if (keep_in_trash) {
        to_trash(PackedText(text), Trash::Kind::lines, first);
    }
    Index row = first;
    if (std::ssize(rows) < last - first + 1) {
        remove_rows(rows);
    } else if (last + 1 < buffer.size()) {
        buffer.erase({first, 0}, {last + 1, 0});
    } else if (first > 0) {
        buffer.erase({first - 1, buffer.length(first - 1)}, {last, buffer.length(last)});
        --row;
    } else {
        buffer.erase({0, 0}, {last, buffer.length(last)});
    }
    const Index wanted = wanted_x_;
    place(std::min(row, buffer.size() - 1), 0);
    const Rows* hidden_rows = hidden();
    const bool moved = hidden_rows != nullptr && (*hidden_rows)[cursor_.row] != 0;
    snap();
    cursor_.col = textutil::x_to_col(*buffer.shared_line(cursor_.row), moved ? wanted_x_ : wanted, tabs());
    return text;
}

std::optional<Rows> Document::fold_part(Index first, Index last) const {
    if (!buffer.folds) {
        return std::nullopt;
    }
    const auto begin = buffer.folds->rows.begin();
    return Rows(begin + first, begin + last + 1);
}

// Lines were moved or copied together with what is folded in them.
void Document::set_fold_part(Index row, const std::optional<Rows>& part) {
    if (part && buffer.folds) {
        std::copy(part->begin(), part->end(), buffer.folds->rows.begin() + row);
    }
}

void Document::duplicate() {
    const Step step(*this);
    if (has_selection() && !column_) {
        buffer.insert(selection_range().second, selection_text());
        return;
    }
    const auto [first, last] = selected_unit();
    const auto rows = shown_rows(first, last);
    const auto folds = fold_part(first, last);
    Text block;
    for (const Index row : rows) {
        block += U'\n';
        block += buffer.line(row);
    }
    buffer.insert({last, buffer.length(last)}, block);
    set_fold_part(last + 1, folds);
    if (std::ssize(rows) < last - first + 1) {
        clear_selection();
        cursor_.row = last + 1;
        return;
    }
    cursor_.row += last - first + 1;
    if (anchor_) {
        anchor_->row += last - first + 1;
    }
}

void Document::move_lines(int direction) {
    const auto [first, last] = selected_unit();
    const bool up = direction < 0;
    if (up ? first == 0 : last + 1 >= buffer.size()) {
        return;
    }
    // The neighbour to change places with, possibly a folded section
    const Index other_first = !up ? last + 1 : buffer.folds ? previous_row(first) : first - 1;
    const Index other_last = up ? first - 1 : unit_end(last + 1);
    const Step step(*this);
    const Index size = last - first + 1;
    const Index other_size = other_last - other_first + 1;
    const Index shift = direction * other_size;
    const auto fold_mine = fold_part(first, last);
    const auto fold_other = fold_part(other_first, other_last);
    const Index top = std::min(first, other_first);
    const Index bottom = std::max(last, other_last);

    Marks marks = buffer.marks;
    for (Index& mark : marks) {
        if (mark >= first && mark <= last) {
            mark += shift;
        } else if (mark >= other_first && mark <= other_last) {
            mark -= direction * size;
        }
    }
    std::sort(marks.begin(), marks.end());

    const Text mine = buffer.get_text({first, 0}, {last, buffer.length(last)});
    const Text other = buffer.get_text({other_first, 0}, {other_last, buffer.length(other_last)});
    buffer.replace({top, 0}, {bottom, buffer.length(bottom)},
                   up ? mine + U"\n" + other : other + U"\n" + mine);
    if (fold_mine && fold_other) {
        set_fold_part(up ? top : top + other_size, fold_mine);
        set_fold_part(up ? top + size : top, fold_other);
    }
    buffer.marks = std::move(marks);
    cursor_.row += shift;
    if (anchor_) {
        anchor_->row += shift;
    }
}

void Document::shift_columns(Index row, Index delta) {
    if (cursor_.row == row) {
        cursor_.col = std::max<Index>(0, cursor_.col + delta);
    }
    if (anchor_ && anchor_->row == row) {
        anchor_->col = std::max<Index>(0, anchor_->col + delta);
    }
}

void Document::indent(int direction) {
    const auto [first, last] = selected_unit();
    const Text unit = settings_->expand_tabs ? spaces(settings_->tab_width) : Text(U"\t");
    const Step step(*this);
    for (const Index row : shown_rows(first, last)) {
        const Text& text = buffer.line(row);
        if (direction > 0) {
            if (!textutil::is_blank(text)) {
                buffer.insert({row, 0}, unit);
                shift_columns(row, std::ssize(unit));
            }
            continue;
        }
        Index count = 1;
        if (!text.starts_with(U'\t')) {
            count = static_cast<Index>(std::min(text.find_first_not_of(U' '), text.size()));
            count = std::min<Index>(count, settings_->tab_width);
        }
        if (count != 0) {
            buffer.erase({row, 0}, {row, count});
            shift_columns(row, -count);
        }
    }
}

Index Document::strip_trailing() {
    const Step step(*this);
    Index count = 0;
    for (const Index row : shown_rows(0, buffer.size() - 1)) {
        const Text& text = buffer.line(row);
        const size_t last = text.find_last_not_of(U" \t");
        const Index end = last == Text::npos ? 0 : static_cast<Index>(last) + 1;
        if (end != std::ssize(text)) {
            buffer.erase({row, end}, {row, std::ssize(text)});
            ++count;
        }
    }
    cursor_.col = std::min(cursor_.col, buffer.length(cursor_.row));
    return count;
}

void Document::sort_lines(bool reverse) {
    auto [first, last] = selected_lines();
    if (first == last) {
        first = 0;
        last = buffer.size() - 1;
        if (last > 0 && buffer.line(last).empty()) {
            --last;  // the last empty line stays
        }
    }
    std::vector<Text> keys;
    for (Index row = first; row <= last; ++row) {
        keys.push_back(unicode::fold_case(buffer.line(row)));
    }
    std::vector<Index> order(keys.size());
    std::iota(order.begin(), order.end(), Index{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](Index a, Index b) { return reverse ? keys[b] < keys[a] : keys[a] < keys[b]; });
    Marks marks;
    std::vector<Text> sorted;
    for (Index i = 0; i < std::ssize(order); ++i) {
        sorted.push_back(buffer.line(first + order[i]));
        if (std::binary_search(buffer.marks.begin(), buffer.marks.end(), first + order[i])) {
            marks.push_back(first + i);  // bookmarks go with their lines
        }
    }
    for (const Index mark : buffer.marks) {
        if (mark < first || mark > last) {
            marks.push_back(mark);
        }
    }
    std::sort(marks.begin(), marks.end());
    const Step step(*this);
    buffer.replace({first, 0}, {last, buffer.length(last)}, textutil::join(sorted, U"\n"));
    buffer.marks = std::move(marks);
    clear_selection();
    set_cursor(cursor_);
}

}  // namespace ded
