#include <doctest/doctest.h>

#include "check.h"
#include "crypt.h"
#include "helpers.h"

using namespace ded;

TEST_CASE("ded --check") {
    const TempFolder folder;
    const auto file = folder / "дневник.txt";
    const auto say = [](std::string answer) {
        return [answer](const std::string&) { return std::optional(answer); };
    };
    Bytes data = crypt::Lock("right").seal("12345");

    spill(file, data);
    CHECK(check_file(file, say("right")).fine);
    CHECK(check_file(file, say("right")).text == "OK, 5 bytes of text (age v1, scrypt 2^10 (1 MB))");
    CHECK_FALSE(check_file(file, say("wrong")).fine);
    CHECK(check_file(file, say("wrong")).text.ends_with("[password]"));
    CHECK_FALSE(check_file(file, [](const std::string&) { return std::nullopt; }).fine);

    data.pop_back();
    spill(file, data);
    CHECK(check_file(file, say("right")).text.ends_with("[damaged]"));

    spill(file, "open text");
    CHECK(check_file(file, nullptr).fine);
    CHECK_FALSE(check_file(folder / "none", nullptr).fine);
    CHECK((slurp(file) == "open text"));
}
