#include <doctest/doctest.h>

#include <chrono>

#include "exporting.h"
#include "helpers.h"
#include "printing.h"
#include "child_process.h"
#include "user_folders.h"

using namespace ded;
using namespace std::chrono_literals;

#ifdef _WIN32
TEST_CASE("programs on Windows: input, output, errors and arguments") {
    const auto cmd = process::find("cmd");
    REQUIRE(cmd);
    const auto sort = process::find("sort");
    REQUIRE(sort);
    const Bytes lines = "b\r\nc\r\na\r\n";
    const auto sorted = process::run({*sort}, {.input = lines, .keep_output = true, .patience = 20s});
    REQUIRE(sorted);
    CHECK(sorted->exit_code == 0);
    CHECK(sorted->output == "a\r\nb\r\nc\r\n");
    const auto failed = process::run({*cmd, "/c", "exit", "3"}, {.patience = 20s});
    REQUIRE(failed);
    CHECK(failed->exit_code == 3);
    const auto start = std::chrono::steady_clock::now();
    const auto endless =
        process::run({*cmd, "/c", "ping", "-n", "60", "127.0.0.1"}, {.keep_output = true, .patience = 1s});
    CHECK_FALSE(endless);
    CHECK(std::chrono::steady_clock::now() - start < 20s);
    CHECK_FALSE(process::find("no such program"));
    CHECK_FALSE(process::run({"no such program"}, {}));
}
#else
#include <unistd.h>

namespace {

std::filesystem::path script(const std::filesystem::path& name, const std::string& text) {
    spill(name, "#!/bin/sh\n" + text);
    std::filesystem::permissions(name, std::filesystem::perms::owner_all);
    return name;
}

// Only programs of this folder are found.
class OnlyPath {
  public:
    explicit OnlyPath(const std::filesystem::path& folder) : before_(std::getenv("PATH")) {
        ::setenv("PATH", folder.c_str(), 1);
    }
    OnlyPath(const OnlyPath&) = delete;
    OnlyPath& operator=(const OnlyPath&) = delete;
    ~OnlyPath() { ::setenv("PATH", before_.c_str(), 1); }

  private:
    std::string before_;
};

}  // namespace

TEST_CASE("programs: input, output, errors and arguments") {
    const TempFolder folder;
    const auto program = script(folder / "a b", "printf '%s|' \"$@\"; cat; echo wrong >&2; exit 3");
    const Bytes input = Bytes(3'000'000, 'x') + "end";
    const auto result =
        process::run({program, "", "it's \"$HOME\" *", "-я"},
                     {.input = input, .keep_output = true, .keep_errors = true, .patience = 30s});
    REQUIRE(result);
    CHECK(result->exit_code == 3);
    CHECK(result->output == "|it's \"$HOME\" *|-я|" + input);
    CHECK(result->errors == "wrong\n");
    CHECK_FALSE(process::run({folder / "nothing"}, {}));
}

TEST_CASE("programs: one that does not read, does not end, or leaves another one") {
    const TempFolder folder;
    const Bytes input(1'000'000, 'x');
    const auto deaf = process::run({script(folder / "deaf", "exit 0")}, {.input = input, .patience = 30s});
    REQUIRE(deaf);
    CHECK(deaf->exit_code == 0);
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(process::run({script(folder / "slow", "sleep 60 & sleep 60")},
                             {.keep_output = true, .patience = 300ms}));
    // The output stays open in the program that is left
    const auto left = process::run({script(folder / "left", "echo text; sleep 5 &")},
                                   {.keep_output = true, .patience = 4s});
    REQUIRE(left);
    CHECK(left->output == "text\n");
    const auto killed = process::run({script(folder / "killed", "kill -9 $$")}, {.patience = 30s});
    REQUIRE(killed);
    CHECK(killed->exit_code == -1);
    CHECK(std::chrono::steady_clock::now() - start < 10s);
}

TEST_CASE("programs are found in the folders of PATH") {
    const TempFolder folder;
    const OnlyPath path(folder.path());
    spill(folder / "text", "not a program");
    std::filesystem::create_directory(folder / "folder");
    CHECK_FALSE(process::find("text"));
    CHECK_FALSE(process::find("folder"));
    CHECK_FALSE(process::find("sh"));
    CHECK(process::find("tool") == std::nullopt);
    script(folder / "tool", "");
    CHECK(process::find("tool") == folder / "tool");
}

TEST_CASE("printing with lp and lpr") {
    const TempFolder folder;
    const OnlyPath path(folder.path());
    CHECK(printing::printers().empty());
    CHECK_THROWS_AS(printing::print(U"text", {}, 1), printing::NoSystem);

    const std::string keep =
        "PATH=/bin:/usr/bin; printf '%s ' \"$0\" \"$@\" > \"$(dirname \"$0\")/arguments\"; cat > \"$(dirname "
        "\"$0\")/data\"";
    script(folder / "lpr", keep);
    printing::print(U"Привет\xDC80\n", U"Office", 2);
    CHECK(slurp(folder / "arguments") == (folder / "lpr").string() + " -# 2 -P Office ");
    CHECK(slurp(folder / "data") == "Привет\uFFFD\n");

    script(folder / "lp", keep);
    script(folder / "lpstat", "echo One; echo; echo ' Two '");
    CHECK(printing::printers() == std::vector<Text>{U"One", U"Two"});
    printing::print(U"x", {}, 1);
    CHECK(slurp(folder / "arguments") == (folder / "lp").string() + " -n 1 ");

    script(folder / "lp", "echo 'lp: no paper' >&2; exit 1");
    CHECK_THROWS_WITH_AS(printing::print(U"x", {}, 1), "lp: no paper", printing::Error);
    script(folder / "lp", "exit 1");
    CHECK_THROWS_WITH_AS(printing::print(U"x", {}, 1), "lp", printing::Error);
}

TEST_CASE("PDF: nothing is left after the conversion") {
    const TempFolder programs;
    const UserFolders folders;
    const OnlyPath path(programs.path());
    const auto temporary = folders.root / "tmp";
    if (!std::filesystem::exists("/Applications/LibreOffice.app")) {
        CHECK_THROWS_AS(exporting::to_pdf(U"text"), exporting::NoOffice);
    }
    // --outdir is the sixth argument, the file is the seventh
    script(programs / "soffice",
           "PATH=/bin:/usr/bin; test -f \"$7\" || exit 1; printf '%%PDF fake' > \"$6/document.pdf\"");
    CHECK(exporting::to_pdf(U"text") == "%PDF fake");
    CHECK(std::filesystem::is_empty(temporary));
    script(programs / "soffice", "exit 0");
    CHECK_THROWS_AS(exporting::to_pdf(U"text"), exporting::Error);
    script(programs / "soffice", "exit 77");
    CHECK_THROWS_AS(exporting::to_pdf(U"text"), exporting::Error);
    CHECK(std::filesystem::is_empty(temporary));
}

TEST_CASE("PDF: the real LibreOffice" * doctest::skip(!process::find("soffice"))) {
    const Bytes data = exporting::to_pdf(U"Привет, мир!\n\tHello");
    CHECK(data.starts_with("%PDF-"));
    CHECK(data.size() > 1000);
}
#endif
