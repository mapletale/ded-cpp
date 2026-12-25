// The differences between two texts, and the screen that shows them side by side.
#pragma once

#include <optional>
#include <vector>

#include "ui.h"

namespace ded {

enum class Difference : uint8_t { same, changed, only_left, only_right };

struct ComparedRow {
    Difference kind;
    Index left, right;  // numbers of lines; -1: there is none
    bool operator==(const ComparedRow&) const = default;
};
struct Comparison {
    std::vector<ComparedRow> rows;
    std::vector<Index> starts;  // the rows where the differences begin
};
Comparison compare_texts(const std::vector<Text>& left, const std::vector<Text>& right);

// What has changed inside two similar lines.
struct ChangedParts {
    std::vector<textutil::Range> left, right;
};
ChangedParts compare_lines(const Text& left, const Text& right);

struct ComparedText {
    Text name;
    const std::vector<Text>& lines;
};
struct PlaceToEdit {
    int side;  // 0: left
    Index line;
};
// Show the texts, which must differ. Returns the line to edit, or nothing.
std::optional<PlaceToEdit> show_comparison(Ui& ui, const ComparedText& left, const ComparedText& right,
                                           int tab_width);

}  // namespace ded
