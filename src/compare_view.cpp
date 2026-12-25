// Two texts side by side. Read only; Enter goes to the line in the editor.
#include <algorithm>
#include <map>

#include "cells.h"
#include "compare.h"
#include "i18n.h"
#include "unicode.h"

namespace ded {
namespace {

class CompareView {
  public:
    CompareView(Ui& ui, const ComparedText& left, const ComparedText& right, int tab_width)
        : ui_(ui), texts_{left, right}, tab_(tab_width), result_(compare_texts(left.lines, right.lines)) {}
    std::optional<PlaceToEdit> run();

  private:
    // A row, and the part of it if it is wrapped
    struct Place {
        Index row = 0;
        Index part = 0;
        auto operator<=>(const Place&) const = default;
    };

    const Text& line(int side, Index number) const {
        return texts_[static_cast<size_t>(side)].lines[static_cast<size_t>(number)];
    }
    const ComparedRow& row(Index i) const { return result_.rows[static_cast<size_t>(i)]; }
    Index number(int side, Index i) const { return side == 0 ? row(i).left : row(i).right; }
    Index start() const { return result_.starts[static_cast<size_t>(current_)]; }
    Index last_row() const { return std::ssize(result_.rows) - 1; }

    void measure();
    std::vector<Index> wrap(int side, Index i) const;
    Index height(Index i) const;
    Place step(Place place, Index count) const;  // that many rows of the screen away
    void scroll(Index count);
    void follow();
    void show(Index difference);
    Index line_to_edit() const;

    void draw();
    void draw_half(int y, int x, int side, Index i, Index part);

    Ui& ui_;
    ComparedText texts_[2];
    int tab_;
    Comparison result_;
    std::map<Index, ChangedParts> changes_;  // of the rows that were shown
    Place top_;
    Index current_ = 0;  // the number of the difference
    int side_ = 0;
    int numbers_ = 0;  // the width of the numbers of lines
    int width_ = 1;    // of a half without them
    Index body_ = 1;   // rows on the screen
};

std::optional<PlaceToEdit> CompareView::run() {
    measure();
    show(0);
    while (true) {
        draw();
        ui_.show();
        const Event event = ui_.read();
        const auto is = [&](std::initializer_list<const char*> names) {
            return std::any_of(names.begin(), names.end(),
                               [&](const char* name) { return event.key == name; });
        };
        const auto is_letter = [&](char32_t letter) {
            return event.character != 0 && is_hot_key(event.character, letter);
        };
        if (event.kind == Event::Kind::mouse) {
            if (event.mouse.action == Mouse::Action::wheel_up) {
                scroll(-3);
            } else if (event.mouse.action == Mouse::Action::wheel_down) {
                scroll(3);
            } else if (event.mouse.action == Mouse::Action::press && event.mouse.button == 1) {
                side_ = event.mouse.col > ui_.screen().size().cols / 2 ? 1 : 0;
            }
        } else if (is({"Esc", "F10"}) || is_letter(U'q')) {
            return std::nullopt;
        } else if (is({"Enter"})) {
            return PlaceToEdit{side_, line_to_edit()};
        } else if (is({"Tab", "S-Tab"})) {
            side_ = 1 - side_;
        } else if (is({"Right", " ", "S-F7", "C-Down"}) || is_letter(U'n')) {
            show(current_ + 1);
        } else if (is({"Left", "M-F7", "C-Up"}) || is_letter(U'p')) {
            show(current_ - 1);
        } else if (is({"Up"})) {
            scroll(-1);
        } else if (is({"Down"})) {
            scroll(1);
        } else if (is({"PgUp"})) {
            scroll(1 - body_);
        } else if (is({"PgDn"})) {
            scroll(body_ - 1);
        } else if (is({"Home", "C-Home"})) {
            top_ = {};
            follow();
        } else if (is({"End", "C-End"})) {
            top_ = {last_row(), 0};
            scroll(1 - body_);
        }
    }
}

// ------------------------------------------------------------ the place on the screen
void CompareView::measure() {
    const ScreenSize size = ui_.screen().size();
    const size_t longest = std::max(texts_[0].lines.size(), texts_[1].lines.size());
    numbers_ = size.cols < 50 ? 0 : static_cast<int>(std::to_string(longest).size()) + 1;
    width_ = std::max(4, (size.cols - 3) / 2 - numbers_);
    body_ = std::max(1, size.rows - 2);
}

std::vector<Index> CompareView::wrap(int side, Index i) const {
    const Index n = number(side, i);
    return n < 0 ? std::vector<Index>{0} : textutil::wrap_points(line(side, n), width_, tab_);
}

Index CompareView::height(Index i) const {
    return std::max(std::ssize(wrap(0, i)), std::ssize(wrap(1, i)));
}

CompareView::Place CompareView::step(Place place, Index count) const {
    for (; count < 0 && place > Place{}; ++count) {
        if (place.part > 0) {
            --place.part;
        } else {
            --place.row;
            place.part = height(place.row) - 1;
        }
    }
    for (; count > 0; --count) {
        if (place.part + 1 < height(place.row)) {
            ++place.part;
        } else if (place.row < last_row()) {
            place = {place.row + 1, 0};
        } else {
            break;
        }
    }
    return place;
}

void CompareView::scroll(Index count) {
    const Place lowest = step({last_row(), height(last_row()) - 1}, 1 - body_);
    top_ = std::min(step(top_, count), lowest);
    follow();
}

// The current difference is the first one on the screen, if there is any there.
void CompareView::follow() {
    const auto& starts = result_.starts;
    const auto found = std::lower_bound(starts.begin(), starts.end(), top_.row);
    if (found != starts.end() && *found <= step(top_, body_ - 1).row) {
        current_ = found - starts.begin();
    }
}

void CompareView::show(Index difference) {
    current_ = std::clamp<Index>(difference, 0, std::ssize(result_.starts) - 1);
    top_ = step({start(), 0}, -std::min<Index>(3, body_ / 3));
}

// In the active text at the current difference, or at the top of the screen if it is not visible.
Index CompareView::line_to_edit() const {
    const bool visible = top_.row <= start() && start() <= step(top_, body_ - 1).row;
    for (Index i = visible ? start() : top_.row; i <= last_row(); ++i) {
        if (number(side_, i) >= 0) {
            return number(side_, i);
        }
    }
    return std::ssize(texts_[static_cast<size_t>(side_)].lines) - 1;
}

// ------------------------------------------------------------ drawing
void CompareView::draw() {
    measure();
    Screen& screen = ui_.screen();
    const auto [rows, cols] = screen.size();
    if (top_.part >= height(top_.row)) {
        top_.part = 0;
    }
    const int half = numbers_ + width_;
    screen.fill(0, 0, cols, ui_.style(Role::menu));
    for (int side = 0; side < 2; ++side) {
        const int col = side == 0 ? 0 : half + 3;
        const Style& style = ui_.style(side == side_ ? Role::menu_sel : Role::menu);
        screen.fill(0, col, half, style);
        screen.put(0, col + 1, clip_start(texts_[side].name, half - 2), style, half - 1);
    }
    Index last = start();
    while (last < last_row() && row(last + 1).kind != Difference::same) {
        ++last;
    }
    Place place = top_;
    for (int y = 1; y <= body_; ++y) {
        screen.fill(y, 0, cols, ui_.style(Role::text));
        if (place.row > last_row()) {
            continue;
        }
        draw_half(y, 0, 0, place.row, place.part);
        draw_half(y, half + 3, 1, place.row, place.part);
        const Difference kind = row(place.row).kind;
        const bool here = start() <= place.row && place.row <= last;
        static constexpr TextView kMarks[] = {U" │ ", U" | ", U" < ", U" > "};
        screen.put(y, half, kMarks[static_cast<size_t>(kind)],
                   ui_.style(kind == Difference::same ? Role::linenum
                             : here                   ? Role::status_acc
                                                      : Role::status_hi));
        place =
            place.part + 1 < height(place.row) ? Place{place.row, place.part + 1} : Place{place.row + 1, 0};
    }
    screen.fill(rows - 1, 0, cols, ui_.style(Role::status));
    const Text info = say(" Difference %d of %d ", current_ + 1, result_.starts.size());
    const int end = static_cast<int>(textutil::display_width(info));
    screen.put(rows - 1, 0, info, ui_.style(Role::status_acc));
    Text hint = say("Right/Left - next/previous   Tab - side   Enter - edit here   Esc - close");
    if (textutil::display_width(hint) > cols - end - 2) {
        hint = say("←→ go   Tab side   Enter edit   Esc close");
    }
    screen.put(rows - 1, end + 1, hint, ui_.style(Role::status), cols - end - 2);
}

void CompareView::draw_half(int y, int x, int side, Index i, Index part) {
    Screen& screen = ui_.screen();
    const Difference kind = row(i).kind;
    const Index n = number(side, i);
    if (n < 0) {
        screen.put(y, x, Text(static_cast<size_t>(numbers_ + width_), U'░'), ui_.style(Role::margin));
        return;
    }
    if (numbers_ > 0) {
        Text label(static_cast<size_t>(numbers_), U' ');
        if (part == 0) {
            const Text digits = unicode::from_utf8(std::to_string(n + 1));
            label.replace(label.size() - 1 - digits.size(), digits.size(), digits);
        }
        screen.put(y, x, label, ui_.style(Role::linenum));
        x += numbers_;
    }
    static constexpr Role kRoles[] = {Role::text, Role::diff_chg, Role::diff_del, Role::diff_add};
    const Style& base = ui_.style(kRoles[static_cast<size_t>(kind)]);
    screen.fill(y, x, width_, base);
    const std::vector<Index> starts = wrap(side, i);
    if (part >= std::ssize(starts)) {
        return;
    }
    const Text& text = line(side, n);
    const Index begin = starts[static_cast<size_t>(part)];
    const Index end =
        part + 1 < std::ssize(starts) ? starts[static_cast<size_t>(part) + 1] : std::ssize(text);
    static const std::vector<textutil::Range> kNothing;
    const std::vector<textutil::Range>* changed = &kNothing;
    if (kind == Difference::changed) {
        const auto [found, is_new] = changes_.try_emplace(i);
        if (is_new) {
            found->second = compare_lines(line(0, row(i).left), line(1, row(i).right));
        }
        changed = side == 0 ? &found->second.left : &found->second.right;
    }
    const Index left = textutil::col_to_x(text, begin, tab_);
    // Pieces of one color are drawn together, with the marks over their letters
    Text run;
    Index run_x = 0;
    const Style* style = &base;
    const auto flush = [&] {
        screen.put(y, x + static_cast<int>(run_x), run, *style, width_ - static_cast<int>(run_x));
        run.clear();
    };
    for_each_cell(text, begin, left, tab_, false, [&](const CellPiece& piece) {
        if (piece.index >= end || piece.x - left >= width_) {
            return false;
        }
        const bool marked = std::any_of(changed->begin(), changed->end(), [&](const textutil::Range& range) {
            return range.begin <= piece.index && piece.index < range.end;
        });
        const Style& next = marked ? ui_.style(Role::match) : base;
        if (&next != style && piece.width > 0) {
            flush();
            style = &next;
            run_x = piece.x - left;
        }
        run += piece.text;
        return true;
    });
    flush();
}

}  // namespace

std::optional<PlaceToEdit> show_comparison(Ui& ui, const ComparedText& left, const ComparedText& right,
                                           int tab_width) {
    return CompareView(ui, left, right, tab_width).run();
}

}  // namespace ded
