// The process is killed (kill -9) at every step of saving: before and after every call to the
// system and between the halves of the data.
#include <doctest/doctest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <functional>
#include <set>

#include "file_store.h"
#include "helpers.h"

using namespace ded;
namespace fs = std::filesystem;

namespace {

bool run_and_kill(int step, const std::function<void()>& job) {
    const pid_t child = ::fork();
    if (child == 0) {
        files::testing::set_hook([&step](std::string_view, bool) -> std::error_code {
            if (--step == 0) {
                ::kill(::getpid(), SIGKILL);
            }
            return {};
        });
        job();
        ::_exit(0);
    }
    int status = 0;
    ::waitpid(child, &status, 0);
    return WIFSIGNALED(status);
}

}  // namespace

TEST_CASE("killed at any step of saving") {
    const Bytes old(27000, 'o');
    const Bytes text(36000, 'n');
    for (const bool hard_link : {false, true}) {
        std::set<Bytes> seen;
        int step = 0;
        while (true) {
            ++step;
            const TempFolder folder;
            const fs::path file = folder / "a.txt";
            spill(file, old);
            spill(folder / "a.txt~", "older");
            if (hard_link) {
                fs::create_hard_link(file, folder / "b.txt");
            }
            const bool killed = run_and_kill(step, [&] {
                files::make_backup(file);
                files::store(file, text, [&] { files::write_private(folder / "copy", text); });
            });
            const Bytes now = slurp(file);
            const Bytes backup = slurp(folder / "a.txt~");
            CAPTURE(step);
            CAPTURE(hard_link);
            CHECK((backup == "older" || backup == old));
            if (now == old || now == text) {
                seen.insert(now);
            } else {
                // only a file that cannot be swapped may be cut short, and then the text is in a copy
                CHECK(hard_link);
                CHECK((backup == old));
                CHECK((slurp(folder / "copy") == text));
            }
            if (!killed) {
                CHECK((now == text));
                break;
            }
        }
        CHECK(step > 40);
        CHECK(seen.size() == 2);
    }
}
