#include "calc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numbers>

#include "pattern.h"
#include "unicode.h"

namespace ded::calc {
namespace {

constexpr size_t kMostBits = 13000;     // of a power of whole numbers
constexpr size_t kMostDigits = 4300;    // of a printed answer
constexpr const char* kPercent = "_p";  // how the percent sign is written for the parser

// The expression is right, but its value cannot be written.
class NoAnswer : public Error {
    using Error::Error;
};

[[noreturn]] void fail(const char* why) {
    throw Error(why);
}

// ------------------------------------------------------------ numbers: whole ones are exact
class Number {
  public:
    Number(BigInteger value) : whole_(std::move(value)), is_whole_(true) {}  // NOLINT
    Number(double value) : real_(value) {}                                   // NOLINT

    bool is_whole() const { return is_whole_; }
    const BigInteger& whole() const { return whole_; }
    double real() const {
        const double value = is_whole_ ? whole_.to_double() : real_;
        if (is_whole_ && std::isinf(value)) {
            fail("too big");
        }
        return value;
    }
    bool is_zero() const { return is_whole_ ? whole_.is_zero() : real_ == 0; }

  private:
    BigInteger whole_;
    double real_ = 0;
    bool is_whole_ = false;
};

bool less(const Number& a, const Number& b) {
    if (a.is_whole() && b.is_whole()) {
        return a.whole() < b.whole();
    }
    if (!a.is_whole() && !b.is_whole()) {
        return a.real() < b.real();
    }
    // A whole number and a real one: exactly, without turning one into the other
    const double real = a.is_whole() ? b.real() : a.real();
    const BigInteger& whole = a.is_whole() ? a.whole() : b.whole();
    if (!std::isfinite(real)) {
        return !std::isnan(real) && (real > 0) == a.is_whole();
    }
    const BigInteger floor = BigInteger::from_double(std::floor(real));
    return a.is_whole() ? whole < floor || (whole == floor && real > std::floor(real)) : floor < whole;
}

double check(double value) {  // of finite arguments
    if (!std::isfinite(value)) {
        fail("not a number");
    }
    return value;
}

Number add(const Number& a, const Number& b) {
    return a.is_whole() && b.is_whole() ? Number(a.whole() + b.whole()) : Number(a.real() + b.real());
}
Number subtract(const Number& a, const Number& b) {
    return a.is_whole() && b.is_whole() ? Number(a.whole() - b.whole()) : Number(a.real() - b.real());
}
Number multiply(const Number& a, const Number& b) {
    return a.is_whole() && b.is_whole() ? Number(a.whole() * b.whole()) : Number(a.real() * b.real());
}

Number divide(const Number& a, const Number& b) {
    if (b.is_zero()) {
        fail("division by zero");
    }
    if (a.is_whole() && b.is_whole()) {
        return check(BigInteger::divide(a.whole(), b.whole()));
    }
    return a.real() / b.real();
}

Number divide_down(const Number& a, const Number& b, bool remainder) {
    if (b.is_zero()) {
        fail("division by zero");
    }
    if (a.is_whole() && b.is_whole()) {
        BigInteger::Division both = BigInteger::divide_down(a.whole(), b.whole());
        return remainder ? std::move(both.remainder) : std::move(both.quotient);
    }
    const double x = a.real();
    const double y = b.real();
    double rest = std::fmod(x, y);
    double quotient = (x - rest) / y;
    if (rest == 0) {
        rest = std::copysign(0.0, y);
    } else if ((rest < 0) != (y < 0)) {  // the remainder has the sign of the divisor
        rest += y;
        quotient -= 1;
    }
    if (remainder) {
        return rest;
    }
    const double floor = std::floor(quotient);
    return quotient - floor > 0.5 ? floor + 1 : floor;
}

Number power(const Number& a, const Number& b) {
    if (a.is_whole() && b.is_whole()) {
        const BigInteger& base = a.whole();
        const BigInteger& exponent = b.whole();
        const bool small_base = base.bit_length() <= 1;  // 0, 1, -1
        const auto count = exponent.abs().small();
        if (!small_base && (!count || *count > static_cast<int64_t>(kMostBits) ||
                            base.bit_length() * static_cast<size_t>(*count) > kMostBits)) {
            fail("too big");
        }
        if (!exponent.is_negative()) {
            if (small_base) {
                return base.is_zero() ? BigInteger(exponent.is_zero() ? 1 : 0)
                                      : BigInteger(base.is_negative() && exponent.is_odd() ? -1 : 1);
            }
            return BigInteger::power(base, static_cast<uint64_t>(*count));
        }
    }
    const double base = a.real();
    const double exponent = b.real();
    if (base == 0 && exponent < 0) {
        fail("division by zero");
    }
    if (base < 0 && std::isfinite(base) && std::isfinite(exponent) && std::floor(exponent) != exponent) {
        fail("complex");
    }
    const double value = std::pow(base, exponent);
    return std::isfinite(base) && std::isfinite(exponent) ? check(value) : value;
}

// ------------------------------------------------------------ functions
Number whole_part(const Number& x, double (*rounding)(double)) {
    if (x.is_whole()) {
        return x;
    }
    return BigInteger::from_double(rounding(check(x.real())));
}

double round_half_even(double x) {
    const double floor = std::floor(x);
    const double part = x - floor;
    if (part != 0.5) {
        return part < 0.5 ? floor : floor + 1;
    }
    return std::fmod(floor, 2) == 0 ? floor : floor + 1;
}

// Round to a multiple of ten to the power of zeros; exact: nothing was cut from the number before.
BigInteger round_whole(const BigInteger& x, int zeros, bool exact) {
    const BigInteger unit = BigInteger::power(10, static_cast<uint64_t>(zeros));
    auto [quotient, rest] = BigInteger::divide_down(x.abs(), unit);
    const std::strong_ordering middle = rest + rest <=> unit;
    if (middle > 0 || (middle == 0 && (!exact || quotient.is_odd()))) {
        quotient = quotient + 1;
    }
    return x.is_negative() ? -(quotient * unit) : quotient * unit;
}

Number round(const std::vector<Number>& arguments) {
    const Number& x = arguments[0];
    int places = 0;
    if (arguments.size() == 2 && !arguments[1].is_zero()) {
        const auto count = arguments[1].is_whole() ? arguments[1].whole().small() : std::nullopt;
        if (!count || std::abs(*count) > 400) {
            fail("too many digits");
        }
        places = static_cast<int>(*count);
    }
    if (places == 0) {
        return whole_part(x, round_half_even);
    }
    if (x.is_whole()) {
        return places > 0 ? x : Number(round_whole(x.whole(), -places, true));
    }
    const double value = x.real();
    if (!std::isfinite(value)) {
        return value;
    }
    if (places < 0) {
        const double whole = std::trunc(value);
        return std::copysign(round_whole(BigInteger::from_double(whole), -places, whole == value).to_double(),
                             value);
    }
    char text[800];  // the C library rounds the exact value
    std::snprintf(text, sizeof text, "%.*f", places, value);
    return std::strtod(text, nullptr);
}

// Logarithms of whole numbers that are too large for a double
double logarithm(const Number& x, double (*function)(double)) {
    if (x.is_whole() && x.whole().bit_length() > 1000 && !x.whole().is_negative()) {
        const size_t shift = x.whole().bit_length() - 64;
        const BigInteger unit = BigInteger::power(2, shift);
        return function(BigInteger::divide(x.whole(), unit)) + static_cast<double>(shift) * function(2);
    }
    const double value = x.real();
    if (value <= 0) {
        fail("math domain error");
    }
    return function(value);
}

struct Function {
    const char* name;
    size_t least, most;  // arguments
    std::function<Number(const std::vector<Number>&)> run;
};

template <typename Real>
Function real(const char* name, Real function) {
    return {name, 1, 1, [function](const std::vector<Number>& x) -> Number {
                const double value = x[0].real();
                const double result = function(value);
                return std::isfinite(value) || std::isnan(result) ? check(result) : result;
            }};
}

Number choose(const std::vector<Number>& numbers, bool largest) {
    const Number* best = numbers.data();
    for (const Number& x : numbers) {
        if (largest ? less(*best, x) : less(x, *best)) {
            best = &x;
        }
    }
    return *best;
}

const std::vector<Function>& functions() {
    using Arguments = const std::vector<Number>&;
    static const std::vector<Function> all{
        real("sqrt", [](double x) { return std::sqrt(x); }),
        real("sin", [](double x) { return std::sin(x); }),
        real("cos", [](double x) { return std::cos(x); }),
        real("tan", [](double x) { return std::tan(x); }),
        real("asin", [](double x) { return std::asin(x); }),
        real("acos", [](double x) { return std::acos(x); }),
        real("atan", [](double x) { return std::atan(x); }),
        real("exp", [](double x) { return std::exp(x); }),
        {"deg", 1, 1, [](Arguments x) -> Number { return x[0].real() * (180.0 / std::numbers::pi); }},
        {"rad", 1, 1, [](Arguments x) -> Number { return x[0].real() * (std::numbers::pi / 180.0); }},
        {"log", 1, 1, [](Arguments x) -> Number { return logarithm(x[0], std::log10); }},
        {"log2", 1, 1, [](Arguments x) -> Number { return logarithm(x[0], std::log2); }},
        {"ln", 1, 2,
         [](Arguments x) -> Number {
             const double value = logarithm(x[0], std::log);
             return x.size() == 1 ? Number(value) : divide(value, logarithm(x[1], std::log));
         }},
        {"abs", 1, 1,
         [](Arguments x) {
             return x[0].is_whole() ? Number(x[0].whole().abs()) : Number(std::fabs(x[0].real()));
         }},
        {"round", 1, 2, round},
        {"floor", 1, 1, [](Arguments x) { return whole_part(x[0], std::floor); }},
        {"ceil", 1, 1, [](Arguments x) { return whole_part(x[0], std::ceil); }},
        {"min", 2, kLongest, [](Arguments x) { return choose(x, false); }},
        {"max", 2, kLongest, [](Arguments x) { return choose(x, true); }},
    };
    return all;
}

// ------------------------------------------------------------ expressions
struct Node {
    enum class Kind { number, binary, negative, positive, call };
    Kind kind;
    std::string name;              // of the operation or the function
    std::vector<Node> parts = {};  // the operands
    std::optional<Number> value = std::nullopt;

    bool is_percent() const { return kind == Kind::call && name == kPercent && parts.size() == 1; }
    bool is_sum() const { return kind == Kind::binary && (name == "+" || name == "-"); }
};

// Python's grammar, as far as numbers go: the percent sign and other marks were rewritten before.
class Parser {
  public:
    explicit Parser(TextView source) : source_(source) {}

    Node parse() {
        Node out = sum();
        if (at_ < source_.size() && source_[at_] != U'#') {
            fail("bad expression");
        }
        return out;
    }

  private:
    static bool is_name(char32_t ch) { return unicode::is_word(ch); }
    char32_t next() const { return at_ < source_.size() ? source_[at_] : U'\0'; }
    void skip_spaces() {
        while (next() == U' ' || next() == U'\t' || next() == U'\f') {
            ++at_;
        }
    }
    bool take(TextView mark) {
        if (!source_.substr(at_).starts_with(mark)) {
            return false;
        }
        at_ += mark.size();
        skip_spaces();
        return true;
    }

    static Node join(const char* operation, Node left, Node right) {
        Node out{Node::Kind::binary, operation};
        out.parts.push_back(std::move(left));
        out.parts.push_back(std::move(right));
        return out;
    }

    Node sum() {
        skip_spaces();
        Node out = product();
        while (true) {
            if (take(U"+")) {
                out = join("+", std::move(out), product());
            } else if (take(U"-")) {
                out = join("-", std::move(out), product());
            } else {
                return out;
            }
        }
    }

    Node product() {
        Node out = factor();
        while (true) {
            if (source_.substr(at_).starts_with(U"**")) {
                fail("bad expression");
            }
            if (take(U"*")) {
                out = join("*", std::move(out), factor());
            } else if (take(U"//")) {
                out = join("//", std::move(out), factor());
            } else if (take(U"/")) {
                out = join("/", std::move(out), factor());
            } else if (take(U"%")) {
                out = join("%", std::move(out), factor());
            } else {
                return out;
            }
        }
    }

    Node factor() {
        for (const auto& [mark, kind] :
             {std::pair(U"-", Node::Kind::negative), std::pair(U"+", Node::Kind::positive)}) {
            if (take(mark)) {
                Node out{kind, ""};
                out.parts.push_back(factor());
                return out;
            }
        }
        Node base = atom();
        if (take(U"**")) {
            return join("**", std::move(base), factor());
        }
        return base;
    }

    Node atom() {
        const char32_t ch = next();
        if (take(U"(")) {
            Node out = sum();
            if (!take(U")")) {
                fail("bad expression");
            }
            return out;
        }
        if ((ch >= U'0' && ch <= U'9') || ch == U'.') {
            return number();
        }
        if (!is_name(ch)) {
            fail("bad expression");
        }
        const size_t start = at_;
        while (is_name(next())) {
            ++at_;
        }
        const TextView word = source_.substr(start, at_ - start);
        skip_spaces();
        if (!take(U"(")) {
            const Text lower = unicode::lower(word);
            if (lower == U"pi" || lower == U"π") {
                return {Node::Kind::number, "", {}, Number(std::numbers::pi)};
            }
            if (lower == U"e") {
                return {Node::Kind::number, "", {}, Number(std::numbers::e)};
            }
            fail("bad expression");
        }
        const std::string name = unicode::to_utf8(word);
        Node out{Node::Kind::call, name == kPercent ? name : unicode::to_utf8(unicode::lower(word))};
        while (!take(U")")) {
            out.parts.push_back(sum());
            if (!take(U",") && next() != U')') {
                fail("bad expression");
            }
        }
        return out;
    }

    // Digits with "_" between them. Returns them without it.
    std::string digits(const char* allowed) {
        std::string out;
        while (true) {
            const char32_t ch = next();
            if (ch == U'_' && !out.empty() && at_ + 1 < source_.size() &&
                is_one_of(source_[at_ + 1], allowed)) {
                ++at_;
            } else if (is_one_of(ch, allowed)) {
                out.push_back(static_cast<char>(ch));
                ++at_;
            } else {
                return out;
            }
        }
    }
    static bool is_one_of(char32_t ch, const char* allowed) {
        return ch != 0 && ch < 0x80 &&
               std::string_view(allowed).find(static_cast<char>(ch)) != std::string_view::npos;
    }

    Node number() {
        static constexpr const char* kDecimal = "0123456789";
        static constexpr struct {
            char32_t letter;
            uint32_t base;
            const char* digits;
        } kBases[] = {{U'x', 16, "0123456789abcdefABCDEF"}, {U'o', 8, "01234567"}, {U'b', 2, "01"}};
        std::optional<Number> value;
        const TextView rest = source_.substr(at_);
        for (const auto& [letter, base, allowed] : kBases) {
            if (rest.size() > 1 && rest[0] == U'0' && (rest[1] | 0x20U) == letter) {
                at_ += rest.size() > 2 && rest[2] == U'_' ? 3 : 2;
                const std::string found = digits(allowed);
                if (found.empty()) {
                    fail("bad expression");
                }
                value = BigInteger::from_digits(found, base);
            }
        }
        if (!value) {
            std::string text = digits(kDecimal);
            bool is_real = false;
            const bool has_whole = !text.empty();
            if (next() == U'.') {
                ++at_;
                is_real = true;
                const std::string part = digits(kDecimal);
                if (part.empty() && !has_whole) {
                    fail("bad expression");
                }
                text += "." + part;
            }
            if (next() == U'e' || next() == U'E') {
                const size_t start = at_++;
                std::string exponent = "e";
                if (next() == U'+' || next() == U'-') {
                    exponent.push_back(static_cast<char>(next()));
                    ++at_;
                }
                const std::string part = digits(kDecimal);
                if (part.empty()) {
                    at_ = start;  // the letter after a number is an error, see below
                } else {
                    is_real = true;
                    text += exponent + part;
                }
            }
            if (!is_real && text.size() > 1 && text[0] == '0' &&
                text.find_first_not_of('0') != std::string::npos) {
                fail("bad expression");
            }
            value = is_real ? Number(std::strtod(text.c_str(), nullptr))
                            : Number(BigInteger::from_digits(text, 10));
        }
        if (is_name(next())) {
            fail("bad expression");
        }
        skip_spaces();
        return {Node::Kind::number, "", {}, std::move(value)};
    }

    TextView source_;
    size_t at_ = 0;
};

bool only_percents(const Node& node) {  // 10% or 10% + 5%
    return node.is_sum() ? only_percents(node.parts[0]) && only_percents(node.parts[1]) : node.is_percent();
}

Number value_of(const Node& node) {
    if (node.kind == Node::Kind::number) {
        return *node.value;
    }
    if (node.kind == Node::Kind::negative) {
        const Number x = value_of(node.parts[0]);
        return x.is_whole() ? Number(-x.whole()) : Number(-x.real());
    }
    if (node.kind == Node::Kind::positive) {
        return value_of(node.parts[0]);
    }
    if (node.kind == Node::Kind::call) {
        if (node.is_percent()) {
            return divide(value_of(node.parts[0]), BigInteger(100));
        }
        std::vector<Number> arguments;
        for (const Node& part : node.parts) {
            arguments.push_back(value_of(part));
        }
        for (const Function& function : functions()) {
            if (node.name == function.name && arguments.size() >= function.least &&
                arguments.size() <= function.most) {
                return function.run(arguments);
            }
        }
        fail("bad expression");
    }
    const std::string& operation = node.name;
    const Node& right = node.parts[1];
    const Number a = value_of(node.parts[0]);
    if (node.is_sum() && right.is_percent() && !only_percents(node.parts[0])) {
        // 200 + 10% is 220, as on any pocket calculator
        const Number part = divide(multiply(a, value_of(right.parts[0])), BigInteger(100));
        return operation == "+" ? add(a, part) : subtract(a, part);
    }
    const Number b = value_of(right);
    return operation == "+"    ? add(a, b)
           : operation == "-"  ? subtract(a, b)
           : operation == "*"  ? multiply(a, b)
           : operation == "/"  ? divide(a, b)
           : operation == "//" ? divide_down(a, b, false)
           : operation == "%"  ? divide_down(a, b, true)
                               : power(a, b);
}

// ------------------------------------------------------------ from human notation to the grammar
Pattern regex(TextView source) {
    return {source, {.match_case = true, .whole_word = false, .regex = true}};
}

Text substitute(const Pattern& pattern, const Text& text,
                const std::function<Text(const Pattern::Match&)>& by) {
    Text out;
    size_t at = 0;
    for (const Pattern::Match& match : pattern.find_all(text)) {
        out += text.substr(at, static_cast<size_t>(match.begin) - at) + by(match);
        at = static_cast<size_t>(match.end);
    }
    return out + text.substr(at);
}

// (5+5)% -> _p((5+5)), sqrt(4)% -> _p(sqrt(4))
Text percent_of_brackets(Text text) {
    static const Pattern percent = regex(UR"(\)\s*%)");
    while (const auto match = percent.search(text)) {
        const auto close = static_cast<size_t>(match->begin);
        size_t start = close + 1;
        int depth = 0;
        do {
            if (start == 0) {
                return text;  // no opening bracket: an error for the parser
            }
            --start;
            depth += text[start] == U')' ? 1 : text[start] == U'(' ? -1 : 0;
        } while (depth != 0);
        while (start > 0 && unicode::is_word(text[start - 1])) {
            --start;
        }
        text = text.substr(0, start) + unicode::from_utf8(kPercent) + U"(" +
               text.substr(start, close + 1 - start) + U")" + text.substr(static_cast<size_t>(match->end));
    }
    return text;
}

struct Normal {
    Text text;
    bool comma = false;
};

Normal normalize(TextView expression) {
    static const Pattern thousands = regex(UR"((?<=\d) (?=\d{3}\b))");
    static const Pattern zeros = regex(UR"((?<![\w.,])0+(?=\d))");
    static const Pattern decimal_comma = regex(UR"((?<=\d),(?=\d))");
    static const Pattern call = regex(UR"([a-z]\()");
    static const Pattern percent = regex(UR"((\d+(?:\.\d+)?)\s*%)");
    TextView body = textutil::strip(expression);
    while (body.ends_with(U'=')) {
        body.remove_suffix(1);
    }
    Text text;
    for (const char32_t ch : textutil::strip(body)) {
        switch (ch) {
            case U'×':
            case U'·':
                text += U'*';
                break;
            case U'÷':
                text += U'/';
                break;
            case U'−':
            case U'–':
                text += U'-';
                break;
            case U'^':
                text += U"**";
                break;
            case U'\u00A0':
            case U'\u202F':
                text += U' ';
                break;
            default:
                text += ch;
        }
    }
    const auto nothing = [](const Pattern::Match&) { return Text(); };
    text = substitute(thousands, text, nothing);  // 1 000 000
    text = substitute(zeros, text, nothing);      // 007
    Normal out;
    if (text.find(U'.') == Text::npos && decimal_comma.search(text) && !call.search(text)) {
        text = substitute(decimal_comma, text, [](const Pattern::Match&) { return Text(U"."); });
        out.comma = true;
    }
    text = substitute(percent, text, [&](const Pattern::Match& match) {
        const textutil::Range digits = match.groups[1];
        return unicode::from_utf8(kPercent) + U"(" +
               text.substr(static_cast<size_t>(digits.begin),
                           static_cast<size_t>(digits.end - digits.begin)) +
               U")";
    });
    out.text = percent_of_brackets(std::move(text));
    return out;
}

Text to_text(const Number& number, bool comma) {
    std::string text;
    if (!number.is_whole()) {
        const double value = number.real();
        if (!std::isfinite(value)) {
            throw NoAnswer("not a number");
        }
        if (value == std::trunc(value) && std::fabs(value) < 1e15) {
            return unicode::from_utf8(BigInteger::from_double(value).to_string());
        }
        char digits[64];
        std::snprintf(digits, sizeof digits, "%.12g", value);
        text = digits;
        if (comma) {
            std::replace(text.begin(), text.end(), '.', ',');
        }
        return unicode::from_utf8(text);
    }
    text = number.whole().to_string();
    if (text.size() - (text[0] == '-' ? 1 : 0) > kMostDigits) {
        throw NoAnswer("too big");
    }
    return unicode::from_utf8(text);
}

// ------------------------------------------------------------ decimal numbers
constexpr size_t kPrecision = 28;  // digits of a sum, as in the original

BigInteger ten_to(int power) {
    return BigInteger::power(10, static_cast<uint64_t>(power));
}

Decimal rounded(Decimal number, int places) {
    const int extra = number.places - places;
    if (extra <= 0) {
        return {number.digits * ten_to(-extra), places};
    }
    return {BigInteger::divide_down(round_whole(number.digits, extra, true), ten_to(extra)).quotient, places};
}

Decimal to_precision(Decimal number) {
    while (true) {
        const size_t size = number.digits.abs().to_string().size();
        if (size <= kPrecision) {
            return number;
        }
        number = rounded(number, number.places - static_cast<int>(size - kPrecision));
    }
}

}  // namespace

Text evaluate(TextView expression) {
    try {
        const Normal normal = normalize(expression);
        if (normal.text.empty() || normal.text.size() > kLongest) {
            fail("empty");
        }
        return to_text(value_of(Parser(normal.text).parse()), normal.comma);
    } catch (const Pattern::Error&) {
        fail("bad expression");
    }
}

std::optional<Found> evaluate_tail(TextView line) {
    static const Pattern number = regex(U"\\d|pi|π");
    while (!line.empty() && unicode::is_space(line.back())) {
        line.remove_suffix(1);
    }
    if (line.ends_with(U'=')) {
        line.remove_suffix(1);
    }
    const auto is_letter = [](char32_t ch) { return unicode::is_letter(ch); };
    for (size_t i = line.size() > kLongest ? line.size() - kLongest : 0; i < line.size(); ++i) {
        if (i > 0 && (unicode::is_word(line[i - 1]) || line[i - 1] == U'.')) {
            continue;
        }
        const TextView part = textutil::strip(line.substr(i));
        const TextView start = part.substr(0, 2);
        if (part.empty() ||
            !(unicode::is_digit(part[0]) || TextView(U"(-+.π").find(part[0]) != TextView::npos ||
              std::all_of(start.begin(), start.end(), is_letter))) {
            continue;
        }
        if (!number.search(part)) {
            continue;
        }
        try {
            return Found{Text(part), evaluate(part)};
        } catch (const NoAnswer&) {
            return std::nullopt;
        } catch (const Error&) {  // NOLINT: a shorter one may be right
        }
    }
    return std::nullopt;
}

Text Decimal::to_text(bool comma) const {
    std::string text = digits.abs().to_string();
    if (places < 0) {
        text += digits.is_zero() ? "" : std::string(static_cast<size_t>(-places), '0');
    } else if (places > 0) {
        const auto count = static_cast<size_t>(places);
        if (text.size() <= count) {
            text.insert(0, count + 1 - text.size(), '0');
        }
        text.insert(text.size() - count, 1, comma ? ',' : '.');
    }
    return unicode::from_utf8((digits.is_negative() ? "-" : "") + text);
}

int compare(const Decimal& a, const Decimal& b) {
    const int places = std::max(a.places, b.places);
    const auto order = rounded(a, places).digits <=> rounded(b, places).digits;
    return order < 0 ? -1 : order > 0 ? 1 : 0;
}

std::vector<Decimal> numbers(TextView text) {
    static const Pattern pattern =
        regex(U"(?<![\\w.,])[-−]?\\d+(?:[ \u00A0\u202F]\\d{3})*(?:[.,]\\d+)?(?![\\w])");
    std::vector<Decimal> out;
    for (const Pattern::Match& match : pattern.find_all(text)) {
        std::string digits;
        int places = -1;
        bool negative = false;
        bool known = true;
        for (Index i = match.begin; i < match.end; ++i) {
            const char32_t ch = text[static_cast<size_t>(i)];
            if (ch >= U'0' && ch <= U'9') {
                digits.push_back(static_cast<char>(ch));
                places += places >= 0 ? 1 : 0;
            } else if (ch == U'-' || ch == U'−') {
                negative = true;
            } else if (ch == U'.' || ch == U',') {
                places = 0;
            } else {
                known = known && unicode::is_space(ch);  // digits of other scripts are left out
            }
        }
        if (known) {
            const BigInteger value = BigInteger::from_digits(digits, 10);
            out.push_back({negative ? -value : value, std::max(places, 0)});
        }
    }
    return out;
}

Decimal sum(const std::vector<Decimal>& numbers) {
    Decimal total;
    for (const Decimal& number : numbers) {
        const int places = std::max(total.places, number.places);
        total = to_precision({rounded(total, places).digits + rounded(number, places).digits, places});
    }
    return total;
}

Decimal average(const std::vector<Decimal>& numbers) {
    int places = 2;
    for (const Decimal& number : numbers) {
        places = std::max(places, number.places);
    }
    // More digits than will be left, with the last one for the rest of the division
    const Decimal total = sum(numbers);
    const int extra = std::max(places, total.places) + 30 - total.places;
    const auto [quotient, rest] =
        BigInteger::divide_down(total.digits.abs() * ten_to(extra), std::ssize(numbers));
    Decimal out{quotient * 10 + (rest.is_zero() ? 0 : 1), total.places + extra + 1};
    out = rounded(to_precision(out), places);
    return {total.digits.is_negative() ? -out.digits : out.digits, out.places};
}

}  // namespace ded::calc
