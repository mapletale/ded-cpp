#include <doctest/doctest.h>

#include "buffer.h"
#include "helpers.h"

using namespace ded;

namespace {

void type(Buffer& buffer, TextView text) {
    buffer.begin(EditKind::edit, {});
    buffer.insert({}, text);
    buffer.end({});
}

Buffer::Unlock with(ByteView password) {
    return [password](ByteView data) { return crypt::unlock(data, password); };
}

}  // namespace

TEST_CASE("a file is opened, changed and saved") {
    const TempFolder folder;
    const auto path = folder / u8"имя.txt";
    spill(path, "\xF0\xE0\xE7\r\n\xE4\xE2\xE0\r\n");  // "раз", "два" in Windows-1251
    Buffer buffer;
    buffer.load(path, {.encoding = Encoding::cp1251, .guess = {}, .unlock = {}});
    CHECK(u8(buffer.text()) == "раз\nдва\n");
    CHECK(buffer.forced_encoding);
    CHECK_FALSE(buffer.modified());
    type(buffer, U"я");
    CHECK(buffer.modified());
    buffer.save(path);
    CHECK_FALSE(buffer.modified());
    CHECK(slurp(path) == "\xFF\xF0\xE0\xE7\r\n\xE4\xE2\xE0\r\n");
    CHECK(buffer.stamp == files::stamp(path));
    buffer.undo();
    CHECK(buffer.modified());
    buffer.redo();
    CHECK_FALSE(buffer.modified());
}

TEST_CASE("a character that the encoding does not have leaves the file alone") {
    const TempFolder folder;
    const auto path = folder / "f";
    spill(path, "old");
    Buffer buffer;
    buffer.load(path);
    buffer.format.encoding = Encoding::cp1251;
    type(buffer, U"日");
    CHECK_THROWS_AS(buffer.save(path), encodings::CannotEncode);
    CHECK(slurp(path) == "old");
    CHECK(buffer.modified());
}

TEST_CASE("a save that fails leaves the text changed") {
    const TempFolder folder;
    Buffer buffer;
    type(buffer, U"x");
    CHECK_THROWS_AS(buffer.save(folder / "missing" / "f"), std::system_error);
    CHECK(buffer.modified());
    CHECK(buffer.path.empty());
}

TEST_CASE("a save that fails halfway is not a change by another program") {
    const TempFolder folder;
    const auto path = folder / "f";
    spill(path, "old");
    std::filesystem::create_hard_link(path, folder / "second name");  // so it is written over
    Buffer buffer;
    buffer.load(path);
    type(buffer, U"something new ");
    int left = 1;
    files::testing::set_hook([&](std::string_view call, bool after) {
        const bool fails = !after && call == "write" && left-- <= 0;
        return fails ? std::make_error_code(std::errc::io_error) : std::error_code();
    });
    CHECK_THROWS_AS(buffer.save(path), files::DamagedFile);
    files::testing::set_hook({});
    CHECK(buffer.stamp == files::stamp(path));
    spill(path, "written by another program");
    const auto stamp = buffer.stamp;
    files::testing::set_hook([](std::string_view call, bool after) {
        return !after && call == "write" ? std::make_error_code(std::errc::io_error) : std::error_code();
    });
    CHECK_THROWS_AS(buffer.save(path), std::system_error);
    files::testing::set_hook({});
    CHECK(buffer.stamp == stamp);  // that change is still not known here
}

TEST_CASE("the backup has the old text") {
    const TempFolder folder;
    const auto path = folder / "f";
    spill(path, "old");
    Buffer buffer;
    buffer.load(path);
    type(buffer, U"new ");
    buffer.save(path, {.backup = true, .before_overwrite = {}});
    CHECK(slurp(path) == "new old");
    CHECK(slurp(folder / "f~") == "old");
    CHECK(buffer.backup_error.empty());
}

TEST_CASE("an encrypted file stays encrypted") {
    const TempFolder folder;
    const auto path = folder / "f";
    crypt::Lock lock("пароль");
    spill(path, lock.seal("тайна"));
    Buffer buffer;
    buffer.load(path, {.encoding = {}, .guess = {}, .unlock = with("пароль")});
    CHECK(u8(buffer.text()) == "тайна");
    type(buffer, U"моя ");
    buffer.save(path, {.backup = true, .before_overwrite = {}});
    CHECK(crypt::is_encrypted(slurp(path)));
    CHECK(crypt::unlock(slurp(path), ByteView("пароль")).plain == "моя тайна");
    CHECK(crypt::is_encrypted(slurp(folder / "f~")));

    Buffer wrong;
    CHECK_THROWS_AS(wrong.load(path, {.encoding = {}, .guess = {}, .unlock = with("другой")}), crypt::Error);
    CHECK(wrong.path.empty());
}

TEST_CASE("the first encryption leaves no copy of the open text") {
    const TempFolder folder;
    const auto path = folder / "f";
    spill(path, "secret");
    Buffer buffer;
    buffer.load(path);
    buffer.lock = std::make_shared<crypt::Lock>("password");
    buffer.save(path, {.backup = true, .before_overwrite = {}});
    CHECK(crypt::is_encrypted(slurp(path)));
    CHECK_FALSE(std::filesystem::exists(folder / "f~"));
}

TEST_CASE("bookmarks follow edits") {
    Buffer buffer;
    buffer.reset(std::vector<Text>{U"a", U"b", U"c", U"d"});
    buffer.marks = {1, 3};
    buffer.insert({0, 0}, U"x\ny\n");
    CHECK(buffer.marks == Marks{3, 5});
    buffer.close_group();
    buffer.begin(EditKind::edit, {});
    buffer.erase({0, 0}, {2, 0});
    CHECK(buffer.marks == Marks{1, 3});
    buffer.undo();
    CHECK(buffer.marks == Marks{3, 5});
}
