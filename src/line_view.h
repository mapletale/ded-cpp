// Which lines of a text are hidden: the line filter and folded sections.
//
// One byte per line, 0 = shown. The buffer reports every edit that adds or removes lines.
#pragma once

#include <cstdint>
#include <vector>

#include "textutil.h"

namespace ded {

using Rows = std::vector<uint8_t>;

enum class Keep { neither, first, last };

// Next and previous shown line; -1 if there is none.
Index find_shown(const Rows& rows, Index from);
Index find_shown_before(const Rows& rows, Index end);
bool has_hidden(const Rows& rows);

// Only some lines are shown. Lines added while it is on are always shown.
class Filter {
  public:
    explicit Filter(Rows hidden) : rows(std::move(hidden)) {}
    // Lines were added after row, or before it.
    void insert(Index row, Index count, bool before);
    // Lines first..last became one. keep: the line that is left unchanged, if there is one.
    void erase(Index first, Index last, Keep keep);
    // Other text in place of the lines, with this many lines after the first one.
    void replace(Index first, Index last, Index lines, Keep keep);
    void reveal(Index row) { rows[row] = 0; }
    Rows rows;
};

// Folded sections, possibly one inside another. The byte is the number of folded sections around
// the line; a heading is a line followed by a deeper one.
class Folds {
  public:
    explicit Folds(Rows depth) : rows(std::move(depth)) {}
    void insert(Index row, Index count, bool before);
    void erase(Index first, Index last, Keep keep);
    void replace(Index first, Index last, Index lines, Keep keep);
    bool folded(Index row) const;
    Index end(Index row) const;        // last line of the section folded under row, or row
    bool fold(Index row, Index last);  // hide the lines after row
    bool unfold(Index row);            // open one level; sections folded inside stay folded
    void reveal(Index row);            // open every section around the row
    Rows rows;

  private:
    Index run_end(Index row) const;
    Index last_above(Index begin, Index end, uint8_t depth) const;
};

}  // namespace ded
