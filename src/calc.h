// The calculator: expressions as people write them, and the sum of numbers in a text.
#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "big_integer.h"
#include "textutil.h"

namespace ded::calc {

inline constexpr size_t kLongest = 500;  // expression, in characters

class Error : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The answer as text. "12*3+4", "200 + 10%", "2^64", "1 000 000 / 7", "1,5 * 2" (with a comma in the
// answer), "sqrt(2)". Whole numbers are exact. Throws Error if it cannot be calculated.
Text evaluate(TextView expression);

struct Found {
    Text expression;
    Text answer;
};
// The longest expression at the end of a line, before "=" if there is one.
std::optional<Found> evaluate_tail(TextView line);

// A number with a decimal point, exact.
struct Decimal {
    BigInteger digits;
    int places = 0;  // after the point; negative: zeros before it
    // With at least as many places as there are.
    Text to_text(bool comma) const;
};
int compare(const Decimal& a, const Decimal& b);
// All numbers in a text, also "1 234,56" and "-7.5".
std::vector<Decimal> numbers(TextView text);
Decimal sum(const std::vector<Decimal>& numbers);
Decimal average(const std::vector<Decimal>& numbers);

}  // namespace ded::calc
