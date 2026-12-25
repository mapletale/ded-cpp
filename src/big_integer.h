// Whole numbers of any size, for the calculator.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ded {

class BigInteger {
  public:
    BigInteger() = default;
    BigInteger(int64_t value);  // NOLINT: numbers are written as they are
    static BigInteger from_digits(std::string_view digits, uint32_t base);
    static BigInteger from_double(double value);  // the fraction is dropped; the number must be finite

    bool is_zero() const { return limbs_.empty(); }
    bool is_negative() const { return negative_; }
    bool is_odd() const { return !limbs_.empty() && (limbs_[0] & 1U) != 0; }
    size_t bit_length() const;
    std::optional<int64_t> small() const;  // if it fits
    std::string to_string() const;
    // The nearest double; an infinity if the number is too large.
    double to_double() const;
    // The nearest double to a/b.
    static double divide(const BigInteger& a, const BigInteger& b);

    BigInteger operator-() const;
    BigInteger abs() const { return negative_ ? -*this : *this; }
    friend BigInteger operator+(const BigInteger& a, const BigInteger& b);
    friend BigInteger operator-(const BigInteger& a, const BigInteger& b);
    friend BigInteger operator*(const BigInteger& a, const BigInteger& b);
    struct Division;
    // Rounded down, as in Python: the remainder has the sign of the divisor, which must not be zero.
    static Division divide_down(const BigInteger& a, const BigInteger& b);
    static BigInteger power(BigInteger base, uint64_t exponent);

    bool operator==(const BigInteger&) const = default;
    std::strong_ordering operator<=>(const BigInteger& other) const;

  private:
    using Limbs = std::vector<uint32_t>;  // from the lowest
    static int compare(const Limbs& a, const Limbs& b);
    static Limbs add(const Limbs& a, const Limbs& b);
    static Limbs subtract(const Limbs& a, const Limbs& b);  // a is not less than b
    static Limbs divide(const Limbs& a, const Limbs& b, Limbs& remainder);
    static BigInteger make(Limbs limbs, bool negative);
    BigInteger shifted_left(size_t bits) const;

    Limbs limbs_;
    bool negative_ = false;
};

struct BigInteger::Division {
    BigInteger quotient, remainder;
};

}  // namespace ded
