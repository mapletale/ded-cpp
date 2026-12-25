// Sections of a text for folding: Markdown and prose are divided by headings, code and outlines by
// indentation.
#pragma once

#include <optional>
#include <vector>

#include "line_view.h"
#include "packed_text.h"
#include "textutil.h"

namespace ded::outline {

struct Section {
    Index heading;
    Index last;
    auto operator<=>(const Section&) const = default;
};

enum class Style { prose, markdown, code };

// All sections, also those inside other sections, sorted.
std::vector<Section> sections(const Lines& lines, Style style, int tab_width);
// The innermost section with the line in it.
std::optional<Section> section_at(const Lines& lines, Index row, Style style, int tab_width);
// The depth of every line for Folds when all these sections are folded.
Rows fold_rows(const std::vector<Section>& sections, Index size);

}  // namespace ded::outline
