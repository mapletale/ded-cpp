#include "outline.h"

#include <algorithm>
#include <map>

#include "pattern.h"
#include "unicode.h"

namespace ded::outline {
namespace {

constexpr Index kLongestHeading = 70;  // a heading fits on one line
constexpr int kDeepest = 200;

struct Heading {
    Index row;
    Index level;
};

Pattern make(TextView expression, bool match_case) {
    return {expression, {.match_case = match_case, .whole_word = false, .regex = true}};
}

struct Patterns {
    Pattern markdown = make(UR"(^ {0,3}(#{1,6})(?:\s|$))", true);
    Pattern fence = make(UR"(^ {0,3}(```|~~~))", true);
    Pattern volume = make(
        UR"(^(?:книга|том|часть|book|volume|part|livre|tome|partie)\s+(?:(?:\d{1,3}|[IVXLC]{1,7})\b.*|\w+)$)",
        false);
    Pattern chapter = make(
        UR"(^(?:(?:глава|раздел|chapter|section|chapitre)\s+(?:(?:\d{1,3}|[IVXLC]{1,7})\b.*|\w+)|(?:пролог|эпилог|предисловие|послесловие|введение|заключение|prologue|epilogue|preface|foreword|introduction|afterword|conclusion|épilogue|préface)\W*)$)",
        false);
    Pattern numbered = make(UR"(^(\d{1,3}(?:\.\d{1,3})*)\.?\s+[^\W\d_].*$)", true);
    Pattern roman = make(UR"(^[IVXLC]{1,7}\.?$)", true);
};

const Patterns& patterns() {
    static const Patterns all;
    return all;
}

bool is_shouted(TextView text) {
    const bool upper = std::any_of(text.begin(), text.end(), unicode::is_upper) &&
                       std::none_of(text.begin(), text.end(), unicode::is_lower);
    return upper && std::count_if(text.begin(), text.end(), unicode::is_letter) >= 3;
}

// alone: an empty line follows. A number starts a heading only then, not in a list.
Index prose_level(TextView line, bool alone) {
    const TextView text = textutil::strip(line);
    if (text.empty() || std::ssize(text) > kLongestHeading || text.back() == U',' || text.back() == U';') {
        return 0;
    }
    if (patterns().volume.search(text)) {
        return 1;
    }
    if (patterns().chapter.search(text)) {
        return 2;
    }
    if (alone && patterns().roman.search(text)) {
        return 3;
    }
    if (alone) {
        if (const auto match = patterns().numbered.search(text)) {
            const TextView number = text.substr(0, static_cast<size_t>(match->groups[1].end));
            return 2 + static_cast<Index>(std::count(number.begin(), number.end(), U'.'));
        }
    }
    return is_shouted(text) ? 2 : 0;
}

std::vector<Heading> headings(const Lines& lines, Style style) {
    std::vector<Heading> out;
    char32_t fence = 0;  // the character of the fence around a block of code
    bool blank = true;   // headings of a plain text stand after an empty line
    for (Index row = 0; row < static_cast<Index>(lines.size()); ++row) {
        const Text& line = lines[row];
        if (textutil::is_blank(line)) {
            blank = true;
            continue;
        }
        if (line.find_first_of(U"#`~") != Text::npos) {
            const auto mark = patterns().fence.search(line);
            const char32_t character = mark ? line[mark->groups[1].begin] : 0;
            if (mark && (fence == 0 || fence == character)) {
                fence = fence != 0 ? 0 : character;
            } else if (fence == 0) {
                if (const auto match = patterns().markdown.search(line)) {
                    out.push_back({row, match->groups[1].end - match->groups[1].begin});
                    blank = false;
                    continue;
                }
            }
        }
        if (style == Style::prose && blank && fence == 0 && line.size() < 200) {
            const bool alone =
                row + 1 < static_cast<Index>(lines.size()) && textutil::is_blank(lines[row + 1]);
            if (const Index level = prose_level(line, alone); level != 0) {
                out.push_back({row, level});
            }
        }
        blank = false;
    }
    return out;
}

std::vector<Section> by_headings(const std::vector<Heading>& heads, Index size) {
    std::vector<Section> out;
    std::vector<Heading> open;
    const auto close = [&](Index last) {
        if (last > open.back().row) {
            out.push_back({open.back().row, last});
        }
        open.pop_back();
    };
    for (const Heading& head : heads) {
        while (!open.empty() && open.back().level >= head.level) {
            close(head.row - 1);
        }
        open.push_back(head);
    }
    while (!open.empty()) {
        close(size - 1);
    }
    return out;
}

// -1 for an empty line.
Index indent_of(TextView line, int tab_width) {
    Index x = 0;
    for (const char32_t ch : line) {
        if (!unicode::is_space(ch)) {
            return x;
        }
        x += ch == U'\t' ? tab_width - x % tab_width : 1;
    }
    return -1;
}

std::vector<Section> by_indent(const Lines& lines, int tab_width) {
    std::vector<Section> out;
    std::vector<Heading> open;
    Index last = -1;  // the last line that is not empty
    const auto close = [&](const Heading& head) {
        if (last > head.row) {
            out.push_back({head.row, last});
        }
    };
    for (Index row = 0; row < static_cast<Index>(lines.size()); ++row) {
        const Index indent = indent_of(lines[row], tab_width);
        if (indent < 0) {
            continue;
        }
        while (!open.empty() && open.back().level >= indent) {
            close(open.back());
            open.pop_back();
        }
        open.push_back({row, indent});
        last = row;
    }
    std::for_each(open.begin(), open.end(), close);
    return out;
}

std::optional<Section> indented_section(const Lines& lines, Index row, Index indent, int tab_width) {
    Index last = row;
    for (Index i = row + 1; i < static_cast<Index>(lines.size()); ++i) {
        const Index other = indent_of(lines[i], tab_width);
        if (other < 0) {
            continue;
        }
        if (other <= indent) {
            break;
        }
        last = i;
    }
    return last > row ? std::optional(Section{row, last}) : std::nullopt;
}

}  // namespace

std::vector<Section> sections(const Lines& lines, Style style, int tab_width) {
    const auto heads = style == Style::code ? std::vector<Heading>() : headings(lines, style);
    auto out =
        heads.empty() ? by_indent(lines, tab_width) : by_headings(heads, static_cast<Index>(lines.size()));
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<Section> section_at(const Lines& lines, Index row, Style style, int tab_width) {
    if (style != Style::code) {
        const auto heads = headings(lines, style);
        if (!heads.empty()) {
            std::optional<Section> best;
            for (const Section& section : by_headings(heads, static_cast<Index>(lines.size()))) {
                if (section.heading <= row && row <= section.last &&
                    (!best || section.heading > best->heading)) {
                    best = section;
                }
            }
            return best;
        }
    }
    while (row > 0 && indent_of(lines[row], tab_width) < 0) {
        --row;
    }
    Index indent = indent_of(lines[row], tab_width);
    if (indent < 0) {
        return std::nullopt;
    }
    while (true) {
        if (const auto section = indented_section(lines, row, indent, tab_width)) {
            return section;
        }
        Index above = -1;
        do {
            --row;
            above = row >= 0 ? indent_of(lines[row], tab_width) : -1;
        } while (row >= 0 && (above < 0 || above >= indent));
        if (row < 0) {
            return std::nullopt;
        }
        indent = above;
    }
}

Rows fold_rows(const std::vector<Section>& sections, Index size) {
    std::map<Index, int> steps;
    for (const Section& section : sections) {
        ++steps[section.heading + 1];
        --steps[section.last + 1];
    }
    Rows rows;
    int depth = 0;
    for (const auto& [row, step] : steps) {
        rows.resize(static_cast<size_t>(row), static_cast<uint8_t>(std::min(depth, kDeepest)));
        depth += step;
    }
    rows.resize(static_cast<size_t>(size), 0);
    return rows;
}

}  // namespace ded::outline
