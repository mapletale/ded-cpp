#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>

#include "compare.h"
#include "embedded.h"
#include "file_store.h"
#include "gzip.h"
#include "spell.h"
#include "user_folders.h"

using namespace ded;

namespace {

bool contains(const std::vector<Text>& words, const Text& word) {
    return std::find(words.begin(), words.end(), word) != words.end();
}

}  // namespace

TEST_CASE("gzip: damaged data is noticed") {
    for (const embedded::File& file : embedded::files()) {
        CAPTURE(file.name);
        const auto content = gzip::unpack(file.data);
        REQUIRE(content);
        CHECK(gzip::is_content(file.data, *content));
        Bytes other = *content;
        other[other.size() / 2] ^= 1;
        CHECK_FALSE(gzip::is_content(file.data, other));
        CHECK_FALSE(gzip::unpack(file.data.first(file.data.size() - 9)));
        CHECK_FALSE(gzip::unpack(file.data.subspan(1)));
    }
    CHECK_FALSE(gzip::unpack({}));
    CHECK_FALSE(gzip::is_content({}, ""));
}

TEST_CASE("spelling: words of three languages") {
    const UserFolders folders;
    Speller speller({"en", "ru", "fr"}, folders.root.path() / "dictionary.txt");
    speller.wait();
    REQUIRE(speller.has_dictionaries());
    for (const TextView word : {U"color", U"привет", U"Ёлка", U"français", U"don’t", U"кто-то", U"x", U"NASA",
                                U"abc1", U"日本語", U"mixтура"}) {
        CAPTURE(std::string(word.begin(), word.end()).size());
        CHECK(speller.is_correct(Text(word)));
    }
    for (const TextView word : {U"colr", U"превет", U"francais", U"red-gren"}) {
        CHECK_FALSE(speller.is_correct(Text(word)));
    }
    CHECK(contains(speller.suggest(U"превет"), U"привет"));
    CHECK(contains(speller.suggest(U"colr"), U"color"));
    CHECK(speller.mistakes(U"A colr of превет.") == std::vector<textutil::Range>{{2, 6}, {10, 16}});
    CHECK_FALSE(speller.is_correct(Text(5000, U'q') + U"a"));
}

TEST_CASE("spelling: own words are kept in a file") {
    const UserFolders folders;
    const auto file = folders.root.path() / "config" / "dictionary.txt";
    {
        Speller speller({"en"}, file);
        speller.wait();
        CHECK_FALSE(speller.is_correct(U"Dornix"));
        speller.add(U"Dornix");
        CHECK(speller.is_correct(U"Dornix"));
        CHECK(speller.is_correct(U"dornix"));
        speller.ignore(U"qwertyuiop");
        CHECK(speller.is_correct(U"Qwertyuiop"));
    }
    CHECK(files::read(file).data == "dornix\n");
    std::ofstream(file, std::ios::binary) << "dornix\r\nabcdefgh";  // edited by hand, no line end
    Speller speller({"en"}, file);
    speller.wait();
    CHECK(speller.is_correct(U"dornix"));
    CHECK(speller.is_correct(U"Abcdefgh"));
    CHECK_FALSE(speller.is_correct(U"qwertyuiop"));
    speller.add(U"zxcvb");
    CHECK(files::read(file).data == "dornix\r\nabcdefgh\nzxcvb\n");
}

TEST_CASE("spelling: damaged built-in dictionaries are written again") {
    const UserFolders folders;
    const auto files = spell::find_dictionary("fr");
    REQUIRE(files);
    const Bytes words = files::read(files->words).data;
    std::ofstream(files->words, std::ios::binary) << "damaged";
    REQUIRE(spell::find_dictionary("fr"));
    CHECK(files::read(files->words).data == words);
}

TEST_CASE("spelling: it can be closed while the dictionaries are loaded") {
    const UserFolders folders;
    for (int i = 0; i < 5; ++i) {
        Speller speller({"en", "ru", "fr"}, folders.root.path() / "dictionary.txt");
        CHECK(speller.is_correct(U"color"));
    }
}

TEST_CASE("comparing: every line is shown once and in order") {
    const std::vector<Text> left{U"a", U"b", U"the quick fox", U"c", U"d"};
    const std::vector<Text> right{U"a", U"the quack fox", U"c", U"new", U"d", U"e"};
    const Comparison result = compare_texts(left, right);
    using enum Difference;
    CHECK(result.rows == std::vector<ComparedRow>{{same, 0, 0},
                                                  {only_left, 1, -1},
                                                  {changed, 2, 1},
                                                  {same, 3, 2},
                                                  {only_right, -1, 3},
                                                  {same, 4, 4},
                                                  {only_right, -1, 5}});
    CHECK(result.starts == std::vector<Index>{1, 4, 6});
}

TEST_CASE("comparing: long texts take no time") {
    std::vector<Text> left;
    for (int i = 0; i < 200'000; ++i) {
        left.push_back(i % 3 == 0 ? Text(U"}")
                                  : U"line " + Text(1, static_cast<char32_t>(0x4E00 + i % 20'000)));
    }
    std::vector<Text> right = left;
    right.insert(right.begin() + 1000, U"new");
    right[150'000] = U"changed";
    right.erase(right.end() - 10);
    const Comparison result = compare_texts(left, right);
    CHECK(result.starts.size() == 3);
}
