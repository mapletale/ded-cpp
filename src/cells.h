// How a line of text looks on the screen, cell by cell.
#pragma once

#include <functional>
#include <optional>

#include "textutil.h"

namespace ded {

struct CellPiece {
    enum class Look {
        plain,
        special,   // a mark in place of something that cannot be seen
        emphasis,  // an ordinary letter in place of a "styled" one
    };
    Index index;  // of the character in the line
    Index x;      // its column on the screen
    int width;    // 0 for marks over the letter before
    Text text;    // what to draw
    Look look;
};

// How to draw a character that cannot be seen or that fonts lack. Nothing: as it is.
//
// Zero-width characters and those that change the direction of the text are always shown, so that
// they can be noticed and deleted. show_spaces: unusual spaces are shown too.
std::optional<Text> special_glyph(char32_t ch, bool show_spaces);

// Go through a line from the character start, which is in the column x. visit() returns false to
// stop.
void for_each_cell(TextView line, Index start, Index x, int tab_width, bool show_spaces,
                   const std::function<bool(const CellPiece&)>& visit);

}  // namespace ded
