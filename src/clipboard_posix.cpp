#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "clipboard.h"
#include "unicode.h"

extern char** environ;  // NOLINT: the name is given by POSIX

namespace ded::clipboard {
namespace {

using Clock = std::chrono::steady_clock;
using Command = std::vector<const char*>;

constexpr std::chrono::seconds kPatience{1};

bool has(const char* variable) {
    const char* value = std::getenv(variable);
    return value != nullptr && *value != '\0';
}

class Descriptor {
  public:
    explicit Descriptor(int fd = -1) : fd_(fd) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { close(); }
    int get() const { return fd_; }
    void set(int fd) {
        close();
        fd_ = fd;
    }
    void close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

  private:
    int fd_;
};

// A program that ends without reading its input must not take this one with it.
class IgnorePipe {
  public:
    IgnorePipe() {
        struct sigaction action{};
        action.sa_handler = SIG_IGN;
        ::sigaction(SIGPIPE, &action, &old_);
    }
    IgnorePipe(const IgnorePipe&) = delete;
    IgnorePipe& operator=(const IgnorePipe&) = delete;
    ~IgnorePipe() { ::sigaction(SIGPIPE, &old_, nullptr); }

  private:
    struct sigaction old_{};
};

// Runs a program with one end of a pipe as its input or output.
class Child {
  public:
    Child(const Command& command, bool writes) {
        std::array<int, 2> ends{};
        if (::pipe(ends.data()) != 0) {
            return;
        }
        Descriptor theirs(ends[writes ? 1 : 0]);
        ours_.set(ends[writes ? 0 : 1]);
        ::fcntl(ours_.get(), F_SETFD, FD_CLOEXEC);
        ::fcntl(ours_.get(), F_SETFL, O_NONBLOCK);

        posix_spawn_file_actions_t actions;
        posix_spawnattr_t attributes;
        ::posix_spawn_file_actions_init(&actions);
        ::posix_spawnattr_init(&attributes);
        for (const int fd : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) {
            if (fd == (writes ? STDOUT_FILENO : STDIN_FILENO)) {
                ::posix_spawn_file_actions_adddup2(&actions, theirs.get(), fd);
            } else {
                ::posix_spawn_file_actions_addopen(&actions, fd, "/dev/null", O_RDWR, 0);
            }
        }
        if (theirs.get() > STDERR_FILENO) {
            ::posix_spawn_file_actions_addclose(&actions, theirs.get());
        }
        // A group of its own: xclip stays to serve the clipboard, and must not end with the terminal
        sigset_t signals;
        ::sigemptyset(&signals);
        ::sigaddset(&signals, SIGPIPE);
        ::posix_spawnattr_setsigdefault(&attributes, &signals);
        ::posix_spawnattr_setpgroup(&attributes, 0);
        ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);

        std::vector<char*> arguments;
        for (const char* argument : command) {
            arguments.push_back(const_cast<char*>(argument));  // NOLINT: posix_spawn does not change them
        }
        arguments.push_back(nullptr);
        if (::posix_spawnp(&pid_, command[0], &actions, &attributes, arguments.data(), environ) != 0) {
            pid_ = -1;
        }
        ::posix_spawnattr_destroy(&attributes);
        ::posix_spawn_file_actions_destroy(&actions);
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child() {
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            ::waitpid(pid_, nullptr, 0);
        }
    }

    bool started() const { return pid_ > 0; }

    bool send(ByteView data) {
        const IgnorePipe ignore;
        while (!data.empty()) {
            if (!wait_for(POLLOUT)) {
                return false;
            }
            const ssize_t done = ::write(ours_.get(), data.data(), data.size());
            if (done > 0) {
                data.remove_prefix(static_cast<size_t>(done));
            } else if (errno != EAGAIN && errno != EINTR) {
                return false;
            }
        }
        ours_.close();
        return true;
    }

    std::optional<Bytes> receive() {
        Bytes out;
        std::array<char, 65536> buffer{};
        while (wait_for(POLLIN)) {
            const ssize_t got = ::read(ours_.get(), buffer.data(), buffer.size());
            if (got == 0) {
                return out;
            }
            if (got > 0) {
                out.append(buffer.data(), static_cast<size_t>(got));
            } else if (errno != EAGAIN && errno != EINTR) {
                break;
            }
        }
        return std::nullopt;
    }

    // Has the program ended well?
    bool finish() {
        while (true) {
            int status = 0;
            const pid_t done = ::waitpid(pid_, &status, WNOHANG);
            if (done == pid_) {
                pid_ = -1;
                return WIFEXITED(status) && WEXITSTATUS(status) == 0;
            }
            if ((done < 0 && errno != EINTR) || Clock::now() >= end_) {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }

  private:
    bool wait_for(short what) const {
        while (true) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(end_ - Clock::now()).count();
            pollfd entry{.fd = ours_.get(), .events = what, .revents = 0};
            const int ready = left <= 0 ? 0 : ::poll(&entry, 1, static_cast<int>(left));
            if (ready > 0) {
                return true;
            }
            if (ready == 0 || errno != EINTR) {
                return false;
            }
        }
    }

    Descriptor ours_;
    pid_t pid_ = -1;
    Clock::time_point end_ = Clock::now() + kPatience;
};

std::vector<Command> commands(bool writes) {
    std::vector<Command> out;
#ifdef __APPLE__
    out.push_back({writes ? "pbpaste" : "pbcopy"});
#endif
    if (has("WAYLAND_DISPLAY")) {
        out.push_back(writes ? Command{"wl-paste", "--no-newline"} : Command{"wl-copy"});
    }
    if (has("DISPLAY")) {
        out.push_back({"xclip", "-selection", "clipboard", writes ? "-out" : "-in"});
        out.push_back({"xsel", "--clipboard", writes ? "--output" : "--input"});
    }
    return out;
}

}  // namespace

bool copy(TextView text) {
    const Bytes data = unicode::to_utf8(text);
    const auto all = commands(false);
    return std::any_of(all.begin(), all.end(), [&](const Command& command) {
        Child child(command, false);
        return child.started() && child.send(data) && child.finish();
    });
}

std::optional<Text> paste() {
    for (const Command& command : commands(true)) {
        Child child(command, true);
        if (!child.started()) {
            continue;
        }
        auto data = child.receive();
        if (data && child.finish()) {
            const Text text = unicode::from_utf8(*data);
            Text out;
            out.reserve(text.size());
            for (size_t i = 0; i < text.size(); ++i) {
                if (text[i] != U'\r' || i + 1 == text.size() || text[i + 1] != U'\n') {
                    out += text[i];
                }
            }
            return out;
        }
    }
    return std::nullopt;
}

}  // namespace ded::clipboard
