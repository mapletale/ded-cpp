// Equal parts of two sequences, the way difflib of Python finds them: the longest run first, then
// the same to the left and to the right of it. The results are the same as there.
#pragma once

#include <algorithm>
#include <functional>
#include <span>
#include <unordered_map>
#include <vector>

#include "textutil.h"

namespace ded {

struct EqualRun {
    Index a, b, size;
    bool operator==(const EqualRun&) const = default;
};

template <typename Item>
class SequenceMatcher {
  public:
    // skip_popular: items that are in more than 1% of a long b do not start a run
    SequenceMatcher(std::span<const Item> a, std::span<const Item> b, bool skip_popular) : a_(a), b_(b) {
        for (Index i = 0; i < std::ssize(b); ++i) {
            places_[b[static_cast<size_t>(i)]].push_back(i);
        }
        if (skip_popular && b.size() >= 200) {
            std::erase_if(places_,
                          [&](const auto& entry) { return entry.second.size() > b.size() / 100 + 1; });
        }
    }

    // Runs in order; those that touch are joined.
    std::vector<EqualRun> runs() const {
        struct Part {
            Index a0, a1, b0, b1;
        };
        std::vector<Part> todo{{0, std::ssize(a_), 0, std::ssize(b_)}};
        std::vector<EqualRun> found;
        while (!todo.empty()) {
            const Part part = todo.back();
            todo.pop_back();
            const EqualRun run = longest(part.a0, part.a1, part.b0, part.b1);
            if (run.size == 0) {
                continue;
            }
            found.push_back(run);
            if (part.a0 < run.a && part.b0 < run.b) {
                todo.push_back({part.a0, run.a, part.b0, run.b});
            }
            if (run.a + run.size < part.a1 && run.b + run.size < part.b1) {
                todo.push_back({run.a + run.size, part.a1, run.b + run.size, part.b1});
            }
        }
        std::sort(found.begin(), found.end(), [](const EqualRun& x, const EqualRun& y) { return x.a < y.a; });
        std::vector<EqualRun> out;
        for (const EqualRun& run : found) {
            if (!out.empty() && out.back().a + out.back().size == run.a &&
                out.back().b + out.back().size == run.b) {
                out.back().size += run.size;
            } else {
                out.push_back(run);
            }
        }
        return out;
    }

    // 1: equal, 0: nothing in common
    double ratio() const {
        Index equal = 0;
        for (const EqualRun& run : runs()) {
            equal += run.size;
        }
        return share(equal);
    }
    // Not less than ratio(), and much faster
    double quick_ratio() const {
        std::unordered_map<Item, Index> left;
        for (const Item& item : b_) {
            ++left[item];
        }
        Index equal = 0;
        for (const Item& item : a_) {
            const auto found = left.find(item);
            equal += found != left.end() && found->second-- > 0 ? 1 : 0;
        }
        return share(equal);
    }
    double fastest_ratio() const { return share(std::min(std::ssize(a_), std::ssize(b_))); }

  private:
    double share(Index equal) const {
        const size_t total = a_.size() + b_.size();
        return total == 0 ? 1.0 : 2.0 * static_cast<double>(equal) / static_cast<double>(total);
    }

    EqualRun longest(Index a0, Index a1, Index b0, Index b1) const {
        EqualRun best{a0, b0, 0};
        const auto same = [&](Index i, Index j) {
            return a_[static_cast<size_t>(i)] == b_[static_cast<size_t>(j)];
        };
        // The length of the run that ends at each place of b, for the previous and for this item of a
        std::unordered_map<Index, Index> before;
        std::unordered_map<Index, Index> now;
        for (Index i = a0; i < a1; ++i) {
            now.clear();
            if (const auto places = places_.find(a_[static_cast<size_t>(i)]); places != places_.end()) {
                auto j = std::lower_bound(places->second.begin(), places->second.end(), b0);
                for (; j != places->second.end() && *j < b1; ++j) {
                    const auto shorter = before.find(*j - 1);
                    const Index size = (shorter == before.end() ? 0 : shorter->second) + 1;
                    now[*j] = size;
                    if (size > best.size) {
                        best = {i - size + 1, *j - size + 1, size};
                    }
                }
            }
            std::swap(before, now);
        }
        // Popular items may go on on both sides
        while (best.a > a0 && best.b > b0 && same(best.a - 1, best.b - 1)) {
            best = {best.a - 1, best.b - 1, best.size + 1};
        }
        while (best.a + best.size < a1 && best.b + best.size < b1 &&
               same(best.a + best.size, best.b + best.size)) {
            ++best.size;
        }
        return best;
    }

    std::span<const Item> a_, b_;
    std::unordered_map<Item, std::vector<Index>> places_;  // in b
};

}  // namespace ded
