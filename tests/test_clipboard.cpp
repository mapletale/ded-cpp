#include <doctest/doctest.h>

#include <chrono>

#include "clipboard.h"
#include "helpers.h"

using namespace ded;

TEST_CASE("the command that gives a text to the terminal") {
    CHECK(clipboard::terminal_sequence(PackedText(U""), false) == "\x1b]52;c;\x07");
    CHECK(clipboard::terminal_sequence(PackedText(U"a"), false) == "\x1b]52;c;YQ==\x07");
    CHECK(clipboard::terminal_sequence(PackedText(U"ab"), false) == "\x1b]52;c;YWI=\x07");
    CHECK(clipboard::terminal_sequence(PackedText(U"Привет"), false) == "\x1b]52;c;0J/RgNC40LLQtdGC\x07");
    CHECK(clipboard::terminal_sequence(PackedText(U"a"), true) == "\x1bPtmux;\x1b\x1b]52;c;YQ==\x07\x1b\\");
    CHECK(clipboard::terminal_sequence(PackedText(Text(200'000, U'a')), false).empty());
}

#if defined(__linux__)
#include <cstdlib>

namespace {

// A folder with a fake xclip, the only program that can be found.
class FakeClipboard {
  public:
    explicit FakeClipboard(const std::string& script) : old_path_(std::getenv("PATH")) {
        spill(folder_ / "xclip", "#!/bin/sh\n" + script);
        std::filesystem::permissions(folder_ / "xclip", std::filesystem::perms::owner_all);
        ::setenv("PATH", folder_.path().c_str(), 1);
        ::setenv("DISPLAY", ":0", 1);
        ::unsetenv("WAYLAND_DISPLAY");
        ::setenv("STORE", (folder_ / "store").c_str(), 1);
    }
    FakeClipboard(const FakeClipboard&) = delete;
    FakeClipboard& operator=(const FakeClipboard&) = delete;
    ~FakeClipboard() {
        ::setenv("PATH", old_path_.c_str(), 1);
        ::unsetenv("DISPLAY");
    }

  private:
    TempFolder folder_;
    std::string old_path_;
};

constexpr const char* kStore =
    "PATH=/usr/bin:/bin\nif [ \"$3\" = -in ]; then cat > \"$STORE\"; else cat \"$STORE\"; fi\n";

}  // namespace

TEST_CASE("copying and pasting through another program") {
    const FakeClipboard fake(kStore);
    Text text = U"Привет\r\nмир\n日本 \U0001F600\n";
    while (text.size() < 300'000) {  // more than a pipe holds
        text += text;
    }
    CHECK(clipboard::copy(PackedText(text)));
    Text wanted = text;
    std::erase(wanted, U'\r');
    CHECK(clipboard::paste() == wanted);
}

TEST_CASE("a clipboard that fails or hangs does not stop the editor") {
    {
        const FakeClipboard fake("exit 1\n");
        CHECK_FALSE(clipboard::copy(PackedText(U"a")));
        CHECK_FALSE(clipboard::copy(PackedText(Text(1'000'000, U'a'))));  // nobody reads the pipe
        CHECK_FALSE(clipboard::paste().has_value());
    }
    const FakeClipboard fake("exec /bin/sleep 20\n");
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(clipboard::copy(PackedText(U"a")));
    CHECK_FALSE(clipboard::paste().has_value());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(6));
}

TEST_CASE("without a clipboard") {
    const FakeClipboard fake(kStore);
    ::unsetenv("DISPLAY");
    CHECK_FALSE(clipboard::copy(PackedText(U"a")));
    CHECK_FALSE(clipboard::paste().has_value());
}
#endif

#if defined(_WIN32)
TEST_CASE("the clipboard of Windows") {
    if (clipboard::copy(PackedText(U"проба"))) {  // a service has no clipboard
        const Text text = U"Привет\nмир 日本 \U0001F600\n";
        CHECK(clipboard::copy(PackedText(text)));
        CHECK(clipboard::paste() == text);
    }
}
#endif
