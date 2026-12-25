// Columns, words and wrapping of a line of text.
#pragma once

#include <cstddef>
#include <vector>

#include "bytes.h"

namespace ded {

// Numbers of lines and characters. Signed, because differences are taken all the time.
using Index = std::ptrdiff_t;

struct Position {
    Index row = 0;
    Index col = 0;
    auto operator<=>(const Position&) const = default;
};

namespace textutil {

// Index of a character -> its column on the screen.
Index col_to_x(TextView line, Index col, int tab_width);
// The column where a part of a line ends that starts in the column x.
Index column_after(TextView part, Index x, int tab_width);
// Column on the screen -> index of the character that covers it.
Index x_to_col(TextView line, Index x, int tab_width);
Index display_width(TextView text, int tab_width = 8);

// "Styled" letters and digits (U+1D400..U+1D7FF): 𝗯𝗼𝗹𝗱, 𝘪𝘵𝘢𝘭𝘪𝘤. Chat apps use them as fake bold text.
bool is_styled(char32_t ch);

// The starts of the rows of the screen when a line is wrapped at the width by words.
std::vector<Index> wrap_points(TextView line, Index width, int tab_width);

Index word_left(TextView line, Index col);
Index word_right(TextView line, Index col);
struct Range {
    Index begin;
    Index end;
    bool operator==(const Range&) const = default;
};
// The word under the cursor, or an empty range.
Range word_bounds(TextView line, Index col);

TextView leading_space(TextView line);               // spaces and tabs
bool is_blank(TextView line);                        // nothing but spaces of any kind
TextView strip(TextView text, TextView characters);  // from both ends
TextView strip(TextView text);                       // spaces of any kind
// A part of a temporary text must not outlive it, so these give a copy.
inline Text leading_space(Text&& line) {
    return Text(leading_space(TextView(line)));
}
inline Text strip(Text&& text, TextView characters) {
    return Text(strip(TextView(text), characters));
}
inline Text strip(Text&& text) {
    return Text(strip(TextView(text)));
}

// Words between spaces and tabs only: no-break and other special spaces are a part of the text.
std::vector<Text> split_words(TextView text);
std::vector<Text> split_lines(TextView text);
Text join(const std::vector<Text>& parts, TextView separator);

// Stretch words to the width.
Text justify_words(const std::vector<Text>& words, Index width, TextView indent = {});
// Put words into lines no wider than the width.
std::vector<Text> wrap_words(const std::vector<Text>& words, Index width, TextView first_indent,
                             TextView rest_indent, bool justify);

}  // namespace textutil
}  // namespace ded
