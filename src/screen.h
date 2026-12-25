// The picture on the screen: cells are drawn in memory, and only what has changed is sent.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "bytes.h"

namespace ded {

struct Style {
    int16_t foreground = -1;  // a color of the xterm palette, 0..255; -1: as the terminal has it
    int16_t background = -1;
    bool bold = false;
    bool underline = false;
    bool reverse = false;
    bool operator==(const Style&) const = default;
};

struct ScreenSize {
    int rows = 24;
    int cols = 80;
    bool operator==(const ScreenSize&) const = default;
};

class Screen {
  public:
    explicit Screen(ScreenSize size) { resize(size); }
    ScreenSize size() const { return size_; }
    void resize(ScreenSize size);  // the picture is empty after this

    // Draw text, cut at the width or at the edge of the screen. Characters that could confuse a
    // terminal become "?". Returns the number of columns used.
    int put(int row, int col, TextView text, const Style& style, int width = 1 << 20);
    void fill(int row, int col, int width, const Style& style, char32_t ch = U' ');
    // Change only the look of what is there.
    void restyle(int row, int col, int width, const Style& style);
    void clear(const Style& style = {});
    struct Place {
        int row, col;
        bool operator==(const Place&) const = default;
    };
    void set_cursor(std::optional<Place> at) { cursor_ = at; }  // nothing: hidden

    // What to send to the terminal to show the changes; empty if there are none.
    Bytes update();
    // The terminal may show anything now: draw everything again next time.
    void invalidate() { valid_ = false; }

    Text row_text(int row) const;
    const Style& style_at(int row, int col) const { return at(row, col).style; }

  private:
    struct Cell {
        Text text = U" ";  // a character and marks over it; empty: the right half of a wide one
        Style style;
        bool operator==(const Cell&) const = default;
    };
    Cell& at(int row, int col) { return cells_[static_cast<size_t>(row * size_.cols + col)]; }
    const Cell& at(int row, int col) const { return cells_[static_cast<size_t>(row * size_.cols + col)]; }
    void break_wide(int row, int col);
    bool is_wide(int row, int col) const {
        return col + 1 < size_.cols && !at(row, col).text.empty() && at(row, col + 1).text.empty();
    }

    ScreenSize size_;
    std::vector<Cell> cells_;
    std::vector<Cell> shown_;
    std::optional<Place> cursor_;
    std::optional<Place> shown_cursor_;
    bool valid_ = false;
};

}  // namespace ded
