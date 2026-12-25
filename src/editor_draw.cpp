// The picture of the editor.
#include <algorithm>
#include <array>
#include <ctime>

#include "cells.h"
#include "editor.h"
#include "i18n.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

constexpr Index kLongLine = 5000;  // of longer lines only the visible part is colored

int columns(TextView text) {
    return static_cast<int>(textutil::display_width(text));
}

struct FunctionKey {
    const char* number;
    const char* label;
};
constexpr FunctionKey kFunctionKeys[] = {
    {"1", N_("Help")},   {"2", N_("Save")},   {"3", N_("Open")},  {"4", N_("Box")},  {"5", N_("Date")},
    {"6", N_("Window")}, {"7", N_("Search")}, {"8", N_("DelLn")}, {"9", N_("Para")}, {"10", N_("Menu")},
};
constexpr const char* kPens[] = {N_("single ─"), N_("double ═"), N_("eraser")};

CursorShape shape_named(const std::string& name) {
    return name == "blink_block" ? CursorShape::blink_block
           : name == "underline" ? CursorShape::underline
           : name == "bar"       ? CursorShape::bar
           : name == "terminal"  ? CursorShape::terminal
                                 : CursorShape::block;
}

}  // namespace

void Editor::lay_out() {
    const int rows = ui_.screen().size().rows;
    int row = 1;
    tabs_row_ = ruler_row_ = divider_row_ = keys_row_ = std::nullopt;
    if (texts_.size() > 1) {
        tabs_row_ = row++;
    }
    status_row_ = rows - 1;
    if (config_.fkey_bar) {
        keys_row_ = rows - 1;
        --status_row_;
    }
    if (config_.ruler && status_row_ - row > 2) {
        ruler_row_ = row++;
    }
    const int total = std::max(1, status_row_ - row);
    if (panes_.size() == 2) {
        const int first = std::max(1, (total - 1) / 2);
        panes_[0].row = row;
        panes_[0].height = first;
        divider_row_ = row + first;
        panes_[1].row = row + first + 1;
        panes_[1].height = std::max(1, total - first - 1);
    } else {
        pane().row = row;
        pane().height = total;
    }
}

void Editor::show_cursor_shape(CursorShape shape) {
    if (shape != shape_) {
        shape_ = shape;
        terminal_.write(cursor_sequence(terminal_.kind(), shape));
    }
}

void Editor::draw_and_show() {
    draw();
    show_cursor_shape(shape_named(config_.cursor));
    ui_.show(cursor_);
}

void Editor::draw() {
    if (panes_.empty()) {
        cmd_new();  // a dialog while the first file is being opened
    }
    Screen& screen = ui_.screen();
    const auto [rows, cols] = screen.size();
    cursor_.reset();
    drawn_ = true;
    lay_out();
    if (rows < 4 || cols < 20) {
        screen.clear();
        screen.put(0, 0, say("Window too small"), {});
        return;
    }
    draw_menu_bar();
    if (tabs_row_) {
        draw_tabs();
    }
    for (size_t i = 0; i < panes_.size(); ++i) {
        const auto place = draw_pane(panes_[i], i == active_);
        cursor_ = i == active_ ? place : cursor_;
    }
    if (divider_row_) {
        draw_divider();
    }
    if (ruler_row_) {
        draw_ruler();
    }
    draw_status();
    if (keys_row_) {
        draw_function_keys();
    }
}

void Editor::draw_menu_bar() {
    Screen& screen = ui_.screen();
    const int cols = screen.size().cols;
    screen.fill(0, 0, cols, ui_.style(Role::menu));
    int total = 0;
    for (const Menu& menu : menus_) {
        total += columns(HotLabel(menu.title).text);
    }
    const int count = static_cast<int>(menus_.size());
    const Text clock = paths::format_time(paths::local_time(std::time(nullptr)), "%H:%M");
    const int clock_width = columns(clock);
    // Less space between the titles on a narrow screen; the clock only if there is room
    const int space = total + 2 * count + 1 <= cols - clock_width - 2 ? 2 : 1;
    int col = space == 1 ? 0 : 1;
    menu_zones_.clear();
    for (size_t i = 0; i < menus_.size(); ++i) {
        const HotLabel title(menus_[i].title);
        const int width = columns(title.text) + space;
        if (col + width > cols) {
            break;
        }
        ui_.put_label(0, col + 1, title, ui_.style(Role::menu), ui_.style(Role::menu_hot));
        menu_zones_.push_back({col, col + width, i});
        col += width;
    }
    if (total + space * count + 1 <= cols - clock_width - 2) {
        screen.put(0, cols - clock_width - 1, clock, ui_.style(Role::menu));
        if (cols - col > clock_width + 8) {
            screen.put(0, cols - clock_width - 6, U"ded", ui_.style(Role::menu_dis));
        }
    }
}

void Editor::draw_tabs() {
    Screen& screen = ui_.screen();
    const int cols = screen.size().cols;
    const int row = *tabs_row_;
    screen.fill(row, 0, cols, ui_.style(Role::tabs));
    std::vector<Text> labels;
    for (size_t i = 0; i < texts_.size(); ++i) {
        Text label = i < 9 ? say(" %d:", i + 1) : Text(U" ");
        label += texts_[i]->name();
        label += texts_[i]->doc.buffer.modified() ? U" * " : U" ";
        labels.push_back(std::move(label));
    }
    const size_t active = index_of(text());
    size_t start = 0;
    int width = 0;
    for (size_t i = 0; i <= active; ++i) {
        width += columns(labels[i]) + 1;
    }
    while (width > cols && start < active) {
        width -= columns(labels[start++]) + 1;
    }
    int col = 0;
    tab_zones_.clear();
    for (size_t i = start; i < labels.size() && col < cols; ++i) {
        const bool here = texts_[i] == text();
        const int used = screen.put(row, col, labels[i], ui_.style(here ? Role::tab_active : Role::tabs));
        if (texts_[i]->doc.buffer.modified()) {
            screen.put(row, col + columns(labels[i]) - 2, U"*",
                       ui_.style(here ? Role::tab_active : Role::tab_mod));
        }
        tab_zones_.push_back({col, col + used, i});
        col += used;
        screen.put(row, col++, U"│", ui_.style(Role::tabs));
    }
}

void Editor::draw_ruler() {
    Screen& screen = ui_.screen();
    const Pane& p = pane();
    screen.fill(*ruler_row_, 0, screen.size().cols, ui_.style(Role::tabs));
    const Index left = config_.word_wrap ? 0 : p.left;
    Text marks;
    for (Index col = left; col < left + p.text_width; ++col) {
        const Index number = col + 1;
        if (col == settings_->right_margin) {
            marks += U'◄';
        } else if (number % 10 == 0) {
            marks += static_cast<char32_t>(U'0' + number / 10 % 10);
        } else if (col != 0 && col % settings_->tab_width == 0) {
            marks += U'▼';
        } else {
            marks += number % 5 == 0 ? U':' : U'.';
        }
    }
    screen.put(*ruler_row_, p.text_col, marks, ui_.style(Role::tabs), p.text_width);
    const Index x = doc().virtual_x() - left;
    if (x >= 0 && x < p.text_width) {
        screen.put(*ruler_row_, p.text_col + static_cast<int>(x), marks.substr(static_cast<size_t>(x), 1),
                   ui_.style(Role::status_acc));
    }
}

void Editor::draw_divider() {
    Screen& screen = ui_.screen();
    screen.fill(*divider_row_, 0, screen.size().cols, ui_.style(Role::status));
    screen.put(*divider_row_, 1, U"══ " + panes_[1].text->name() + U" ", ui_.style(Role::status));
}

void Editor::draw_function_keys() {
    Screen& screen = ui_.screen();
    const int cols = screen.size().cols;
    const int row = *keys_row_;
    const int count = static_cast<int>(std::size(kFunctionKeys));
    const int slot = cols / count;
    key_zones_.clear();
    screen.fill(row, 0, cols, ui_.style(Role::fkey_num));
    for (int i = 0; i < count; ++i) {
        const auto& [number, label] = kFunctionKeys[i];
        const int col = i * slot;
        const int width = i + 1 < count ? slot : cols - col;
        const int digits = screen.put(row, col, unicode::from_utf8(number), ui_.style(Role::fkey_num));
        screen.fill(row, col + digits, width - digits - (i + 1 < count ? 1 : 0), ui_.style(Role::fkey_label));
        screen.put(row, col + digits, say(label), ui_.style(Role::fkey_label), width - digits - 1);
        key_zones_.push_back({col, col + width, static_cast<size_t>(i)});
    }
}

void Editor::draw_status() {
    Screen& screen = ui_.screen();
    const int cols = screen.size().cols;
    const int row = status_row_;
    const OpenText& t = current();
    const Document& d = t.doc;
    const Buffer& b = d.buffer;
    screen.fill(row, 0, cols, ui_.style(Role::status));
    struct Part {
        Text text;
        Role role;
        int rank;  // parts with a higher one are dropped first on a narrow screen
    };
    std::vector<Part> parts;
    if (drawing_) {
        parts.push_back({say(" BOX: %s ", tr(kPens[pen_])), Role::status_acc, 1});
    }
    if (b.filter) {
        const auto shown = std::count(b.filter->rows.begin(), b.filter->rows.end(), uint8_t{0});
        parts.push_back({say(" SHOWN: %d of %d ", shown, b.size()), Role::status_acc, 1});
    }
    if (d.has_selection()) {
        const auto [lines, characters] = d.selection_size();
        parts.push_back({say(" %s: %d ln %d ch ", tr(d.is_column_selection() ? N_("Column") : N_("Block")),
                             lines, characters),
                         Role::status_hi, 4});
    }
    parts.push_back(
        {say(" Ln %d/%d  Col %d ", d.cursor().row + 1, b.size(), d.virtual_x() + 1), Role::status_hi, 0});
    if (config_.show_whitespace && d.cursor().col < d.buffer.length(d.cursor().row)) {
        const auto ch = static_cast<uint32_t>(d.buffer.at(d.cursor()));
        parts.push_back({say(" U+%04X ", ch), Role::status, 3});
    }
    parts.push_back({say(" %s ", encodings::short_name(b.format.encoding)), Role::status, 3});
    if (b.lock) {
        parts.push_back({say(" CRYPT "), Role::status_acc, 1});
    }
    constexpr const char32_t* kLineEnds[] = {U" LF ", U" CRLF ", U" CR "};
    parts.push_back({kLineEnds[static_cast<size_t>(b.format.line_end)], Role::status, 5});
    parts.push_back({say(d.overwrite ? N_(" OVR ") : N_(" INS ")), Role::status, 2});
    if (settings_->auto_wrap) {
        parts.push_back({say(" WRAP "), Role::status, 6});
    }
    const auto width_of_all = [&] {
        int width = 0;
        for (const Part& part : parts) {
            width += columns(part.text);
        }
        return width;
    };
    while (width_of_all() > cols - 12) {
        const auto worst = std::max_element(parts.begin(), parts.end(),
                                            [](const Part& x, const Part& y) { return x.rank < y.rank; });
        if (worst->rank == 0) {
            break;
        }
        parts.erase(worst);
    }
    const int right = width_of_all();
    // On the left there is a message or the name of the file
    const int left = cols - right - 1;
    if (left > 5 && message_) {
        screen.put(row, 1, message_->text, ui_.style(message_->error ? Role::status_mod : Role::status_hi),
                   left - 1);
    } else if (left > 5) {
        int col = 1;
        if (b.modified()) {
            col += screen.put(row, col, say(" MOD "), ui_.style(Role::status_mod)) + 1;
        }
        if (b.readonly) {
            col += screen.put(row, col, say(" READ-ONLY "), ui_.style(Role::status_mod)) + 1;
        }
        const Text name = b.path.empty() ? say("Untitled") : paths::shorten_home(paths::to_text(b.path));
        screen.put(row, col, clip_start(name, std::max(1, left - col)), ui_.style(Role::status));
    }
    int col = cols - right;
    for (const Part& part : parts) {
        col += screen.put(row, col, part.text, ui_.style(part.role));
    }
}

// ------------------------------------------------------------ the text
std::vector<Index> Editor::wrap_points(const Pane& pane, Index line) const {
    return textutil::wrap_points(*pane.text->doc.buffer.shared_line(line), pane.text_width,
                                 settings_->tab_width);
}

void Editor::scroll_to_cursor(Pane& pane) {
    const Document& d = pane.text->doc;
    const auto [row, col] = d.cursor();
    const Index height = pane.height;
    const Index width = pane.text_width;
    if (config_.word_wrap) {
        pane.left = 0;
        const std::vector<Index> starts = wrap_points(pane, row);
        const Index part =
            std::max<Index>(0, std::upper_bound(starts.begin(), starts.end(), col) - starts.begin() - 1);
        if (std::pair(row, part) < std::pair(pane.top, pane.top_part)) {
            pane.top = row;
            pane.top_part = part;
            return;
        }
        Index above = 0;
        Index line = pane.top;
        Index first = pane.top_part;
        while (line < row && above < height) {
            above += std::ssize(wrap_points(pane, line)) - first;
            first = 0;
            const Index next = d.next_row(line);
            line = next < 0 ? row : next;
        }
        if (above + part - first >= height) {
            line = row;
            Index at = part;
            for (Index i = 0; i < height - 1; ++i) {
                if (at > 0) {
                    --at;
                } else if (const Index before = d.previous_row(line); before >= 0) {
                    line = before;
                    at = std::ssize(wrap_points(pane, line)) - 1;
                }
            }
            pane.top = line;
            pane.top_part = at;
        }
        return;
    }
    pane.top_part = 0;
    if (row < pane.top) {
        pane.top = row;
    } else if (row >= pane.top + height) {
        const Index lowest = d.step_rows(row, 1 - height);
        pane.top = std::max(pane.top, lowest);
    }
    const Index x = d.virtual_x();
    if (x < pane.left) {
        pane.left = std::max<Index>(0, x - width / 4);
    } else if (x >= pane.left + width) {
        pane.left = x - width + 1 + width / 4;
    }
}

std::vector<Editor::Pane::Row> Editor::visible_rows(const Pane& pane) const {
    const Document& d = pane.text->doc;
    std::vector<Pane::Row> rows;
    Index part = pane.top_part;
    for (Index line = pane.top; line >= 0 && line < d.buffer.size() && std::ssize(rows) < pane.height;
         line = d.next_row(line)) {
        const auto unpacked = d.buffer.shared_line(line);
        const Text& text = *unpacked;
        if (!config_.word_wrap) {
            rows.push_back({line, 0, std::ssize(text), pane.left, true});
            continue;
        }
        const std::vector<Index> starts = wrap_points(pane, line);
        const Index count = std::ssize(starts);
        const Index first = std::min(part, count - 1);
        const int tab = settings_->tab_width;
        Index x = textutil::col_to_x(text, starts[static_cast<size_t>(first)], tab);
        for (Index i = first; i < count && std::ssize(rows) < pane.height; ++i) {
            const Index begin = starts[static_cast<size_t>(i)];
            const Index end = i + 1 < count ? starts[static_cast<size_t>(i) + 1] : std::ssize(text);
            rows.push_back({line, begin, end, x, i == 0});
            const TextView shown =
                TextView(text).substr(static_cast<size_t>(begin), static_cast<size_t>(end - begin));
            x = textutil::column_after(shown, x, tab);
        }
        part = 0;
    }
    return rows;
}

void Editor::scroll(Pane& pane, Index rows) {
    const Document& d = pane.text->doc;
    if (!config_.word_wrap) {
        pane.top = d.step_rows(pane.top, rows);
        return;
    }
    Index line = std::min(pane.top, d.buffer.size() - 1);
    Index part = pane.top_part;
    for (Index i = 0; i < std::abs(rows); ++i) {
        const Index parts = std::ssize(wrap_points(pane, line));
        if (rows > 0) {
            if (part + 1 < parts) {
                ++part;
            } else if (const Index next = d.next_row(line); next >= 0) {
                line = next;
                part = 0;
            }
        } else if (part > 0) {
            part = std::min(part, parts) - 1;
        } else if (const Index before = d.previous_row(line); before >= 0) {
            line = before;
            part = std::ssize(wrap_points(pane, line)) - 1;
        }
    }
    pane.top = line;
    pane.top_part = part;
}

// What is the same for all rows of a pane
struct Editor::RowLook {
    bool active;
    bool folds;        // sections can be folded
    int line_numbers;  // width of the column on the left
    std::optional<std::pair<Position, Position>> selection;
    std::optional<Document::Rectangle> rectangle;
    std::optional<Index> margin;
};

std::optional<Screen::Place> Editor::draw_pane(Pane& pane, bool active) {
    Screen& screen = ui_.screen();
    const int cols = screen.size().cols;
    Document& d = pane.text->doc;
    const Buffer& b = d.buffer;
    if (active) {
        d.reveal();
    }
    RowLook look{};
    look.active = active;
    look.folds = b.folds && !b.filter;
    look.line_numbers = config_.line_numbers
                            ? std::max(static_cast<int>(std::to_string(b.size()).size()) + 2, 5)
                            : (!b.marks.empty() || look.folds ? 2 : 0);
    pane.text_col = look.line_numbers;
    pane.text_width = std::max(1, cols - look.line_numbers);
    if (active && follow_) {
        scroll_to_cursor(pane);
    }
    pane.top = std::clamp<Index>(pane.top, 0, b.size() - 1);
    if ((b.filter && b.filter->rows[static_cast<size_t>(pane.top)] != 0) ||
        (look.folds && b.folds->rows[static_cast<size_t>(pane.top)] != 0)) {
        const Index above = d.previous_row(pane.top);
        pane.top = above >= 0 ? above : std::max<Index>(0, d.next_row(pane.top));
        pane.top_part = 0;
    }
    if (!config_.word_wrap && (config_.show_margin || settings_->auto_wrap)) {
        look.margin = settings_->right_margin;
    }
    if (d.has_selection()) {
        if (d.is_column_selection()) {
            look.rectangle = d.rectangle();
        } else {
            look.selection = d.selection_range();
        }
    }
    pane.rows = visible_rows(pane);
    std::optional<Screen::Place> cursor;
    const Index x = d.virtual_x();
    for (int i = 0; i < pane.height; ++i) {
        const int y = pane.row + i;
        if (i >= static_cast<int>(pane.rows.size())) {
            screen.fill(y, 0, cols, ui_.style(Role::text));
            continue;
        }
        const Pane::Row& row = pane.rows[static_cast<size_t>(i)];
        draw_row(pane, row, y, look);
        const Index col = d.cursor().col;
        const bool last = row.end >= b.length(row.line);
        if (active && !cursor && row.line == d.cursor().row &&
            (!config_.word_wrap || (row.begin <= col && col < row.end) || (col == row.end && last))) {
            const Index place = pane.text_col + x - row.left;
            const Index shown = config_.word_wrap ? std::min<Index>(place, cols - 1) : place;
            if (shown >= pane.text_col && shown < cols) {
                cursor = Screen::Place{y, static_cast<int>(shown)};
            }
        }
    }
    if (cursor && drawing_) {
        screen.restyle(cursor->row, cursor->col, 1, ui_.style(Role::draw_cursor));
    }
    return cursor;
}

// Of very long lines only the visible part is looked at.
std::vector<syntax::Piece> Editor::colored_words(const OpenText& text, const Text& line, Index begin,
                                                 Index end) {
    const bool colors = text.language && config_.syntax;
    const bool spelling = !text.language && config_.spell_check && speller_;
    if (!colors && !spelling) {
        return {};
    }
    TextView part = line;
    Index offset = 0;
    if (std::ssize(line) > kLongLine) {
        constexpr Index kAround = 200;
        offset = std::max<Index>(0, begin - kAround);
        while (offset > 0 && begin - offset < 2 * kAround &&
               !unicode::is_space(line[static_cast<size_t>(offset) - 1])) {
            --offset;
        }
        part = part.substr(static_cast<size_t>(offset), static_cast<size_t>(end + kAround - offset));
    }
    std::vector<syntax::Piece> out;
    if (colors) {
        out = highlighter_.highlight(part, *text.language);
    } else {
        for (const textutil::Range& mistake : speller_->mistakes(part)) {
            out.push_back({mistake.begin, mistake.end, Syntax::error});
        }
    }
    for (syntax::Piece& piece : out) {
        piece.begin += offset;
        piece.end += offset;
    }
    return out;
}

void Editor::draw_row(const Pane& pane, const Pane::Row& row, int y, const RowLook& look) {
    Screen& screen = ui_.screen();
    const int cols = screen.size().cols;
    const Document& d = pane.text->doc;
    const auto unpacked = d.buffer.shared_line(row.line);
    const Text& line = *unpacked;
    const Index length = std::ssize(line);
    const int tab = settings_->tab_width;
    const bool here = look.active && row.line == d.cursor().row;
    const bool current = here && config_.highlight_line && !d.has_selection();
    const bool last_part = row.end >= length;
    const Style& base = ui_.style(current ? Role::curline : Role::text);
    const Style& special = ui_.style(current ? Role::special_cur : Role::special);
    const Style& selected = ui_.style(Role::sel);

    // The column on the left
    if (look.line_numbers > 0) {
        const auto width = static_cast<size_t>(look.line_numbers);
        Text number(width, U' ');
        if (row.first && config_.line_numbers) {
            const std::string digits = std::to_string(row.line + 1);
            number.replace(width - 1 - digits.size(), digits.size(), unicode::from_utf8(digits));
        }
        const Style& marked = ui_.style(Role::linenum_cur);
        screen.put(y, 0, number, here ? marked : ui_.style(Role::linenum));
        if (row.first && std::binary_search(d.buffer.marks.begin(), d.buffer.marks.end(), row.line)) {
            screen.put(y, 0, U"■", marked);
        }
        if (row.first && look.folds && d.is_folded(row.line)) {
            screen.put(y, look.line_numbers - 1, U"►", marked);
        }
    }

    // The selection: characters from..to, or columns x1..x2 of the screen
    Index from = -1;
    Index to = -1;
    Index x1 = -1;
    Index x2 = -1;
    bool line_end_selected = false;
    if (look.selection) {
        const auto [a, b] = *look.selection;
        if (a.row <= row.line && row.line <= b.row) {
            from = row.line == a.row ? a.col : 0;
            to = row.line == b.row ? b.col : length;
            line_end_selected = row.line < b.row && last_part;
        }
    } else if (look.rectangle && look.rectangle->top <= row.line && row.line <= look.rectangle->bottom) {
        x1 = look.rectangle->left;
        x2 = look.rectangle->right;
    }

    const Index left = row.left;
    const Index right = left + pane.text_width;
    Index start = row.begin;
    if (!config_.word_wrap && left > 0 && length > kLongLine) {
        start = std::max<Index>(0, textutil::x_to_col(line, left, tab) - 1);
    }
    const Index start_x = config_.word_wrap ? left : start > 0 ? textutil::col_to_x(line, start, tab) : 0;
    const std::vector<syntax::Piece> words = colored_words(
        *pane.text, line, start,
        config_.word_wrap || length <= kLongLine ? row.end : textutil::x_to_col(line, right, tab));
    auto word = words.begin();
    const auto color_at = [&](Index i) -> const Style& {
        while (word != words.end() && word->end <= i) {
            ++word;
        }
        return word != words.end() && word->begin <= i ? ui_.palette().syntax(word->kind, current) : base;
    };
    Index last_x = left;                   // where the drawn text ends
    std::optional<Index> end_x = start_x;  // where the line ends, if that is on the screen
    // Pieces of one color are drawn together, with the marks over their letters
    Text run;
    const Style* run_style = &base;
    int run_col = pane.text_col;
    const auto flush = [&] {
        screen.put(y, run_col, run, *run_style);
        run.clear();
    };
    const auto add = [&](Index x, const Style& style, TextView text) {
        if (!run.empty() && run_style != &style) {
            flush();
        }
        if (run.empty()) {
            run_style = &style;
            run_col = pane.text_col + static_cast<int>(x - left);
        }
        run += text;
    };
    for_each_cell(line, start, start_x, tab, config_.show_whitespace, [&](const CellPiece& piece) {
        if (piece.index >= row.end && config_.word_wrap) {
            end_x.reset();
            return false;
        }
        const Index x = piece.x;
        Index width = piece.width;
        end_x = x + width;
        if (x + width <= left) {
            return true;
        }
        if (x >= right) {
            end_x.reset();
            return false;
        }
        if (width == 0) {
            if (!run.empty()) {
                run += piece.text;
            }
            return true;
        }
        const bool in_selection = x1 >= 0 ? x1 <= x && x < x2 : from <= piece.index && piece.index < to;
        const Style& style = in_selection ? selected
                             : piece.look == CellPiece::Look::emphasis
                                 ? ui_.palette().syntax(Syntax::tag, current)
                             : piece.look == CellPiece::Look::special ? special
                                                                      : color_at(piece.index);
        if (x < left) {  // a wide character or a tab is cut by the edge
            add(left, style, Text(static_cast<size_t>(x + width - left), U' '));
        } else if (x + width > right) {
            width = right - x;
            add(x, style, Text(static_cast<size_t>(width), U' '));
        } else {
            add(x, style, piece.text);
        }
        last_x = std::max(last_x, x + width);
        return true;
    });

    flush();

    // The rest of the row
    const int rest = pane.text_col + static_cast<int>(last_x - left);
    if (rest < cols) {
        const auto column = [&](Index x) { return pane.text_col + static_cast<int>(x - left); };
        screen.fill(y, rest, cols - rest, base);
        if (line_end_selected) {
            screen.fill(y, rest, 1, selected);
        }
        if (const Index begin = std::max(x1, last_x); x1 >= 0 && x2 > begin && begin < right) {
            screen.fill(y, column(begin), static_cast<int>(std::min(x2, right) - begin), selected);
        }
        if (look.margin && left <= *look.margin && *look.margin < right && *look.margin >= last_x) {
            screen.put(y, column(*look.margin), U"│", ui_.style(Role::margin));
        }
        if (config_.show_whitespace && last_part && end_x && left <= *end_x && *end_x < right) {
            screen.put(y, column(*end_x), U"¶", line_end_selected ? selected : special);
        }
    }
    if (look.folds && last_part && d.is_folded(row.line)) {
        screen.put(y, std::min(rest + 1, cols - 8), say(" +%d ", d.unit_end(row.line) - row.line),
                   ui_.style(Role::tabs));
    }
}

}  // namespace ded
