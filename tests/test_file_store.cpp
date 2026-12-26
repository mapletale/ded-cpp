#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

#include "errors.h"
#include "file_store.h"
#include "helpers.h"
#include "unicode.h"

#ifndef _WIN32
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#endif
#ifdef __linux__
#include <sys/xattr.h>
#endif

using namespace ded;
namespace fs = std::filesystem;

namespace {

struct Reset {
    ~Reset() { files::testing::set_hook(nullptr); }
};

bool has_leftovers(const fs::path& folder) {
    return std::any_of(fs::directory_iterator(folder), fs::directory_iterator(), [](const auto& entry) {
        return entry.path().filename().string().starts_with(".ded-");
    });
}

}  // namespace

TEST_CASE("a new file, a longer one and a shorter one") {
    const TempFolder folder;
    const fs::path file = folder / "файл 你.txt";
    for (const Bytes& text : {Bytes("first"), Bytes(100000, 'x'), Bytes("last"), Bytes()}) {
        files::store(file, text);
        CHECK((slurp(file) == text));
        CHECK((files::read(file).data == text));
    }
    CHECK_FALSE(has_leftovers(folder.path()));
}

TEST_CASE("the stamp changes with the file") {
    const TempFolder folder;
    const fs::path file = folder / "a";
    CHECK_FALSE(files::stamp(file));
    files::store(file, "one");
    const auto first = files::stamp(file);
    REQUIRE(first);
    CHECK((files::read(file).stamp == *first));
    const auto time = fs::last_write_time(file);
    files::store(file, "three");
    fs::last_write_time(file, time);
    CHECK((files::stamp(file) != first));  // by the size alone
}

TEST_CASE("a file with two names stays one file") {
    const TempFolder folder;
    spill(folder / "a", "old");
    fs::create_hard_link(folder / "a", folder / "b");
    bool asked = false;
    files::store(folder / "a", "new text", [&] {
        asked = true;
        CHECK(slurp(folder / "a") == "old");
    });
    CHECK(asked);
    CHECK(slurp(folder / "b") == "new text");
    files::store(folder / "a", "x");
    CHECK(slurp(folder / "b") == "x");
}

TEST_CASE("only ordinary files are written") {
    const TempFolder folder;
    fs::create_directory(folder / "d");
    CHECK_THROWS_AS(files::store(folder / "d", "x"), std::system_error);
    CHECK_THROWS_AS(files::store(folder / "none" / "a", "x"), std::system_error);
    CHECK_THROWS_AS(files::read(folder / "none"), std::system_error);
}

TEST_CASE("the backup") {
    const TempFolder folder;
    spill(folder / "a.txt", "text");
    files::make_backup(folder / "a.txt");
    CHECK(slurp(folder / "a.txt~") == "text");
}

// Every call to the system fails in turn, with every kind of error.
TEST_CASE("a disk that fails at any call") {
    const Reset reset;
    const Bytes old = "old text, старый текст";
    const Bytes text(5000, 'n');
    size_t failures = 0;
    for (const bool hard_link : {false, true}) {
        for (const std::errc code : {std::errc::no_space_on_device, std::errc::io_error,
                                     std::errc::permission_denied, std::errc::operation_not_permitted,
                                     std::errc::read_only_file_system, std::errc::invalid_argument}) {
            for (int nth = 1;; ++nth) {
                const TempFolder folder;
                const fs::path file = folder / "a.txt";
                spill(file, old);
                if (hard_link) {
                    fs::create_hard_link(file, folder / "b.txt");
                }
                int left = nth;
                std::string failed;
                files::testing::set_hook([&](std::string_view call, bool after) -> std::error_code {
                    if (!after && --left == 0) {
                        failed = call;
                        return std::make_error_code(code);
                    }
                    return {};
                });
                bool saved = false;
                try {
                    files::store(file, text);
                    saved = true;
                } catch (const std::system_error&) {
                    saved = false;
                }
                files::testing::set_hook(nullptr);
                CAPTURE(failed);
                CAPTURE(nth);
                CAPTURE(hard_link);
                CHECK((slurp(file) == (saved ? text : old)));
                if (failed != "remove") {
                    CHECK_FALSE(has_leftovers(folder.path()));
                }
                if (left > 0) {
                    CHECK(saved);
                    break;
                }
                ++failures;
            }
        }
    }
    CHECK(failures > 100);
}

TEST_CASE("a double failure is told apart") {
    const Reset reset;
    const TempFolder folder;
    spill(folder / "a", "old");
    fs::create_hard_link(folder / "a", folder / "b");
    files::testing::set_hook([](std::string_view call, bool after) {
        return !after && call == "write" ? std::make_error_code(std::errc::io_error) : std::error_code();
    });
    CHECK_THROWS_AS(files::store(folder / "a", "new"), files::DamagedFile);
}

TEST_CASE("the data reaches the disk before the old file goes") {
    const Reset reset;
    const TempFolder folder;
    spill(folder / "a", "old");
    std::vector<std::string> calls;
    files::testing::set_hook([&](std::string_view call, bool after) -> std::error_code {
        if (!after && (call.starts_with("sync") || call == "rename")) {
            calls.emplace_back(call);
        }
        return {};
    });
    files::store(folder / "a", "new");
#ifdef _WIN32
    CHECK(calls == std::vector<std::string>{"sync", "rename"});
#else
    CHECK(calls == std::vector<std::string>{"sync", "rename", "sync folder"});
#endif
}

#ifdef _WIN32

TEST_CASE("a file that another program has open") {
    const TempFolder folder;
    spill(folder / "a", "old");
    const std::ifstream reader(folder / "a", std::ios::binary);
    try {
        files::store(folder / "a", "new");
        CHECK(slurp(folder / "a") == "new");
    } catch (const std::system_error&) {
        CHECK(slurp(folder / "a") == "old");
    }
    CHECK_FALSE(has_leftovers(folder.path()));
}

TEST_CASE("a file marked as read-only is not changed") {
    const TempFolder folder;
    spill(folder / "a", "old");
    fs::permissions(folder / "a", fs::perms::owner_read);
    CHECK_THROWS_AS(files::store(folder / "a", "new"), std::system_error);
    CHECK(slurp(folder / "a") == "old");
    const auto is_marked = [&] {
        return (fs::status(folder / "a").permissions() & fs::perms::owner_write) == fs::perms::none;
    };
    {
        const files::Unprotected open(folder / "a");
        files::store(folder / "a", "new");
        CHECK_FALSE(is_marked());
    }
    CHECK(slurp(folder / "a") == "new");
    CHECK(is_marked());
    {
        const files::Unprotected open(folder / "a");
        CHECK_THROWS_AS(files::store(folder / "none" / "a", "new"), std::system_error);
    }
    CHECK(is_marked());
    fs::permissions(folder / "a", fs::perms::owner_all);
    {
        const files::Unprotected open(folder / "a");
    }
    CHECK_FALSE(is_marked());
}

TEST_CASE("errors of Windows are told in Unicode") {
    const std::error_code denied(5, std::system_category());
    const std::string text = error_text(denied);
    CHECK(text.size() > 5);
    CHECK(text.back() != '\n');
    CHECK(unicode::to_utf8(unicode::from_utf8(text)) == text);
    CHECK(error_text(std::system_error(denied, "open")) == text);
    CHECK(error_text(std::runtime_error("words")) == "words");
    CHECK(error_text(std::make_error_code(std::errc::no_space_on_device)).size() > 5);
}

#else

TEST_CASE("symbolic links are followed") {
    const TempFolder folder;
    fs::create_directory(folder / "d");
    spill(folder / "d" / "real", "old");
    fs::create_symlink("d/real", folder / "link");
    fs::create_symlink("link", folder / "second");
    files::store(folder / "second", "new");
    CHECK(slurp(folder / "d" / "real") == "new");
    CHECK(fs::is_symlink(folder / "second"));
    CHECK(fs::is_symlink(folder / "link"));

    SUBCASE("to a file that does not exist yet") {
        fs::create_symlink("d/fresh", folder / "dangling");
        files::store(folder / "dangling", "x");
        CHECK(slurp(folder / "d" / "fresh") == "x");
        CHECK(fs::is_symlink(folder / "dangling"));
    }
    SUBCASE("in a circle") {
        fs::create_symlink("two", folder / "one");
        fs::create_symlink("one", folder / "two");
        CHECK_THROWS_AS(files::store(folder / "one", "x"), std::system_error);
    }
}

TEST_CASE("permissions") {
    const TempFolder folder;
    const auto mode = [&](const char* name) {
        struct stat st{};
        ::stat((folder / name).c_str(), &st);
        return st.st_mode & 07777U;
    };
    spill(folder / "script", "x");
    ::chmod((folder / "script").c_str(), 0751);
    files::store(folder / "script", "y");
    CHECK(mode("script") == 0751U);

    const mode_t mask = ::umask(027);
    files::store(folder / "fresh", "y");
    ::umask(mask);
    CHECK(mode("fresh") == 0640U);

    files::write_private(folder / "private", "y");
    CHECK(mode("private") == 0600U);

    ::chmod((folder / "fresh").c_str(), 0600);
    files::make_backup(folder / "fresh");
    CHECK(mode("fresh~") == 0600U);
}

TEST_CASE("a pipe is refused and not waited for") {
    const TempFolder folder;
    REQUIRE(::mkfifo((folder / "pipe").c_str(), 0600) == 0);
    CHECK_THROWS_AS(files::store(folder / "pipe", "x"), std::system_error);
}

#ifdef __linux__
TEST_CASE("extended attributes are kept") {
    const TempFolder folder;
    const fs::path file = folder / "a";
    spill(file, "old");
    if (::setxattr(file.c_str(), "user.note", "hello", 5, 0) != 0) {
        MESSAGE("this disk has no extended attributes");
        return;
    }
    files::store(file, "new");
    char value[8] = {};
    CHECK(::getxattr(file.c_str(), "user.note", value, sizeof value) == 5);
    CHECK(std::string(value) == "hello");
}
#endif

TEST_CASE("a protected folder with a writable file") {
    if (::geteuid() == 0) {
        MESSAGE("root may write anywhere");
        return;
    }
    const TempFolder folder;
    fs::create_directory(folder / "d");
    spill(folder / "d" / "a", "old");
    ::chmod((folder / "d").c_str(), 0500);
    bool asked = false;
    files::store(folder / "d" / "a", "new", [&] { asked = true; });
    CHECK(asked);
    CHECK(slurp(folder / "d" / "a") == "new");
    CHECK_THROWS_AS(files::store(folder / "d" / "b", "x"), std::system_error);
    ::chmod((folder / "d").c_str(), 0700);
}

// The system itself refuses to write more than a certain size.
TEST_CASE("a disk that is really full") {
    for (const bool hard_link : {false, true}) {
        const TempFolder folder;
        const Bytes old(20000, 'o');
        spill(folder / "a", old);
        if (hard_link) {
            fs::create_hard_link(folder / "a", folder / "b");
        }
        const pid_t child = ::fork();
        if (child == 0) {
            ::signal(SIGXFSZ, SIG_IGN);
            const rlimit limit{20100, RLIM_INFINITY};
            ::setrlimit(RLIMIT_FSIZE, &limit);
            try {
                files::store(folder / "a", Bytes(50000, 'n'));
            } catch (const files::DamagedFile&) {
                ::_exit(2);
            } catch (const std::system_error&) {
                ::_exit(0);
            }
            ::_exit(1);
        }
        int status = 0;
        ::waitpid(child, &status, 0);
        CHECK(status == 0);
        CHECK((slurp(folder / "a") == old));
        CHECK_FALSE(has_leftovers(folder.path()));
    }
}

#endif
