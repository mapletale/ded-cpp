#include <doctest/doctest.h>

#include "helpers.h"
#include "json.h"

using namespace ded;

namespace {

std::string error_of(ByteView data) {
    try {
        Json::parse(data);
    } catch (const Json::Error& error) {
        return error.what();
    }
    return "";
}

Bytes again(ByteView data) {
    return Json::parse(data).dump(Json::Layout::one_line);
}

}  // namespace

TEST_CASE("json is read and written the way Python does it") {
    CHECK(again(R"( {"b" : [1, -2.50e3, true, null], "a":{}} )") ==
          R"({"b": [1, -2.50e3, true, null], "a": {}})");
    CHECK(again(R"("\u041f\n\"\\\/\u0001")") == "\"\u041f\\n\\\"\\\\/\\u0001\"");
    CHECK(again("123456789012345678901234567890") == "123456789012345678901234567890");
    CHECK(Json::parse(R"({"a": [1, 2], "b": {}})").dump(Json::Layout::lines) ==
          "{\n \"a\": [\n  1,\n  2\n ],\n \"b\": {}\n}");
}

TEST_CASE("a file name that is not Unicode survives in json") {
    const Text name = U"caf" + Text(1, 0xDCE9);
    const Bytes data = Json(Json::Object{{name, name}}).dump(Json::Layout::one_line);
    CHECK(data == R"({"caf\udce9": "caf\udce9"})");
    CHECK(*Json::parse(data).find(name)->string() == name);
    CHECK(*Json::parse(R"("\ud83d\ude00")").string() == U"\U0001F600");
}

TEST_CASE("mistakes in json have a place") {
    CHECK(error_of("{\"a\": 1,\n  b}").find("line 2 column 3") != std::string::npos);
    for (const char* bad :
         {"", "{", "[1,", "\"a", "01", "1.", "nul", "[1] 2", "{\"a\" 1}", "\"\\x\"", "\"\\u12\"", "\"\n\""}) {
        CAPTURE(bad);
        CHECK_FALSE(error_of(bad).empty());
    }
}

TEST_CASE("json that is nested too deep is an error, not a crash") {
    CHECK_FALSE(error_of(Bytes(1000000, '[')).empty());
    Bytes objects;
    for (int i = 0; i < 100000; ++i) {
        objects += "{\"a\":";
    }
    CHECK_FALSE(error_of(objects).empty());
}

TEST_CASE("damaged json never crashes") {
    std::mt19937 random(5);
    const Bytes good = R"({"a": [1, -2.5e3, "\u0041\ud83d\ude00", null, true], "b": {"c": "текст"}})";
    for (int i = 0; i < 20000; ++i) {
        Bytes data = good;
        for (int k = 0; k < 3; ++k) {
            data[random() % data.size()] =
                static_cast<char>(random() % 2 == 0 ? random() : "[]{}\",:\\u0"[random() % 10]);
        }
        try {
            const Json value = Json::parse(data);
            CHECK(Json::parse(value.dump(Json::Layout::lines)) == value);
        } catch (const Json::Error&) {
        }
    }
}

TEST_CASE("whole numbers of json") {
    CHECK(Json::parse("12").integer() == 12);
    CHECK(Json::parse("99999999999999999999").integer() == std::numeric_limits<int64_t>::max());
    CHECK_FALSE(Json::parse("1.5").integer());
    CHECK_FALSE(Json::parse("true").integer());
}
