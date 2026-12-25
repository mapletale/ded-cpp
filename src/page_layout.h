// A book as lines and pages of a given size.
#pragma once

#include <vector>

#include "books.h"
#include "textutil.h"

namespace ded::books {

constexpr Index kTitlePage = -1;  // instead of a number of a chapter

struct Line {
    enum class Style : uint8_t { text, heading, title, quote, author, blank, separator };
    Text text = {};
    Style style = Style::blank;
    Index chapter = kTitlePage;
    Index block = 0;  // -1: the title of the chapter
    int col = 0;      // on the page
    bool new_page = false;
};

// Lines for pages of this width, at least 10. Justified: words are stretched to the right edge.
std::vector<Line> lay_out(const Book& book, Index width, bool justify);

// Pages as ranges of lines, always at least one. Chapters start on a new page, a page does not start
// with an empty line, and a heading does not stay alone at the bottom.
std::vector<textutil::Range> paginate(const std::vector<Line>& lines, Index height);

}  // namespace ded::books
