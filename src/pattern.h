// Search patterns: plain text and regular expressions.
#pragma once

#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

#include "textutil.h"

namespace ded {

struct PatternOptions {
    bool match_case = false;
    bool whole_word = false;
    bool regex = false;
};

// Compared with the regular expressions of Python these are PCRE2: the same for everything common.
class Pattern {
  public:
    class Error : public std::runtime_error {
        using std::runtime_error::runtime_error;
    };

    // Throws Error if the expression is wrong.
    Pattern(TextView query, PatternOptions options);

    struct Match {
        Index begin = 0;
        Index end = 0;
        // Groups in parentheses; group 0 is the whole match. begin is -1 for a group without a match.
        std::vector<textutil::Range> groups;
    };

    // The first match that starts at from or later. The text before it is seen by "look behind".
    // Throws Error if the expression needs too much time.
    std::optional<Match> search(TextView text, Index from = 0) const;
    // A match that starts exactly at the place.
    std::optional<Match> match_at(TextView text, Index at) const;
    // All matches that do not overlap, from left to right.
    std::vector<Match> find_all(TextView text, Index from = 0) const;

    int group_number(TextView name) const;  // -1: there is none
    int group_count() const;

  private:
    std::optional<Match> run(TextView text, Index from, unsigned options) const;
    std::shared_ptr<const struct CompiledPattern> code_;
};

// What a match is replaced with. In a regular expression \1 and \g<name> stand for groups, \n and
// \t for a line end and a tab.
class Replacement {
  public:
    // Throws Pattern::Error if a group does not exist.
    Replacement(TextView text, const Pattern& pattern, bool regex);
    Text expand(TextView line, const Pattern::Match& match) const;

  private:
    struct Part {
        Text text;
        int group = -1;
    };
    std::vector<Part> parts_;
};

}  // namespace ded
