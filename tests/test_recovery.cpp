#include <doctest/doctest.h>

#include "config.h"
#include "journal.h"
#include "line_edit.h"
#include "paths.h"
#include "recovery.h"
#include "sha1.h"
#include "textutil.h"
#include "user_folders.h"

using namespace ded;
namespace fs = std::filesystem;

namespace {

recovery::About about(const fs::path& file) {
    recovery::About out;
    out.file = file;
    out.encoding = Encoding::cp1251;
    out.line_end = LineEnd::crlf;
    return out;
}

Event key(const std::string& name) {
    Event event;
    event.key = name;
    const Text text = unicode::from_utf8(name);
    event.character = text.size() == 1 ? text[0] : U'\0';
    return event;
}

}  // namespace

TEST_CASE("sha1") {
    CHECK(sha1_hex("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(sha1_hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(sha1_hex(Bytes(1000000, 'a')) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

TEST_CASE("any text survives in a recovery copy") {
    const Text text = U"текст\n\r\U0001F600" + Text{0xDC80, 0xD83D, 0xDCFF, 0, 0x2028};
    CHECK(recovery::unpack(recovery::pack(textutil::split_lines(text))) == text);
    CHECK(recovery::unpack(recovery::pack({Text()})).empty());
}

TEST_CASE("a recovery copy of a closed window is found") {
    const UserFolders folders;
    const fs::path file = folders.work("заметки.txt");
    const std::string name = recovery::key_of(file);
    recovery::Copies window;
    {
        recovery::Copies crashed;
        const auto first = crashed.write(std::nullopt, file, "one", false, about(file));
        const auto second = crashed.write(first, file, "two", false, about(file));
        crashed.write(std::nullopt, {}, "untitled", false, {});
        CHECK(crashed.is_mine(second));
        CHECK(window.all().size() == 2);
    }
    const auto left = window.left(name);
    REQUIRE(left.size() == 1);
    CHECK(slurp(left[0].file()) == "two");
    CHECK(left[0].about().file == file);
    CHECK(left[0].about().encoding == Encoding::cp1251);
    CHECK(left[0].about().line_end == LineEnd::crlf);
    CHECK(window.left(recovery::kUntitled).size() == 1);
    window.drop(left[0]);
    CHECK(window.left(name).empty());
    CHECK(window.all().size() == 1);
}

TEST_CASE("a window never overwrites the copy of another one") {
    const UserFolders folders;
    const fs::path file = folders.work("a");
    recovery::Copies one;
    recovery::Copies two;
    const auto a = one.write(std::nullopt, file, "one", false, about(file));
    const auto b = two.write(std::nullopt, file, "two", false, about(file));
    CHECK(slurp(a.file()) == "one");
    CHECK(slurp(b.file()) == "two");
}

TEST_CASE("an encrypted copy replaces the open one") {
    const UserFolders folders;
    const fs::path file = folders.work("a");
    recovery::Copies copies;
    const auto open = copies.write(std::nullopt, file, "secret", false, about(file));
    const auto sealed = copies.write(open, file, "age", true, about(file));
    CHECK(sealed.file().extension() == ".age");
    for (const auto& entry : fs::directory_iterator(recovery::folder())) {
        CHECK(slurp(entry.path()).find("secret") == Bytes::npos);
    }
}

TEST_CASE("the journal keeps one line for a file and a day") {
    const UserFolders folders;
    const std::time_t morning = 1700000000;
    journal::add(folders.work("a"), {}, morning);
    journal::add(folders.work("a"), {}, morning + 60);
    journal::add(folders.work("b"), {}, morning + 120);
    journal::add(folders.work("a"), {}, morning + 3 * 24 * 3600);
    journal::add(folders.work("private/x"), {folders.work("private").string()}, morning);
    journal::add(folders.root / "tmp" / "temporary", {}, morning);
    journal::add(folders.work(".git/COMMIT_EDITMSG"), {}, morning);
    const auto entries = journal::entries();
    REQUIRE(entries.size() == 3);
    CHECK(entries[0].day > entries[1].day);
    CHECK(entries[1].path == paths::to_text(folders.work("b")));
    CHECK(entries[2].first != entries[2].last);
    journal::clear(entries[1].day);
    CHECK(journal::entries().size() == 1);
    journal::clear();
    CHECK(journal::entries().empty());
}

TEST_CASE("a damaged journal does no harm") {
    const UserFolders folders;
    journal::add(folders.work("a"), {}, 1700000000);
    for (const auto& entry : fs::recursive_directory_iterator(config::state_folder())) {
        if (entry.is_regular_file()) {
            const Bytes good = slurp(entry.path());
            spill(entry.path(), "garbage\n{\"t\": 5}\n\xff\xfe\n" + good + "{\"t\": \"2023-1");
        }
    }
    CHECK(journal::entries().size() == 1);
    journal::add(folders.work("b"), {}, 1700000000);  // after a line that was cut short
    CHECK(journal::entries().size() == 2);
}

TEST_CASE("an input field") {
    LineEdit edit(U"старый", {U"one", U"two"});
    CHECK(edit.handle(key("я")));  // replaces what was offered
    CHECK(edit.text() == U"я");
    edit.handle(key("C-p"));
    CHECK(edit.text() == U"one");
    edit.handle(key("Home"));
    edit.handle(key("Del"));
    edit.handle(key("É"));
    CHECK(edit.text() == U"Éne");
    edit.handle(key("End"));
    edit.handle(key("Backspace"));
    CHECK(edit.text() == U"Én");
    CHECK_FALSE(edit.handle(key("F5")));
}

TEST_CASE("names of files as text and back") {
    CHECK(paths::from_text(paths::to_text(fs::path(u8"папка/файл.txt"))) == fs::path(u8"папка/файл.txt"));
#ifndef _WIN32
    const fs::path odd("caf\xe9");
    CHECK(paths::from_text(paths::to_text(odd)) == odd);
#endif
    const UserFolders folders;
    CHECK(paths::expand_user("~") == paths::home());
    CHECK(paths::expand_user("~/a") == paths::home() / "a");
    CHECK(paths::shorten_home(paths::to_text(paths::home() / "a")).starts_with(U"~"));
    CHECK(paths::absolute(folders.root / "x" / ".." / "y") == folders.root / "y");
    CHECK(paths::is_inside(folders.work("a"), folders.root / "work"));
    CHECK_FALSE(paths::is_inside(folders.root / "workshop", folders.root / "work"));
}
