#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <thread>

#include "child_process.h"
#include "paths.h"

extern char** environ;  // NOLINT: the name is given by POSIX

namespace ded::process {
namespace {

using Clock = std::chrono::steady_clock;
using std::filesystem::path;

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

struct Pipe {
    Descriptor ours, theirs;

    bool open(bool we_write) {
        std::array<int, 2> ends{};
        if (::pipe(ends.data()) != 0) {
            return false;
        }
        ours.set(ends[we_write ? 1 : 0]);
        theirs.set(ends[we_write ? 0 : 1]);
        // A low number would be closed or replaced while the standard ones are set for the program
        for (Descriptor* end : {&ours, &theirs}) {
            const int fd = ::fcntl(end->get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            if (fd < 0) {
                return false;
            }
            end->set(fd);
        }
        return ::fcntl(ours.get(), F_SETFL, O_NONBLOCK) == 0;
    }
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

class Child {
  public:
    Child(const std::vector<path>& command, const Options& options)
        : input_(options.input), end_(Clock::now() + options.patience) {
        if (input_.empty() || pipes_[STDIN_FILENO].open(true)) {
            if ((!options.keep_output || pipes_[STDOUT_FILENO].open(false)) &&
                (!options.keep_errors || pipes_[STDERR_FILENO].open(false))) {
                start(command);
            }
        }
        for (Pipe& pipe : pipes_) {
            pipe.theirs.close();
        }
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    ~Child() {
        if (pid_ > 0) {
            ::kill(-pid_, SIGKILL);  // with everything that it has started
            ::waitpid(pid_, nullptr, 0);
        }
    }

    std::optional<Result> wait();

  private:
    void start(const std::vector<path>& command);
    bool transfer(std::chrono::milliseconds patience);
    void write_input();
    void read_to(Bytes& out, Descriptor& from);

    std::array<Pipe, 3> pipes_;
    ByteView input_;
    Result result_;
    pid_t pid_ = -1;
    Clock::time_point end_;
};

void Child::start(const std::vector<path>& command) {
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawnattr_init(&attributes);
    for (const int fd : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) {
        if (const int end = pipes_[static_cast<size_t>(fd)].theirs.get(); end >= 0) {
            ::posix_spawn_file_actions_adddup2(&actions, end, fd);
        } else {
            ::posix_spawn_file_actions_addopen(&actions, fd, "/dev/null", O_RDWR, 0);
        }
    }
    // A group of its own: xclip stays to serve the clipboard, and must not end with the terminal
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    sigaddset(&signals, SIGXFSZ);
    ::posix_spawnattr_setsigdefault(&attributes, &signals);
    ::posix_spawnattr_setpgroup(&attributes, 0);
    ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF);

    std::vector<char*> arguments;
    for (const path& argument : command) {
        arguments.push_back(const_cast<char*>(argument.c_str()));  // NOLINT: they are not changed
    }
    arguments.push_back(nullptr);
    if (::posix_spawnp(&pid_, arguments[0], &actions, &attributes, arguments.data(), environ) != 0) {
        pid_ = -1;
    }
    ::posix_spawnattr_destroy(&attributes);
    ::posix_spawn_file_actions_destroy(&actions);
}

void Child::write_input() {
    const IgnorePipe ignore;
    Descriptor& to = pipes_[STDIN_FILENO].ours;
    const ssize_t done = ::write(to.get(), input_.data(), input_.size());
    if (done > 0) {
        input_.remove_prefix(static_cast<size_t>(done));
    }
    if (input_.empty() || (done < 0 && errno != EAGAIN && errno != EINTR)) {
        to.close();  // all is sent, or the program does not want the rest
    }
}

void Child::read_to(Bytes& out, Descriptor& from) {
    std::array<char, 65536> buffer{};
    const ssize_t got = ::read(from.get(), buffer.data(), buffer.size());
    if (got > 0) {
        out.append(buffer.data(), static_cast<size_t>(got));
    } else if (got == 0 || (errno != EAGAIN && errno != EINTR)) {
        from.close();
    }
}

// Send and receive what is ready. False if there was nothing in this time, or nothing is left.
bool Child::transfer(std::chrono::milliseconds patience) {
    std::array<pollfd, 3> waits{};
    for (size_t i = 0; i < waits.size(); ++i) {  // poll() skips negative numbers
        waits[i] = {.fd = pipes_[i].ours.get(),
                    .events = i == STDIN_FILENO ? short{POLLOUT} : short{POLLIN},
                    .revents = 0};
    }
    if (std::all_of(waits.begin(), waits.end(), [](const pollfd& one) { return one.fd < 0; })) {
        std::this_thread::sleep_for(patience);
        return false;
    }
    if (::poll(waits.data(), waits.size(), static_cast<int>(patience.count())) <= 0) {
        return false;
    }
    if (waits[STDIN_FILENO].revents != 0) {
        write_input();
    }
    if (waits[STDOUT_FILENO].revents != 0) {
        read_to(result_.output, pipes_[STDOUT_FILENO].ours);
    }
    if (waits[STDERR_FILENO].revents != 0) {
        read_to(result_.errors, pipes_[STDERR_FILENO].ours);
    }
    return true;
}

std::optional<Result> Child::wait() {
    using std::chrono::milliseconds;
    milliseconds pause{1};
    while (pid_ > 0) {
        int status = 0;
        const pid_t done = ::waitpid(pid_, &status, WNOHANG);
        if (done == pid_) {
            pid_ = -1;
            while (transfer(milliseconds(0))) {  // what it has written before the end
            }
            result_.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            return std::move(result_);
        }
        if ((done < 0 && errno != EINTR) || Clock::now() >= end_) {
            break;
        }
        pause = transfer(pause) ? milliseconds(1) : std::min(pause * 2, milliseconds(50));
    }
    return std::nullopt;
}

}  // namespace

std::optional<path> find(const std::string& name) {
    const Bytes folders = paths::variable("PATH").value_or("/usr/bin:/bin").native();
    for (size_t at = 0; at <= folders.size();) {
        const size_t end = std::min(folders.find(':', at), folders.size());
        const path file = path(folders.substr(at, end - at)) / name;
        std::error_code error;
        if (file.is_absolute() && std::filesystem::is_regular_file(file, error) &&
            ::access(file.c_str(), X_OK) == 0) {
            return file;
        }
        at = end + 1;
    }
    return std::nullopt;
}

std::optional<Result> run(const std::vector<path>& command, const Options& options) {
    return Child(command, options).wait();
}

}  // namespace ded::process
