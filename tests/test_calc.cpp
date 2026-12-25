#include <doctest/doctest.h>

#include "calc.h"
#include "calc_window.h"
#include "unicode.h"

using namespace ded;

namespace {

std::string answer(const char* expression) {
    try {
        return unicode::to_utf8(calc::evaluate(unicode::from_utf8(expression)));
    } catch (const calc::Error&) {
        return "error";
    }
}

std::string pressed(TextView keys) {
    Calculator calculator;
    for (const char32_t key : keys) {
        calculator.press(key);
    }
    return unicode::to_utf8(calculator.expression());
}

}  // namespace

TEST_CASE("calculator: the way people write") {
    CHECK(answer("1 000 000 / 8") == "125000");
    CHECK(answer("200 + 10%") == "220");
    CHECK(answer("10% + 5%") == "0.15");
    CHECK(answer("1,5 × 3") == "4,5");
    CHECK(answer("2^10 =") == "1024");
    CHECK(answer("0.1 + 0.2") == "0.3");
    CHECK(answer("007 + 1") == "8");
    CHECK(answer("sqrt(16)%") == "0.04");
}

TEST_CASE("calculator: whole numbers are exact") {
    CHECK(answer("2^128") == "340282366920938463463374607431768211456");
    CHECK(answer("(2^128 - 1) // 2^64") == "18446744073709551615");
    CHECK(answer("-7 // 2") == "-4");
    CHECK(answer("7 % -2") == "-1.93");  // 7%, minus 2
    CHECK(answer("7 % 2") == "error");   // 7% and then a 2
    CHECK(answer("10^400 / 10^399") == "10");
}

TEST_CASE("calculator: what cannot be calculated is an error, never a crash") {
    for (const char* bad : {"", "=", "1 +", "1/0", "5 % 0", "(", ")", "sqrt(-1)", "log(0)", "(-8)^(1/3)",
                            "9^9^9", "1e308*10", "x", "import os", "min()", "2 3", "round(5, -10^9)"}) {
        CAPTURE(bad);
        CHECK(answer(bad) == "error");
    }
    CHECK(answer(std::string(400, '(').c_str()) == "error");
    CHECK(answer((std::string(499, '-') + "1").c_str()) != "");
    CHECK(answer((std::string(240, '(') + "1" + std::string(240, ')')).c_str()) != "");
}

TEST_CASE("calculator: big integers divide and convert exactly") {
    const BigInteger big = BigInteger::power(BigInteger(10), 40);
    const auto [quotient, rest] = BigInteger::divide_down(BigInteger(0) - big, BigInteger(7));
    CHECK(quotient.to_string() == "-1428571428571428571428571428571428571429");
    CHECK(rest.to_string() == "3");
    CHECK(BigInteger::power(BigInteger(2), 53).to_double() == 9007199254740992.0);
}

TEST_CASE("calculator: the buttons") {
    CHECK(pressed(U"12+3") == "12+3");
    CHECK(pressed(U"12←") == "1");
    CHECK(pressed(U"12C") == "");
}

TEST_CASE("calculator: numbers in a text") {
    const auto numbers = calc::numbers(U"1 234,56 roubles; -7.5; a5 5a; 2");
    REQUIRE(numbers.size() == 3);
    CHECK(calc::sum(numbers).to_text(false) == U"1229.06");
    CHECK(calc::average(numbers).to_text(true) == U"409,69");
    CHECK(calc::compare(numbers[1], numbers[2]) < 0);
}

TEST_CASE("calculator: the end of a line") {
    const auto found = calc::evaluate_tail(U"Total: 12*3 + 4 =");
    REQUIRE(found);
    CHECK(found->expression == U"12*3 + 4");
    CHECK(found->answer == U"40");
    CHECK_FALSE(calc::evaluate_tail(U"no numbers here"));
}
