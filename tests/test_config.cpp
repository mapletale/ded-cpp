#include <doctest/doctest.h>

#include "config.h"
#include "user_folders.h"

using namespace ded;
namespace fs = std::filesystem;

namespace {

void write(const char* name, ByteView data) {
    fs::create_directories(config::folder());
    spill(config::file(name), data);
}

}  // namespace

TEST_CASE("settings keep their values") {
    const UserFolders folders;
    CHECK(Config::load().to_json() == Config().to_json());
    Config config;
    config.theme = "light";
    config.tab_width = 8;
    config.spell_languages = {"ru"};
    config.journal = true;
    config.save();
    CHECK(Config::load().to_json() == config.to_json());
}

TEST_CASE("settings of a wrong type or range do no harm") {
    const UserFolders folders;
    write("config.json", R"({"tab_width": "wide", "theme": 5, "right_margin": -3, "mouse": 1, "new": [1],
                             "spell_languages": "en", "language": "xx"})");
    const Config config = Config::load();
    CHECK(config.tab_width == 4);
    CHECK(config.theme == "modern");
    CHECK(config.right_margin >= 1);
    CHECK_FALSE(config::problem("config.json"));
}

TEST_CASE("a mistake in the settings is told") {
    const UserFolders folders;
    write("config.json", "{\"theme\": }");
    CHECK(config::problem("config.json"));
    CHECK(Config::load().theme == "modern");
    write("config.json", "[1]");
    CHECK(Config::load().theme == "modern");
    CHECK_FALSE(config::problem("keys.json"));  // there is no such file
}

TEST_CASE("own keys") {
    const UserFolders folders;
    write("keys.json", R"({"_help": "...", "C-s": "quit", "F5": 7})");
    CHECK(config::load_keys() == std::vector<std::pair<std::string, std::string>>{{"C-s", "quit"}});
}

TEST_CASE("the state remembers files") {
    const UserFolders folders;
    State state;
    for (const char* name : {"a", "b", "c"}) {
        spill(folders.work(name), "");
        state.touch(folders.work(name), Position{3, 4});
    }
    state.touch(folders.work("a"));
    state.set_bookmarks(folders.work("b"), {1, 5});
    state.save();
    const State loaded = State::load();
    CHECK(loaded.recent() == std::vector<fs::path>{folders.work("a"), folders.work("c"), folders.work("b")});
    CHECK(loaded.position(folders.work("b")) == Position{3, 4});
    CHECK(loaded.bookmarks(folders.work("b")) == Marks{1, 5});
    CHECK_FALSE(loaded.position(folders.work("none")));
}

TEST_CASE("two windows do not erase what the other one remembers") {
    const UserFolders folders;
    State one = State::load();
    State two = State::load();
    one.touch(folders.work("one"), Position{1, 1});
    one.add_history("find", U"first", false);
    one.set_macro(Json::Array{Text(U"x")});
    two.touch(folders.work("two"), Position{2, 2});
    two.add_history("find", U"second", false);
    one.save();
    two.save();
    const State both = State::load();
    CHECK(both.recent() == std::vector<fs::path>{folders.work("two"), folders.work("one")});
    CHECK(both.position(folders.work("one")) == Position{1, 1});
    CHECK(both.position(folders.work("two")) == Position{2, 2});
    CHECK(both.history("find") == std::vector<Text>{U"second", U"first"});
    CHECK(both.macro().array() != nullptr);
}

TEST_CASE("private lines are not written to the disk") {
    const UserFolders folders;
    State state;
    state.add_history("find", U"open", false);
    state.add_history("find", U"secret", true);
    CHECK(state.history("find") == std::vector<Text>{U"secret", U"open"});
    state.save();
    CHECK(slurp(config::file("state.json")).find("secret") == Bytes::npos);
    CHECK(State::load().history("find") == std::vector<Text>{U"open"});
}

TEST_CASE("a damaged state does no harm") {
    const UserFolders folders;
    for (const char* data :
         {"", "[]", R"({"recent": 5, "positions": [], "history": {"find": [1, "a"]}})",
          R"({"recent": [null, "/x"], "positions": {"/x": ["a", 1], "/y": [-5, -5]}, "session": 3})"}) {
        write("state.json", data);
        State state = State::load();
        CHECK_NOTHROW(state.save());
        CHECK_NOTHROW(State::load());
    }
}
