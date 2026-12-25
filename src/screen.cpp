#include "screen.h"

#include <algorithm>
#include <string>

#include "unicode.h"

namespace ded {
namespace {

// The marks over one letter; some texts pile up hundreds
constexpr size_t kMostMarks = 8;
// This many unchanged cells are written again rather than jumped over
constexpr int kShortGap = 4;

bool is_drawable(char32_t ch) {
    return (ch >= 0x20 && ch < 0x7F) || (ch > 0x9F && ch < 0xD800) || (ch > 0xDFFF && ch <= 0x10FFFF);
}

// Every terminal gives one cell to these: Latin, Greek, Cyrillic, punctuation, arrows, line art.
bool is_surely_narrow(char32_t ch) {
    struct Span {
        char32_t first, last;
    };
    static constexpr Span kSpans[] = {{0x20, 0x7E},     {0xA0, 0xAC},     {0xAE, 0x2FF},    {0x370, 0x482},
                                      {0x48A, 0x52F},   {0x1E00, 0x1FBC}, {0x2010, 0x2027}, {0x2030, 0x205E},
                                      {0x20A0, 0x20BF}, {0x2190, 0x2199}, {0x2500, 0x25A1}};
    return std::any_of(std::begin(kSpans), std::end(kSpans),
                       [ch](const Span& span) { return ch >= span.first && ch <= span.last; });
}

void move_to(Bytes& out, int row, int col) {
    out += "\x1b[" + std::to_string(row + 1) + ";" + std::to_string(col + 1) + "H";
}

void add_color(Bytes& out, int color, int base) {
    if (color < 0) {
        return;
    }
    if (color < 8) {
        out += ";" + std::to_string(base + color);
    } else if (color < 16) {
        out += ";" + std::to_string(base + 60 + color - 8);
    } else {
        out += ";" + std::to_string(base + 8) + ";5;" + std::to_string(color);
    }
}

void set_style(Bytes& out, const Style& style) {
    out += "\x1b[0";
    out += style.bold ? ";1" : "";
    out += style.underline ? ";4" : "";
    out += style.reverse ? ";7" : "";
    add_color(out, style.foreground, 30);
    add_color(out, style.background, 40);
    out += "m";
}

}  // namespace

void Screen::resize(ScreenSize size) {
    size_ = {std::max(size.rows, 1), std::max(size.cols, 1)};
    cells_.assign(static_cast<size_t>(size_.rows) * static_cast<size_t>(size_.cols), Cell());
    shown_.clear();
    cursor_.reset();
    valid_ = false;
}

void Screen::clear(const Style& style) {
    cells_.assign(cells_.size(), Cell{U" ", style});
    cursor_.reset();
}

// Before a cell is drawn over: half of a wide character cannot stay.
void Screen::break_wide(int row, int col) {
    if (at(row, col).text.empty() && col > 0) {
        at(row, col - 1).text = U" ";
        at(row, col).text = U" ";
    } else if (is_wide(row, col)) {
        at(row, col + 1).text = U" ";
    }
}

int Screen::put(int row, int col, TextView text, const Style& style, int width) {
    if (row < 0 || row >= size_.rows || col >= size_.cols || col < 0) {
        return 0;
    }
    const int end = width >= size_.cols - col ? size_.cols : col + std::max(width, 0);
    int x = col;
    Cell* last = nullptr;
    for (char32_t ch : text) {
        int cells = 1;
        if (!is_drawable(ch)) {
            ch = U'?';
        } else {
            cells = unicode::width(ch);
        }
        if (cells == 0) {
            if (last != nullptr && last->text.size() <= kMostMarks) {
                last->text += ch;
            }
            continue;
        }
        if (x + cells > end) {
            break;
        }
        for (int i = 0; i < cells; ++i) {
            break_wide(row, x + i);
        }
        last = &at(row, x);
        *last = {Text(1, ch), style};
        if (cells == 2) {
            at(row, x + 1) = {Text(), style};
        }
        x += cells;
    }
    return x - col;
}

void Screen::fill(int row, int col, int width, const Style& style, char32_t ch) {
    if (width > 0) {
        put(row, col, Text(static_cast<size_t>(std::min(width, size_.cols)), ch), style, width);
    }
}

void Screen::restyle(int row, int col, int width, const Style& style) {
    if (row < 0 || row >= size_.rows) {
        return;
    }
    for (int x = std::max(col, 0); x < std::min(col + width, size_.cols); ++x) {
        if (at(row, x).text.empty()) {
            continue;  // goes with the left half
        }
        at(row, x).style = style;
        if (is_wide(row, x)) {
            at(row, x + 1).style = style;
        }
    }
}

Text Screen::row_text(int row) const {
    Text out;
    for (int col = 0; col < size_.cols; ++col) {
        out += at(row, col).text;
    }
    return out;
}

Bytes Screen::update() {
    Bytes body;
    std::optional<Style> style;
    if (!valid_) {
        body += "\x1b[0m\x1b[2J";
        style = Style();
        shown_.assign(cells_.size(), Cell());
    }
    for (int row = 0; row < size_.rows; ++row) {
        int place = -1;  // the column where the terminal has its cursor, if that is known
        for (int col = 0; col < size_.cols;) {
            const size_t index = static_cast<size_t>(row * size_.cols + col);
            const bool wide = is_wide(row, col);
            const Cell& cell = cells_[index];
            if (cell == shown_[index] && (!wide || cells_[index + 1] == shown_[index + 1])) {
                col += wide ? 2 : 1;
                continue;
            }
            if (place >= 0 && place < col && col - place <= kShortGap) {
                const bool plain =
                    std::all_of(&at(row, place), &at(row, place) + (col - place), [&](const Cell& c) {
                        return c.text.size() == 1 && is_surely_narrow(c.text[0]) && c.style == style;
                    });
                for (; plain && place < col; ++place) {
                    body += unicode::to_utf8(at(row, place).text);
                }
            }
            if (place != col) {
                move_to(body, row, col);
            }
            if (cell.style != style) {
                set_style(body, cell.style);
                style = cell.style;
            }
            if (wide) {
                // A terminal may think that it is narrow and leave the old text in the second cell
                body += "  ";
                move_to(body, row, col);
            }
            body += unicode::to_utf8(cell.text);
            // Terminals disagree on the width of many characters; do not let one move the rest
            place = !wide && cell.text.size() == 1 && is_surely_narrow(cell.text[0]) ? col + 1 : -1;
            col += wide ? 2 : 1;
        }
    }
    if (body.empty() && cursor_ == shown_cursor_) {
        return {};
    }
    // The mode 2026 shows the whole update at once; terminals without it ignore the command
    Bytes out = "\x1b[?2026h\x1b[?25l" + body;
    if (style && *style != Style()) {
        out += "\x1b[0m";
    }
    if (cursor_) {
        move_to(out, std::clamp(cursor_->row, 0, size_.rows - 1),
                std::clamp(cursor_->col, 0, size_.cols - 1));
        out += "\x1b[?25h";
    }
    out += "\x1b[?2026l";
    shown_ = cells_;
    shown_cursor_ = cursor_;
    valid_ = true;
    return out;
}

}  // namespace ded
