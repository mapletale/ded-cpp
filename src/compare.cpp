#include "compare.h"

#include <algorithm>
#include <numeric>

#include "sequence_matcher.h"
#include "unicode.h"

namespace ded {
namespace {

constexpr Index kSmall = 4'000'000;  // lines by lines that may be compared exactly
constexpr Index kPairing = 2500;     // the same for finding similar lines in a changed part
constexpr Index kPairingCharacters = 1'000'000;

struct Part {
    Index a0, a1, b0, b1;
    Index width() const { return a1 - a0; }
    Index height() const { return b1 - b0; }
};

const PackedText& at(const Lines& lines, Index i) {
    return lines.packed[static_cast<size_t>(i)];
}

// Pairs of lines that occur exactly once on both sides: the longest chain that keeps the order.
std::vector<std::pair<Index, Index>> anchors(const Lines& a, const Lines& b, const Part& part) {
    const auto once = [](const Lines& lines, Index from, Index to) {
        std::unordered_map<PackedText, Index> seen;
        for (Index i = from; i < to; ++i) {
            const auto [found, is_new] = seen.try_emplace(at(lines, i), i);
            if (!is_new) {
                found->second = -1;
            }
        }
        return seen;
    };
    const auto left = once(a, part.a0, part.a1);
    const auto right = once(b, part.b0, part.b1);
    std::vector<std::pair<Index, Index>> pairs;
    for (const auto& [line, i] : left) {
        if (const auto found = right.find(line); i >= 0 && found != right.end() && found->second >= 0) {
            pairs.emplace_back(i, found->second);
        }
    }
    std::sort(pairs.begin(), pairs.end());
    std::vector<Index> tails;  // the smallest last line of b of a chain of each length
    std::vector<Index> ends;   // and the number of that pair
    std::vector<Index> back;   // the pair before each one
    for (Index k = 0; k < std::ssize(pairs); ++k) {
        const Index j = pairs[static_cast<size_t>(k)].second;
        const auto place =
            static_cast<size_t>(std::lower_bound(tails.begin(), tails.end(), j) - tails.begin());
        if (place == tails.size()) {
            tails.push_back(j);
            ends.push_back(k);
        } else {
            tails[place] = j;
            ends[place] = k;
        }
        back.push_back(place > 0 ? ends[place - 1] : -1);
    }
    std::vector<std::pair<Index, Index>> out;
    for (Index k = ends.empty() ? -1 : ends.back(); k >= 0; k = back[static_cast<size_t>(k)]) {
        out.push_back(pairs[static_cast<size_t>(k)]);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

// Equal runs of two texts in order. Lines that occur once in both are matched first and cut the work
// into small pieces, so long texts with few differences take no longer than reading them.
std::vector<EqualRun> equal_runs(const Lines& a, const Lines& b) {
    struct Work {
        Part part;
        std::optional<EqualRun> found;
    };
    std::vector<EqualRun> out;
    std::vector<Work> todo{{{0, static_cast<Index>(a.size()), 0, static_cast<Index>(b.size())}, {}}};
    while (!todo.empty()) {
        const Work work = todo.back();
        todo.pop_back();
        if (work.found) {
            out.push_back(*work.found);
            continue;
        }
        Part part = work.part;
        const Part whole = part;
        while (part.a0 < part.a1 && part.b0 < part.b1 && at(a, part.a0) == at(b, part.b0)) {
            ++part.a0;
            ++part.b0;
        }
        if (part.a0 > whole.a0) {
            out.push_back({whole.a0, whole.b0, part.a0 - whole.a0});
        }
        while (part.a1 > part.a0 && part.b1 > part.b0 && at(a, part.a1 - 1) == at(b, part.b1 - 1)) {
            --part.a1;
            --part.b1;
        }
        if (part.a1 < whole.a1) {
            todo.push_back({{}, EqualRun{part.a1, part.b1, whole.a1 - part.a1}});
        }
        if (part.a0 >= part.a1 || part.b0 >= part.b1) {
            continue;
        }
        const bool exact = part.width() * part.height() <= kSmall;
        std::vector<std::pair<Index, Index>> cuts;
        if (!exact) {
            cuts = anchors(a, b, part);
        }
        if (cuts.empty()) {
            const auto piece = [](const Lines& lines, Index from, Index to) {
                return std::span(lines.packed)
                    .subspan(static_cast<size_t>(from), static_cast<size_t>(to - from));
            };
            const SequenceMatcher<PackedText> matcher(piece(a, part.a0, part.a1), piece(b, part.b0, part.b1),
                                                      !exact);
            for (const EqualRun& run : matcher.runs()) {
                out.push_back({part.a0 + run.a, part.b0 + run.b, run.size});
            }
            continue;
        }
        cuts.emplace_back(part.a1, part.b1);
        std::vector<Work> parts;
        for (const auto& [x, y] : cuts) {
            parts.push_back({{part.a0, x, part.b0, y}, {}});
            part.a0 = x;
            part.b0 = y;
        }
        todo.insert(todo.end(), parts.rbegin(), parts.rend());
    }
    return out;
}

template <typename Item>
double similarity_of(std::span<const Item> x, std::span<const Item> y) {
    const SequenceMatcher<Item> matcher(x, y, false);
    if (matcher.fastest_ratio() < 0.5 || matcher.quick_ratio() < 0.5) {
        return 0;
    }
    const double ratio = matcher.ratio();
    return ratio >= 0.5 ? ratio : 0;
}

std::vector<Text> words_of(TextView text) {  // between spaces of any kind
    std::vector<Text> out;
    for (size_t i = 0; i < text.size();) {
        const size_t start = i;
        while (i < text.size() && !unicode::is_space(text[i])) {
            ++i;
        }
        if (i > start) {
            out.emplace_back(text.substr(start, i - start));
        }
        ++i;
    }
    return out;
}

// From 0.5 to 1, or 0
double similarity(TextView x, TextView y) {
    x = textutil::strip(x);
    y = textutil::strip(y);
    if (x == y) {
        return 1;
    }
    if (x.empty() || y.empty()) {
        return 0;
    }
    if (x.size() + y.size() <= 400) {
        return similarity_of<char32_t>({x.data(), x.size()}, {y.data(), y.size()});
    }
    const std::vector<Text> a = words_of(x);  // a paragraph: by words
    const std::vector<Text> b = words_of(y);
    return a.size() + b.size() > 2000 ? 0 : similarity_of<Text>(a, b);
}

// Rows for a changed part: similar lines stand opposite each other.
void pair_lines(const Lines& a, const Lines& b, const Part& part, std::vector<ComparedRow>& out) {
    const Index n = part.width();
    const Index m = part.height();
    const auto left = [&](Index from) {
        for (Index i = from; i < n; ++i) {
            out.push_back({Difference::only_left, part.a0 + i, -1});
        }
    };
    const auto right = [&](Index from) {
        for (Index j = from; j < m; ++j) {
            out.push_back({Difference::only_right, -1, part.b0 + j});
        }
    };
    const auto length = [](const Lines& lines, Index from, Index to) {
        return std::accumulate(
            lines.packed.begin() + from, lines.packed.begin() + to, Index{0},
            [](Index sum, const PackedText& line) { return sum + static_cast<Index>(line.size()); });
    };
    if (n == 0 || m == 0) {
        left(0);
        right(0);
        return;
    }
    if (n * m > kPairing || (n == 1 && m == 1) ||
        n * length(b, part.b0, part.b1) + m * length(a, part.a0, part.a1) > kPairingCharacters) {
        const Index both = std::min(n, m);
        for (Index i = 0; i < both; ++i) {
            out.push_back({Difference::changed, part.a0 + i, part.b0 + i});
        }
        left(both);
        right(both);
        return;
    }
    // The best sum of similarities for the rest of both parts
    const auto cell = [m](Index i, Index j) { return static_cast<size_t>(i * (m + 1) + j); };
    std::vector<double> similar(static_cast<size_t>((n + 1) * (m + 1)), 0.0);
    std::vector<double> best = similar;
    for (Index i = n - 1; i >= 0; --i) {
        for (Index j = m - 1; j >= 0; --j) {
            const double here = similarity(a[part.a0 + i], b[part.b0 + j]);
            similar[cell(i, j)] = here;
            best[cell(i, j)] = std::max({best[cell(i + 1, j)], best[cell(i, j + 1)],
                                         here > 0 ? here + best[cell(i + 1, j + 1)] : 0.0});
        }
    }
    Index i = 0;
    Index j = 0;
    while (i < n && j < m) {
        const double here = similar[cell(i, j)];
        if (here > 0 && best[cell(i, j)] == here + best[cell(i + 1, j + 1)]) {
            out.push_back({Difference::changed, part.a0 + i++, part.b0 + j++});
        } else if (best[cell(i, j)] == best[cell(i + 1, j)]) {
            out.push_back({Difference::only_left, part.a0 + i++, -1});
        } else {
            out.push_back({Difference::only_right, -1, part.b0 + j++});
        }
    }
    left(i);
    right(j);
}

// Words, runs of spaces and single characters
std::vector<Text> tokens_of(const Text& line) {
    std::vector<Text> out;
    const auto kind = [](char32_t ch) { return unicode::is_word(ch) ? 1 : unicode::is_space(ch) ? 2 : 0; };
    for (size_t i = 0; i < line.size();) {
        size_t end = i + 1;
        while (kind(line[i]) != 0 && end < line.size() && kind(line[end]) == kind(line[i])) {
            ++end;
        }
        out.push_back(line.substr(i, end - i));
        i = end;
    }
    return out;
}

}  // namespace

Comparison compare_texts(const Lines& left, const Lines& right) {
    Comparison out;
    std::vector<EqualRun> runs = equal_runs(left, right);
    runs.push_back({static_cast<Index>(left.size()), static_cast<Index>(right.size()), 0});
    Index i = 0;
    Index j = 0;
    for (const EqualRun& run : runs) {
        if (run.a > i || run.b > j) {
            // Parts that touch are one difference, not two
            if (out.rows.empty() || out.rows.back().kind == Difference::same) {
                out.starts.push_back(std::ssize(out.rows));
            }
            pair_lines(left, right, {i, run.a, j, run.b}, out.rows);
        }
        for (Index n = 0; n < run.size; ++n) {
            out.rows.push_back({Difference::same, run.a + n, run.b + n});
        }
        i = run.a + run.size;
        j = run.b + run.size;
    }
    return out;
}

ChangedParts compare_lines(const Text& left, const Text& right) {
    const std::vector<Text> a = tokens_of(left);
    const std::vector<Text> b = tokens_of(right);
    if (a.size() > 500 || b.size() > 500) {
        return {{{0, std::ssize(left)}}, {{0, std::ssize(right)}}};
    }
    ChangedParts out;
    std::vector<EqualRun> runs = SequenceMatcher<Text>(a, b, false).runs();
    runs.push_back({std::ssize(a), std::ssize(b), 0});
    struct Side {
        const std::vector<Text>& tokens;
        std::vector<textutil::Range>& changed;
        Index token = 0;
        Index col = 0;
        void go(Index to, bool equal) {
            const Index start = col;
            for (; token < to; ++token) {
                col += std::ssize(tokens[static_cast<size_t>(token)]);
            }
            if (!equal && col > start) {
                changed.push_back({start, col});
            }
        }
    };
    Side x{a, out.left};
    Side y{b, out.right};
    for (const EqualRun& run : runs) {
        x.go(run.a, false);
        y.go(run.b, false);
        x.go(run.a + run.size, true);
        y.go(run.b + run.size, true);
    }
    return out;
}

}  // namespace ded
