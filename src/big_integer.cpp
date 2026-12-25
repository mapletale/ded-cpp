#include "big_integer.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace ded {
namespace {

void trim(std::vector<uint32_t>& limbs) {
    while (!limbs.empty() && limbs.back() == 0) {
        limbs.pop_back();
    }
}

// limbs = limbs * factor + carry
void multiply_add(std::vector<uint32_t>& limbs, uint32_t factor, uint32_t carry) {
    uint64_t rest = carry;
    for (uint32_t& limb : limbs) {
        rest += static_cast<uint64_t>(limb) * factor;
        limb = static_cast<uint32_t>(rest);
        rest >>= 32U;
    }
    if (rest != 0) {
        limbs.push_back(static_cast<uint32_t>(rest));
    }
}

// Divide by a small number, return the remainder.
uint32_t divide_small(std::vector<uint32_t>& limbs, uint32_t divisor) {
    uint64_t rest = 0;
    for (auto limb = limbs.rbegin(); limb != limbs.rend(); ++limb) {
        rest = (rest << 32U) | *limb;
        *limb = static_cast<uint32_t>(rest / divisor);
        rest %= divisor;
    }
    trim(limbs);
    return static_cast<uint32_t>(rest);
}

}  // namespace

BigInteger BigInteger::make(Limbs limbs, bool negative) {
    BigInteger out;
    trim(limbs);
    out.negative_ = negative && !limbs.empty();
    out.limbs_ = std::move(limbs);
    return out;
}

BigInteger::BigInteger(int64_t value) : negative_(value < 0) {
    uint64_t rest = value < 0 ? 0 - static_cast<uint64_t>(value) : static_cast<uint64_t>(value);
    for (; rest != 0; rest >>= 32U) {
        limbs_.push_back(static_cast<uint32_t>(rest));
    }
}

BigInteger BigInteger::from_digits(std::string_view digits, uint32_t base) {
    Limbs limbs;
    for (const char ch : digits) {
        const char lower = static_cast<char>(ch | 0x20);
        const int digit = ch >= '0' && ch <= '9' ? ch - '0' : lower - 'a' + 10;
        multiply_add(limbs, base, static_cast<uint32_t>(digit));
    }
    return make(std::move(limbs), false);
}

BigInteger BigInteger::from_double(double value) {
    int exponent = 0;
    const double part = std::frexp(std::trunc(std::fabs(value)), &exponent);
    if (part == 0) {
        return {};
    }
    const auto mantissa = static_cast<int64_t>(std::ldexp(part, 53));
    BigInteger out;
    if (exponent >= 53) {
        out = BigInteger(mantissa).shifted_left(static_cast<size_t>(exponent) - 53);
    } else {
        out = BigInteger(mantissa >> (53 - exponent));
    }
    return value < 0 ? -out : out;
}

BigInteger BigInteger::shifted_left(size_t bits) const {
    Limbs out(bits / 32, 0);
    out.insert(out.end(), limbs_.begin(), limbs_.end());
    multiply_add(out, uint32_t{1} << (bits % 32), 0);
    return make(std::move(out), negative_);
}

size_t BigInteger::bit_length() const {
    return limbs_.empty() ? 0 : limbs_.size() * 32 - static_cast<size_t>(std::countl_zero(limbs_.back()));
}

std::optional<int64_t> BigInteger::small() const {
    if (bit_length() > 63) {
        return std::nullopt;
    }
    uint64_t value = 0;
    for (size_t i = limbs_.size(); i > 0; --i) {
        value = (value << 32U) | limbs_[i - 1];
    }
    const auto number = static_cast<int64_t>(value);
    return negative_ ? -number : number;
}

std::string BigInteger::to_string() const {
    if (limbs_.empty()) {
        return "0";
    }
    std::string reversed;
    Limbs rest = limbs_;
    while (!rest.empty()) {
        uint32_t nine = divide_small(rest, 1'000'000'000);
        for (int i = 0; i < 9 && (nine != 0 || !rest.empty()); ++i) {
            reversed.push_back(static_cast<char>('0' + nine % 10));
            nine /= 10;
        }
    }
    if (negative_) {
        reversed.push_back('-');
    }
    return {reversed.rbegin(), reversed.rend()};
}

double BigInteger::to_double() const {
    return divide(*this, 1);
}

double BigInteger::divide(const BigInteger& a, const BigInteger& b) {
    if (a.is_zero()) {
        return 0;
    }
    // A quotient of 63 to 65 bits; its lowest bit tells that something is left, so the rounding
    // below is the only one.
    const auto shift = 64 - (static_cast<int64_t>(a.bit_length()) - static_cast<int64_t>(b.bit_length()));
    const BigInteger x = shift > 0 ? a.abs().shifted_left(static_cast<size_t>(shift)) : a.abs();
    const BigInteger y = shift < 0 ? b.abs().shifted_left(static_cast<size_t>(-shift)) : b.abs();
    Limbs rest;
    Limbs quotient = divide(x.limbs_, y.limbs_, rest);
    trim(quotient);
    int64_t exponent = -shift;
    uint32_t lost = rest.empty() ? 0 : 1;
    while (quotient.size() > 2) {
        lost |= quotient[0] & 1U;
        divide_small(quotient, 2);
        ++exponent;
    }
    quotient.resize(2, 0);
    uint64_t bits = (static_cast<uint64_t>(quotient[1]) << 32U) | quotient[0];
    bits |= lost;
    if (exponent > 2000) {
        return a.negative_ != b.negative_ ? -HUGE_VAL : HUGE_VAL;
    }
    const double value =
        std::ldexp(static_cast<double>(bits), static_cast<int>(std::max<int64_t>(exponent, -2000)));
    return a.negative_ != b.negative_ ? -value : value;
}

BigInteger BigInteger::operator-() const {
    return make(limbs_, !negative_);
}

int BigInteger::compare(const Limbs& a, const Limbs& b) {
    if (a.size() != b.size()) {
        return a.size() < b.size() ? -1 : 1;
    }
    for (size_t i = a.size(); i > 0; --i) {
        if (a[i - 1] != b[i - 1]) {
            return a[i - 1] < b[i - 1] ? -1 : 1;
        }
    }
    return 0;
}

std::strong_ordering BigInteger::operator<=>(const BigInteger& other) const {
    if (negative_ != other.negative_) {
        return negative_ ? std::strong_ordering::less : std::strong_ordering::greater;
    }
    const int order = compare(limbs_, other.limbs_);
    return (negative_ ? -order : order) <=> 0;
}

BigInteger::Limbs BigInteger::add(const Limbs& a, const Limbs& b) {
    Limbs out(std::max(a.size(), b.size()) + 1);
    uint64_t rest = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        rest += static_cast<uint64_t>(i < a.size() ? a[i] : 0) + (i < b.size() ? b[i] : 0);
        out[i] = static_cast<uint32_t>(rest);
        rest >>= 32U;
    }
    return out;
}

BigInteger::Limbs BigInteger::subtract(const Limbs& a, const Limbs& b) {
    Limbs out(a.size());
    int64_t rest = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        rest += static_cast<int64_t>(a[i]) - (i < b.size() ? b[i] : 0);
        out[i] = static_cast<uint32_t>(rest);
        rest >>= 32;
    }
    return out;
}

BigInteger operator+(const BigInteger& a, const BigInteger& b) {
    if (a.negative_ == b.negative_) {
        return BigInteger::make(BigInteger::add(a.limbs_, b.limbs_), a.negative_);
    }
    if (BigInteger::compare(a.limbs_, b.limbs_) >= 0) {
        return BigInteger::make(BigInteger::subtract(a.limbs_, b.limbs_), a.negative_);
    }
    return BigInteger::make(BigInteger::subtract(b.limbs_, a.limbs_), b.negative_);
}

BigInteger operator-(const BigInteger& a, const BigInteger& b) {
    return a + -b;
}

BigInteger operator*(const BigInteger& a, const BigInteger& b) {
    BigInteger::Limbs out(a.limbs_.size() + b.limbs_.size(), 0);
    for (size_t i = 0; i < a.limbs_.size(); ++i) {
        uint64_t rest = 0;
        for (size_t k = 0; k < b.limbs_.size(); ++k) {
            rest += out[i + k] + static_cast<uint64_t>(a.limbs_[i]) * b.limbs_[k];
            out[i + k] = static_cast<uint32_t>(rest);
            rest >>= 32U;
        }
        out[i + b.limbs_.size()] = static_cast<uint32_t>(rest);
    }
    return BigInteger::make(std::move(out), a.negative_ != b.negative_);
}

// Knuth, The Art of Computer Programming, 4.3.1, algorithm D
BigInteger::Limbs BigInteger::divide(const Limbs& a, const Limbs& b, Limbs& remainder) {
    if (compare(a, b) < 0) {
        remainder = a;
        return {};
    }
    if (b.size() == 1) {
        Limbs quotient = a;
        const uint32_t rest = divide_small(quotient, b[0]);
        remainder.assign(rest != 0 ? 1 : 0, rest);
        return quotient;
    }
    const auto shift = static_cast<uint32_t>(std::countl_zero(b.back()));
    Limbs v = b;
    multiply_add(v, uint32_t{1} << shift, 0);
    Limbs u = a;
    multiply_add(u, uint32_t{1} << shift, 0);
    u.resize(a.size() + 1, 0);
    const size_t n = v.size();
    const size_t m = a.size() - n;
    Limbs quotient(m + 1);
    for (size_t j = m + 1; j-- > 0;) {
        const uint64_t top = (static_cast<uint64_t>(u[j + n]) << 32U) | u[j + n - 1];
        uint64_t guess = top / v[n - 1];
        uint64_t rest = top % v[n - 1];
        while ((guess >> 32U) != 0 || guess * v[n - 2] > ((rest << 32U) | u[j + n - 2])) {
            --guess;
            rest += v[n - 1];
            if ((rest >> 32U) != 0) {
                break;
            }
        }
        uint64_t carry = 0;
        int64_t borrow = 0;
        for (size_t i = 0; i < n; ++i) {
            carry += guess * v[i];
            borrow += static_cast<int64_t>(u[i + j]) - static_cast<uint32_t>(carry);
            u[i + j] = static_cast<uint32_t>(borrow);
            carry >>= 32U;
            borrow >>= 32;
        }
        borrow += static_cast<int64_t>(u[j + n]) - static_cast<int64_t>(carry);
        u[j + n] = static_cast<uint32_t>(borrow);
        if (borrow < 0) {  // the guess was one too large
            --guess;
            uint64_t sum = 0;
            for (size_t i = 0; i < n; ++i) {
                sum += static_cast<uint64_t>(u[i + j]) + v[i];
                u[i + j] = static_cast<uint32_t>(sum);
                sum >>= 32U;
            }
            u[j + n] += static_cast<uint32_t>(sum);
        }
        quotient[j] = static_cast<uint32_t>(guess);
    }
    trim(u);
    if (!u.empty()) {
        divide_small(u, uint32_t{1} << shift);
    }
    remainder = std::move(u);
    return quotient;
}

BigInteger::Division BigInteger::divide_down(const BigInteger& a, const BigInteger& b) {
    Limbs rest;
    Limbs quotient = divide(a.limbs_, b.limbs_, rest);
    Division out{make(std::move(quotient), a.negative_ != b.negative_), make(std::move(rest), a.negative_)};
    if (!out.remainder.is_zero() && a.negative_ != b.negative_) {
        out.quotient = out.quotient - 1;
        out.remainder = out.remainder + b;
    }
    return out;
}

BigInteger BigInteger::power(BigInteger base, uint64_t exponent) {
    BigInteger out = 1;
    while (exponent != 0) {
        if ((exponent & 1U) != 0) {
            out = out * base;
        }
        exponent >>= 1U;
        if (exponent != 0) {
            base = base * base;
        }
    }
    return out;
}

}  // namespace ded
