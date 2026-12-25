#include <doctest/doctest.h>

#include <fstream>

#include "helpers.h"
#include "hex_view.h"

using namespace ded;

TEST_CASE("hex view: what is searched for") {
    CHECK(hex::parse_bytes(U"DE ad") == Bytes("\xDE\xAD"));
    CHECK(hex::parse_bytes(U"0xDEAD") == Bytes("\xDE\xAD"));
    CHECK(hex::parse_bytes(U"DEAD") == "DEAD");
    CHECK(hex::parse_bytes(U"я") == "\xD1\x8F");
}

TEST_CASE("hex view: the place to go to") {
    CHECK(hex::parse_offset(U"0x10", 100) == 16);
    CHECK(hex::parse_offset(U"10h", 100) == 16);
    CHECK(hex::parse_offset(U"10", 100) == 10);
    CHECK(hex::parse_offset(U"1F", 100) == 31);
    CHECK(hex::parse_offset(U"9999", 100) == 99);
    CHECK(hex::parse_offset(U"99999999999999999999999999", 100) == 99);
    CHECK(hex::parse_offset(U"5", 0) == 0);
    CHECK_FALSE(hex::parse_offset(U"xyz", 100));
    CHECK_FALSE(hex::parse_offset(U"", 100));
}

TEST_CASE("hex view: bytes across the pieces that a file is read in") {
    const TempFolder folder;
    const auto file = folder.path() / "big";
    Bytes data(3 << 20, 'x');
    data.replace((1 << 20) - 2, 4, "find");
    data.replace(data.size() - 3, 3, "end");
    std::ofstream(file, std::ios::binary) << data;
    hex::Source source(file);
    CHECK(source.size() == std::ssize(data));
    CHECK(source.find("find", 0) == (1 << 20) - 2);
    CHECK(source.find("find", 1 << 20) == std::nullopt);
    CHECK(source.find("end", 0) == std::ssize(data) - 3);
    CHECK(source.find("", 0) == std::nullopt);
    CHECK(source.read(source.size() - 2, 100) == "nd");
    CHECK(source.read(source.size() + 5, 10) == "");
}

TEST_CASE("hex view: binary files") {
    const TempFolder folder;
    const auto is_binary = [&](ByteView data) {
        const auto file = folder.path() / "file";
        std::ofstream(file, std::ios::binary) << data;
        return hex::is_binary(file);
    };
    CHECK_FALSE(is_binary(""));
    CHECK_FALSE(is_binary("text\n"));
    CHECK(is_binary(ByteView("a\0b", 3)));
    CHECK_FALSE(
        is_binary(ByteView("\xFF\xFE"
                           "a\0b\0",
                           6)));  // UTF-16
    CHECK(
        is_binary(ByteView("\xFF\xFE"
                           "a\0\0\0",
                           6)));
    CHECK_FALSE(hex::is_binary(folder.path() / "no such file"));
}
