#include "line_view.h"

#include <algorithm>

namespace ded {
namespace {
constexpr uint8_t kMaxDepth = 250;
}

Index find_shown(const Rows& rows, Index from) {
    const auto it = std::find(rows.begin() + std::min(from, std::ssize(rows)), rows.end(), uint8_t{0});
    return it == rows.end() ? -1 : it - rows.begin();
}

Index find_shown_before(const Rows& rows, Index end) {
    for (Index i = std::min(end, std::ssize(rows)) - 1; i >= 0; --i) {
        if (rows[i] == 0) {
            return i;
        }
    }
    return -1;
}

bool has_hidden(const Rows& rows) {
    return std::any_of(rows.begin(), rows.end(), [](uint8_t v) { return v != 0; });
}

// ---------------------------------------------------------------- Filter
void Filter::insert(Index row, Index count, bool before) {
    rows.insert(rows.begin() + (before ? row : row + 1), static_cast<size_t>(count), uint8_t{0});
}

void Filter::erase(Index first, Index last, Keep keep) {
    uint8_t left = std::min(rows[first], rows[last]);
    if (keep != Keep::neither) {
        left = rows[keep == Keep::first ? first : last];
    }
    rows[first] = left;
    rows.erase(rows.begin() + first + 1, rows.begin() + last + 1);
}

void Filter::replace(Index first, Index last, Index lines, Keep keep) {
    if (last > first) {
        erase(first, last, keep);
    }
    if (lines > 0) {
        insert(first, lines, false);
    }
}

// ---------------------------------------------------------------- Folds
Index Folds::run_end(Index row) const {
    Index i = row + 1;
    while (i < std::ssize(rows) && rows[i] > rows[row]) {
        ++i;
    }
    return i;
}

Index Folds::last_above(Index begin, Index end, uint8_t depth) const {
    for (Index i = end - 1; i >= begin; --i) {
        if (rows[i] < depth) {
            return i;
        }
    }
    return -1;
}

bool Folds::folded(Index row) const {
    return row + 1 < std::ssize(rows) && rows[row + 1] > rows[row];
}

Index Folds::end(Index row) const {
    return folded(row) ? run_end(row) - 1 : row;
}

void Folds::insert(Index row, Index count, bool before) {
    if (!before) {
        unfold(row);  // do not come between a heading and its text
    }
    const uint8_t depth = rows[row];
    rows.insert(rows.begin() + (before ? row : row + 1), static_cast<size_t>(count), depth);
}

void Folds::erase(Index first, Index last, Keep keep) {
    if (keep == Keep::last) {
        // The heading of a folded section goes away without its text: open the section, or the
        // text would stay hidden under whatever stands above
        while (*std::min_element(rows.begin() + first, rows.begin() + last) < rows[last]) {
            unfold(last_above(first, last, rows[last]));
        }
        rows.erase(rows.begin() + first, rows.begin() + last);
        return;
    }
    rows.erase(rows.begin() + first + 1, rows.begin() + last + 1);
    while (unfold(first)) {
    }
}

void Folds::replace(Index first, Index last, Index lines, Keep keep) {
    if (last > first) {
        erase(first, last, keep);
    }
    if (lines > 0) {
        insert(first, lines, false);
    }
}

bool Folds::fold(Index row, Index last) {
    const auto begin = rows.begin() + std::min(row + 1, std::ssize(rows));
    const auto end = rows.begin() + std::min(last + 1, std::ssize(rows));
    if (begin >= end || *std::max_element(begin, end) >= kMaxDepth) {
        return false;
    }
    std::for_each(begin, end, [](uint8_t& v) { ++v; });
    return true;
}

bool Folds::unfold(Index row) {
    if (!folded(row)) {
        return false;
    }
    std::for_each(rows.begin() + row + 1, rows.begin() + run_end(row), [](uint8_t& v) { --v; });
    return true;
}

void Folds::reveal(Index row) {
    while (rows[row] != 0) {
        const Index heading = last_above(0, row, rows[row]);
        if (heading < 0) {
            std::fill(rows.begin(), rows.begin() + row + 1, uint8_t{0});
            break;
        }
        unfold(heading);
    }
}

}  // namespace ded
