#include "textutil.h"

#include <algorithm>

#include "unicode.h"

namespace ded::textutil {
namespace {

Index width_at(char32_t ch, Index x, int tab_width) {
    // Most letters of Latin, Greek and Cyrillic, without a look into the tables: lines may be very long
    if ((ch >= U' ' && ch < 0x7F) || (ch > 0x7F && ch < 0x300) || (ch >= 0x370 && ch < 0x483) ||
        (ch > 0x489 && ch < 0x590)) {
        return 1;
    }
    return ch == U'\t' ? tab_width - x % tab_width : unicode::width(ch);
}

bool is_plain_space(char32_t ch) {
    return ch == U' ' || ch == U'\t';
}

}  // namespace

Index col_to_x(TextView line, Index col, int tab_width) {
    return column_after(line.substr(0, static_cast<size_t>(std::max<Index>(col, 0))), 0, tab_width);
}

Index column_after(TextView part, Index x, int tab_width) {
    for (const char32_t ch : part) {
        x += width_at(ch, x, tab_width);
    }
    return x;
}

Index x_to_col(TextView line, Index x, int tab_width) {
    if (x <= 0) {
        return 0;
    }
    Index at = 0;
    for (Index i = 0; i < std::ssize(line); ++i) {
        const Index width = width_at(line[i], at, tab_width);
        if (at + width > x) {
            return i;
        }
        at += width;
    }
    return std::ssize(line);
}

Index display_width(TextView text, int tab_width) {
    return col_to_x(text, std::ssize(text), tab_width);
}

bool is_styled(char32_t ch) {
    return ch >= 0x1D400 && ch <= 0x1D7FF;
}

std::vector<Index> wrap_points(TextView line, Index width, int tab_width) {
    width = std::max<Index>(2, width);
    std::vector<Index> starts{0};
    Index row_start = 0;
    Index row_x = 0;
    Index last_space = -1;
    Index space_x = 0;  // the column right after that space
    Index x = 0;
    for (Index i = 0; i < std::ssize(line);) {
        const Index cells = width_at(line[i], x, tab_width);
        if (x + cells - row_x > width && i > row_start) {
            const bool by_word = last_space >= row_start;
            row_start = by_word ? last_space + 1 : i;
            row_x = row_start == i ? x : space_x;
            starts.push_back(row_start);
            last_space = -1;
            continue;
        }
        x += cells;
        if (is_plain_space(line[i])) {
            last_space = i;
            space_x = x;
        }
        ++i;
    }
    return starts;
}

Index word_left(TextView line, Index col) {
    while (col > 0 && !unicode::is_word(line[col - 1])) {
        --col;
    }
    while (col > 0 && unicode::is_word(line[col - 1])) {
        --col;
    }
    return col;
}

Index word_right(TextView line, Index col) {
    const Index size = std::ssize(line);
    while (col < size && unicode::is_word(line[col])) {
        ++col;
    }
    while (col < size && !unicode::is_word(line[col])) {
        ++col;
    }
    return col;
}

Range word_bounds(TextView line, Index col) {
    const Index size = std::ssize(line);
    Range word{std::min(col, size), std::min(col, size)};
    while (word.begin > 0 && unicode::is_word(line[word.begin - 1])) {
        --word.begin;
    }
    while (word.end < size && unicode::is_word(line[word.end])) {
        ++word.end;
    }
    return word;
}

TextView leading_space(TextView line) {
    const size_t end = line.find_first_not_of(U" \t");
    return line.substr(0, end);
}

bool is_blank(TextView line) {
    return std::all_of(line.begin(), line.end(), unicode::is_space);
}

TextView strip(TextView text, TextView characters) {
    const size_t first = text.find_first_not_of(characters);
    if (first == TextView::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(characters) - first + 1);
}

TextView strip(TextView text) {
    while (!text.empty() && unicode::is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && unicode::is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

std::vector<Text> split_words(TextView text) {
    std::vector<Text> words;
    size_t at = text.find_first_not_of(U" \t");
    while (at != TextView::npos) {
        const size_t end = std::min(text.find_first_of(U" \t", at), text.size());
        words.emplace_back(text.substr(at, end - at));
        at = text.find_first_not_of(U" \t", end);
    }
    return words;
}

std::vector<Text> split_lines(TextView text) {
    std::vector<Text> lines;
    size_t start = 0;
    while (true) {
        const size_t end = text.find(U'\n', start);
        lines.emplace_back(text.substr(start, end - start));
        if (end == TextView::npos) {
            return lines;
        }
        start = end + 1;
    }
}

Text join(const std::vector<Text>& parts, TextView separator) {
    size_t size = 0;
    for (const Text& part : parts) {
        size += part.size() + separator.size();
    }
    Text out;
    out.reserve(size);
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) {
            out += separator;
        }
        out += parts[i];
    }
    return out;
}

Text justify_words(const std::vector<Text>& words, Index width, TextView indent) {
    const Index gaps = std::ssize(words) - 1;
    Index spaces = width - display_width(indent);
    for (const Text& word : words) {
        spaces -= display_width(word);
    }
    if (gaps < 1 || spaces < gaps) {
        return Text(indent) + join(words, U" ");
    }
    Text out(indent);
    for (Index i = 0; i <= gaps; ++i) {
        out += words[i];
        if (i < gaps) {
            out.append(static_cast<size_t>(spaces / gaps + (i < spaces % gaps ? 1 : 0)), U' ');
        }
    }
    return out;
}

std::vector<Text> wrap_words(const std::vector<Text>& words, Index width, TextView first_indent,
                             TextView rest_indent, bool justify) {
    std::vector<Text> out;
    std::vector<Text> row;
    TextView indent = first_indent;
    Index used = display_width(indent);
    const auto finish = [&](bool last) {
        out.push_back(justify && !last ? justify_words(row, width, indent) : Text(indent) + join(row, U" "));
    };
    for (const Text& word : words) {
        const Index cells = display_width(word);
        if (!row.empty() && used + cells + 1 > width) {
            finish(false);
            indent = rest_indent;
            row.clear();
            used = display_width(indent);
        }
        used += cells + (row.empty() ? 0 : 1);
        row.push_back(word);
    }
    if (!row.empty() || out.empty()) {
        finish(true);
    }
    return out;
}

}  // namespace ded::textutil
