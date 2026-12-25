// Commands that change the text of a document: case, formatting, search, drawing.
#include <algorithm>
#include <tuple>

#include "document.h"
#include "document_step.h"
#include "unicode.h"

namespace ded {

Text change_case(TextView text, LetterCase to) {
    switch (to) {
        case LetterCase::upper:
            return unicode::upper(text);
        case LetterCase::lower:
            return unicode::lower(text);
        case LetterCase::swap:
            return unicode::swap_case(text);
        case LetterCase::title: {
            Text out;
            bool inside = false;
            for (const char32_t ch : text) {
                const bool word = unicode::is_word(ch);
                if (word) {
                    out += inside ? unicode::lower({&ch, 1}) : unicode::upper({&ch, 1});
                } else {
                    out += ch;
                }
                inside = word || (inside && (ch == U'\'' || ch == U'’'));  // don't -> Don't
            }
            return out;
        }
        case LetterCase::sentence: {
            Text out;
            bool start = true;
            for (const char32_t ch : unicode::lower(text)) {
                if (start && unicode::is_letter(ch)) {
                    out += unicode::upper({&ch, 1});
                    start = false;
                } else {
                    out += ch;
                }
                start = start || ch == U'.' || ch == U'!' || ch == U'?';
            }
            return out;
        }
    }
    return Text(text);
}

void Document::change_case(LetterCase to) {
    const auto change = [&](Index row, Index begin, Index end) {
        const Text old = buffer.get_text({row, begin}, {row, end});
        const Text fresh = ded::change_case(old, to);
        if (fresh != old) {
            buffer.replace({row, begin}, {row, end}, fresh);
        }
        return std::ssize(fresh) - std::ssize(old);
    };
    if (has_selection() && column_) {
        const Rectangle r = rectangle();
        const Step step(*this);
        for (const Index row : shown_rows(r.top, r.bottom)) {
            const auto [begin, end] = columns(row, r.left, r.right);
            change(row, begin, end);
        }
        return;
    }
    Position from = cursor_;
    Position to_place = cursor_;
    if (has_selection()) {
        std::tie(from, to_place) = selection_range();
    } else {
        const auto word = textutil::word_bounds(line(), cursor_.col);
        if (word.begin == word.end) {
            return;
        }
        from.col = word.begin;
        to_place.col = word.end;
    }
    const auto span = [&](Index row) {
        return textutil::Range{row == from.row ? from.col : 0,
                               row == to_place.row ? to_place.col : buffer.length(row)};
    };
    if (buffer.filter && from.row != to_place.row) {
        const Step step(*this);
        for (const Index row : shown_rows(from.row, to_place.row)) {
            change(row, span(row).begin, span(row).end);
        }
        return;
    }
    // As one text, because a sentence may go on in the next line; written line by line, so that
    // bookmarks and folds stay
    const Text old = buffer.get_text(from, to_place);
    const Text fresh = ded::change_case(old, to);
    if (fresh == old) {
        return;
    }
    const Step step(*this);
    const std::vector<Text> lines = textutil::split_lines(fresh);
    for (Index i = 0; i < std::ssize(lines); ++i) {
        const Index row = from.row + i;
        const auto [begin, end] = span(row);
        if (buffer.get_text({row, begin}, {row, end}) == lines[i]) {
            continue;
        }
        buffer.replace({row, begin}, {row, end}, lines[i]);
        const Index longer = std::ssize(lines[i]) - (end - begin);
        if (row == to_place.row && cursor_ == to_place) {
            cursor_.col += longer;
        } else if (row == to_place.row && anchor_ == to_place) {
            anchor_->col += longer;
        }
    }
}

Index Document::plain_letters() {
    Position from{0, 0};
    Position to{buffer.size() - 1, buffer.length(buffer.size() - 1)};
    if (has_selection() && !column_) {
        std::tie(from, to) = selection_range();
    }
    const Step step(*this);
    Index count = 0;
    for (const Index row : shown_rows(from.row, to.row)) {
        const Position begin{row, row == from.row ? from.col : 0};
        const Position end{row, row == to.row ? to.col : buffer.length(row)};
        Text part = buffer.get_text(begin, end);
        Index changed = 0;
        for (char32_t& ch : part) {
            if (const char32_t plain = textutil::is_styled(ch) ? unicode::plain(ch) : ch; plain != ch) {
                ch = plain;
                ++changed;
            }
        }
        if (changed != 0) {
            buffer.replace(begin, end, part);
            count += changed;
        }
    }
    return count;
}

// Only the part that differs is touched, so bookmarks and the cursor stay with their lines.
void Document::set_text(TextView text) {
    const std::vector<Text> fresh = textutil::split_lines(text);
    const std::vector<Text>& old = buffer.lines();
    const Index old_size = std::ssize(old);
    const Index new_size = std::ssize(fresh);
    const Index common = std::min(old_size, new_size);
    Index head = 0;
    while (head < common && old[head] == fresh[head]) {
        ++head;
    }
    Index tail = 0;
    while (tail < common - head && old[old_size - 1 - tail] == fresh[new_size - 1 - tail]) {
        ++tail;
    }
    if (head == old_size && head == new_size) {
        return;
    }
    // Lines head..old_end become head..new_end
    const Index old_end = old_size - tail;
    const Index new_end = new_size - tail;
    const Index shift = new_end - old_end;
    Marks marks;
    for (const Index mark : buffer.marks) {
        Index place = mark;
        if (mark >= old_end) {
            place += shift;
        } else if (mark >= head) {
            place = std::min(mark, std::max(head, new_end - 1));
        }
        if (place < new_size) {
            marks.push_back(place);
        }
    }
    std::sort(marks.begin(), marks.end());
    marks.erase(std::unique(marks.begin(), marks.end()), marks.end());
    Position at = cursor_;
    if (at.row >= old_end) {
        at.row += shift;
    }
    clear_selection();
    buffer.filter.reset();
    buffer.folds.reset();
    const Step step(*this);
    const Text block =
        textutil::join(std::vector<Text>(fresh.begin() + head, fresh.begin() + new_end), U"\n");
    if (head < old_end && head < new_end) {
        buffer.replace({head, 0}, {old_end - 1, buffer.length(old_end - 1)}, block);
    } else if (head < new_end) {  // only new lines
        if (head < old_size) {
            buffer.insert({head, 0}, block + U"\n");
        } else {
            buffer.insert({head - 1, buffer.length(head - 1)}, U"\n" + block);
        }
    } else if (old_end < old_size) {  // only lines that are gone
        buffer.erase({head, 0}, {old_end, 0});
    } else {
        buffer.erase({head - 1, buffer.length(head - 1)}, {old_end - 1, buffer.length(old_end - 1)});
    }
    buffer.marks = std::move(marks);
    set_cursor(at);
}

void Document::paste_column(TextView text) {
    const Step step(*this, EditKind::paste);
    remove_selection();
    const Index x = cursor_x();
    const Index top = cursor_.row;
    Index row = top;
    for (const Text& part : textutil::split_lines(text)) {
        if (row >= buffer.size()) {
            buffer.insert({row - 1, buffer.length(row - 1)}, U"\n");
        }
        const Index width = textutil::display_width(buffer.line(row), tabs());
        if (width < x) {
            buffer.insert({row, buffer.length(row)}, Text(static_cast<size_t>(x - width), U' '));
        }
        buffer.insert({row, textutil::x_to_col(buffer.line(row), x, tabs())}, part);
        ++row;
    }
    set_cursor({top, textutil::x_to_col(buffer.line(top), x, tabs())});
}

// ================================================================ formatting
// First and last line of the paragraph at the row or after it.
std::optional<textutil::Range> Document::paragraph(Index row) const {
    const auto blank = [&](Index r) { return textutil::is_blank(buffer.line(r)); };
    while (row < buffer.size() && blank(row)) {
        ++row;
    }
    if (row >= buffer.size()) {
        return std::nullopt;
    }
    textutil::Range out{row, row};
    while (out.begin > 0 && !blank(out.begin - 1)) {
        --out.begin;
    }
    while (out.end + 1 < buffer.size() && !blank(out.end + 1)) {
        ++out.end;
    }
    return out;
}

// Returns the last line of the paragraph as it is now.
Index Document::format_lines(Index first, Index last, bool justify) {
    const auto indent_at = [&](Index row) {
        Text out;
        for (const char32_t ch : textutil::leading_space(buffer.line(row))) {
            out.append(ch == U'\t' ? static_cast<size_t>(settings_->tab_width) : 1, U' ');
        }
        return out;
    };
    const Text old = buffer.get_text({first, 0}, {last, buffer.length(last)});
    Text joined = old;
    std::replace(joined.begin(), joined.end(), U'\n', U' ');
    const auto lines =
        textutil::wrap_words(textutil::split_words(joined), settings_->right_margin, indent_at(first),
                             last > first ? indent_at(first + 1) : Text(), justify);
    const Text fresh = textutil::join(lines, U"\n");
    if (fresh != old) {
        buffer.replace({first, 0}, {last, buffer.length(last)}, fresh);
    }
    return first + std::ssize(lines) - 1;
}

void Document::format_paragraph(bool justify) {
    const Step step(*this);
    if (has_selection()) {
        auto [row, end] = selected_lines();
        clear_selection();
        while (const auto found = paragraph(row)) {
            if (found->begin > end) {
                break;
            }
            const Index last = format_lines(found->begin, found->end, justify);
            end += last - found->end;
            row = last + 1;
        }
        set_cursor({std::min(end + 1, buffer.size() - 1), 0});
        return;
    }
    const auto found = paragraph(cursor_.row);
    if (!found) {
        return;
    }
    Index row = format_lines(found->begin, found->end, justify) + 1;
    while (row < buffer.size() && textutil::is_blank(buffer.line(row))) {
        ++row;
    }
    set_cursor({std::min(row, buffer.size() - 1), 0});
}

void Document::format_all(bool justify) {
    select_all();
    format_paragraph(justify);
    clear_selection();
}

void Document::align(Alignment alignment) {
    const auto [first, last] = selected_lines();
    const Index margin = settings_->right_margin;
    const Step step(*this);
    for (const Index row : shown_rows(first, last)) {
        const Text old = buffer.line(row);
        const Text text(textutil::strip(old, U" \t"));
        if (text.empty()) {
            continue;
        }
        const Index room = std::max<Index>(0, margin - textutil::display_width(text, tabs()));
        Text fresh = text;
        if (alignment == Alignment::center) {
            fresh.insert(0, static_cast<size_t>(room / 2), U' ');
        } else if (alignment == Alignment::right) {
            fresh.insert(0, static_cast<size_t>(room), U' ');
        } else if (alignment == Alignment::justify) {
            fresh =
                textutil::justify_words(textutil::split_words(text), margin, textutil::leading_space(old));
        }
        if (fresh != old) {
            buffer.replace({row, 0}, {row, std::ssize(old)}, fresh);
        }
    }
    cursor_.col = std::min(cursor_.col, std::ssize(line()));
    anchor_.reset();
}

// ================================================================ search
Found Document::find(const Pattern& pattern, bool backward, bool wrap) {
    const Index size = buffer.size();
    Position from = cursor_;
    if (has_selection()) {
        from = backward ? selection_range().first : selection_range().second;
    }
    const auto skipped = [&](Index row) { return buffer.filter && buffer.filter->rows[row] != 0; };
    // The line of the cursor comes twice: first the part after it, at the end the part before it
    for (Index i = 0; i <= size; ++i) {
        const Index place = backward ? from.row - i : from.row + i;
        const bool wrapped = place < 0 || place >= size;
        if (wrapped && !wrap) {
            break;
        }
        const Index row = (place + size) % size;
        if (skipped(row)) {
            continue;
        }
        const Text& text = buffer.line(row);
        std::optional<Pattern::Match> best;
        if (backward) {
            const Index limit = i == 0 ? from.col : std::ssize(text) + 1;
            for (auto& match : pattern.find_all(text)) {
                if (match.begin >= limit) {
                    break;
                }
                if (match.end > match.begin) {
                    best = std::move(match);
                }
            }
        } else {
            Index at = i == 0 ? from.col : 0;
            while ((best = pattern.search(text, at)) && best->end == best->begin) {
                at = best->end + 1;
            }
            if (best && i == size && best->begin >= from.col) {
                best.reset();
            }
        }
        if (best) {
            const Position begin{row, best->begin};
            const Position end{row, best->end};
            backward ? select(end, begin) : select(begin, end);
            return wrapped ? Found::wrapped : Found::yes;
        }
    }
    return Found::no;
}

std::optional<Pattern::Match> Document::selected_match(const Pattern& pattern) const {
    if (!has_selection() || column_) {
        return std::nullopt;
    }
    const auto [from, to] = selection_range();
    if (from.row != to.row) {
        return std::nullopt;
    }
    // Against the whole line, so that "look ahead" sees the text after the selection
    auto match = pattern.match_at(buffer.line(from.row), from.col);
    return match && match->end == to.col ? match : std::nullopt;
}

bool Document::replace_current(const Pattern& pattern, const Replacement& replacement) {
    const auto match = selected_match(pattern);
    if (!match) {
        return false;
    }
    const auto [from, to] = selection_range();
    const Text fresh = replacement.expand(buffer.line(from.row), *match);
    const Step step(*this);
    const Position end = buffer.replace(from, to, fresh);
    clear_selection();
    set_cursor(end);
    return true;
}

Index Document::replace_all(const Pattern& pattern, const Replacement& replacement, bool in_selection) {
    std::map<Index, textutil::Range> spans;
    Index first = 0;
    Index last = buffer.size() - 1;
    if (in_selection && has_selection()) {
        spans = selected_spans();
        first = spans.begin()->first;
        last = spans.rbegin()->first;
    }
    // Work everything out before the first edit: a search that fails must not leave half of the work
    struct Change {
        Index row;
        Text text;
    };
    std::vector<Change> changes;
    Index count = 0;
    for (const Index row : shown_rows(first, last)) {
        const Text& old = buffer.line(row);
        const auto span = spans.empty() ? textutil::Range{0, std::ssize(old)} : spans.at(row);
        Text fresh;
        Index at = 0;
        Index here = 0;
        for (const auto& match : pattern.find_all(old, span.begin)) {
            if (match.end <= span.end) {
                fresh += TextView(old).substr(static_cast<size_t>(at), static_cast<size_t>(match.begin - at));
                fresh += replacement.expand(old, match);
                at = match.end;
                ++here;
            }
        }
        fresh += TextView(old).substr(static_cast<size_t>(at));
        if (here != 0 && fresh != old) {
            changes.push_back({row, std::move(fresh)});
        }
        count += here;
    }
    const Step step(*this);
    // From the bottom: a replacement may add lines, and those above keep their numbers
    for (auto change = changes.rbegin(); change != changes.rend(); ++change) {
        buffer.replace({change->row, 0}, {change->row, buffer.length(change->row)}, change->text);
    }
    clear_selection();
    set_cursor(cursor_);
    return count;
}

// ================================================================ drawing
void Document::pad(Index row, Index col) {
    if (buffer.length(row) < col) {
        buffer.insert({row, buffer.length(row)}, Text(static_cast<size_t>(col - buffer.length(row)), U' '));
    }
}

void Document::draw_cell(Position at, boxdraw::Direction direction, int style) {
    pad(at.row, at.col + 1);
    const char32_t old = buffer.line(at.row)[at.col];
    boxdraw::Links links =
        drawn_ && drawn_->at == at && drawn_->character == old ? drawn_->links : boxdraw::links_of(old);
    links.at(direction) = style;
    const char32_t fresh = boxdraw::character_for(links, style != 0 ? style : 1);
    if (fresh != old) {
        buffer.replace(at, {at.row, at.col + 1}, {&fresh, 1});
    }
    drawn_ = Drawn{at, fresh, links};
}

void Document::draw(boxdraw::Direction direction, std::optional<int> style) {
    Position to = cursor_;
    to.row += direction == boxdraw::down ? 1 : direction == boxdraw::up ? -1 : 0;
    to.col += direction == boxdraw::right ? 1 : direction == boxdraw::left ? -1 : 0;
    if (to.row < 0 || to.col < 0) {
        return;
    }
    clear_selection();
    const Step step(*this, EditKind::draw);
    if (to.row >= buffer.size()) {
        buffer.insert({to.row - 1, buffer.length(to.row - 1)}, U"\n");
    }
    if (style) {
        draw_cell(cursor_, direction, *style);
        draw_cell(to, boxdraw::opposite(direction), *style);
    } else {
        pad(to.row, to.col);
    }
    cursor_ = to;
    remember_column();
}

bool Document::draw_box(int style) {
    if (!has_selection()) {
        return false;
    }
    Rectangle box = rectangle();
    if (!column_) {
        const Index x = textutil::col_to_x(buffer.line(anchor_->row), anchor_->col, tabs());
        box.left = std::min(x, cursor_x());
        box.right = std::max(x, cursor_x());
    }
    if (box.top == box.bottom || box.left == box.right) {
        return false;
    }
    const Index x = virtual_x();
    const Index row = cursor_.row;
    clear_selection();
    const Step step(*this);
    const auto join = [&](Index r, Index cx) {
        const Index missing = cx + 1 - textutil::display_width(buffer.line(r), tabs());
        if (missing > 0) {
            buffer.insert({r, buffer.length(r)}, Text(static_cast<size_t>(missing), U' '));
        }
        const Index col = textutil::x_to_col(buffer.line(r), cx, tabs());
        const char32_t old = buffer.line(r)[col];
        boxdraw::Links links = boxdraw::links_of(old);
        const bool edge = r == box.top || r == box.bottom;
        const bool side = cx == box.left || cx == box.right;
        if (edge && cx > box.left) {
            links[boxdraw::left] = style;
        }
        if (edge && cx < box.right) {
            links[boxdraw::right] = style;
        }
        if (side && r > box.top) {
            links[boxdraw::up] = style;
        }
        if (side && r < box.bottom) {
            links[boxdraw::down] = style;
        }
        const char32_t fresh = boxdraw::character_for(links, style);
        if (fresh != old) {
            buffer.replace({r, col}, {r, col + 1}, {&fresh, 1});
        }
    };
    for (Index r = box.top; r <= box.bottom; ++r) {
        const Index step_x = r == box.top || r == box.bottom ? 1 : box.right - box.left;
        for (Index cx = box.left; cx <= box.right; cx += step_x) {
            join(r, cx);
        }
    }
    set_cursor({row, textutil::x_to_col(buffer.line(row), x, tabs())});
    return true;
}

// ================================================================ undo
bool Document::undo() {
    const auto to = buffer.undo();
    if (to) {
        clear_selection();
        set_cursor(*to);
    }
    return to.has_value();
}

bool Document::redo() {
    const auto to = buffer.redo();
    if (to) {
        clear_selection();
        set_cursor(*to);
    }
    return to.has_value();
}

Text Document::word_at_cursor() const {
    const auto word = textutil::word_bounds(line(), cursor_.col);
    return buffer.get_text({cursor_.row, word.begin}, {cursor_.row, word.end});
}

Document::Statistics Document::statistics() const {
    Statistics out{buffer.size(), 0, buffer.size() - 1};
    for (const Text& text : buffer.lines()) {
        out.characters += std::ssize(text);
        bool inside = false;
        for (const char32_t ch : text) {
            const bool word = unicode::is_word(ch);
            out.words += word && !inside ? 1 : 0;
            inside = word;
        }
    }
    return out;
}

}  // namespace ded
