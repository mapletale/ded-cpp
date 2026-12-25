// Box drawing with line-art characters that join lines automatically.
#pragma once

#include <array>

namespace ded::boxdraw {

enum Direction { up, down, left, right };
constexpr Direction opposite(Direction d) {
    return d == up ? down : d == down ? up : d == left ? right : left;
}

// What goes out of a cell in each direction: 0 nothing, 1 a single line, 2 a double one.
using Links = std::array<int, 4>;

Links links_of(char32_t ch);
// The character with these links, or the closest one; style is preferred where they disagree.
char32_t character_for(Links links, int style);

}  // namespace ded::boxdraw
