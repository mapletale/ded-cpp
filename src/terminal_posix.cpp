#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <stdexcept>
#include <system_error>

#include "i18n.h"
#include "terminal.h"

namespace ded {
namespace {

// Everything that a signal handler needs. There is one terminal.
int wake_write = -1;
volatile std::sig_atomic_t resized = 0;
volatile std::sig_atomic_t continued = 0;
volatile std::sig_atomic_t stop_by = 0;
int crash_fd = -1;
termios crash_mode{};
std::array<char, 256> crash_text{};
size_t crash_size = 0;

constexpr std::array kStops = {SIGHUP, SIGTERM, SIGINT};
constexpr std::array kCrashes = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};

void on_signal(int number) {
    const int error = errno;
    if (number == SIGWINCH) {
        resized = 1;
    } else if (number == SIGCONT) {
        continued = 1;
    } else {
        stop_by = number;
    }
    const char byte = 0;
    [[maybe_unused]] const ssize_t ignored = ::write(wake_write, &byte, 1);
    errno = error;
}

// A crash must not leave the shell in a terminal that shows nothing.
void on_crash(int number) {
    [[maybe_unused]] const ssize_t ignored = ::write(crash_fd, crash_text.data(), crash_size);
    ::tcsetattr(crash_fd, TCSANOW, &crash_mode);
    ::raise(number);  // the handler is gone by now (SA_RESETHAND)
}

void set_signal(int number, void (*handler)(int), int flags) {
    struct sigaction action{};
    action.sa_handler = handler;
    action.sa_flags = flags;
    sigemptyset(&action.sa_mask);
    ::sigaction(number, &action, nullptr);
}

bool is_ignored(int number) {
    struct sigaction action{};
    return ::sigaction(number, nullptr, &action) == 0 && action.sa_handler == SIG_IGN;
}

class PosixTerminal final : public Terminal {
  public:
    PosixTerminal() {
        kind_ = TerminalKind::from_environment([](const char* name) { return std::getenv(name); });
        if (kind_.dumb) {
            throw std::runtime_error(tr("this terminal cannot move the cursor (see the variable TERM)"));
        }
        const bool standard = ::isatty(STDIN_FILENO) != 0 && ::isatty(STDOUT_FILENO) != 0;
        if (standard) {
            in_ = STDIN_FILENO;
            out_ = STDOUT_FILENO;
        } else {
            in_ = out_ = own_ = ::open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
        }
        if (in_ < 0 || ::tcgetattr(in_, &old_) != 0) {
            close();
            throw std::runtime_error(tr("there is no terminal"));
        }
        std::array<int, 2> ends{};
        if (::pipe(ends.data()) != 0) {
            const int error = errno;
            close();
            throw std::system_error(error, std::generic_category());
        }
        wake_read_ = ends[0];
        wake_write = ends[1];
        for (const int end : ends) {
            ::fcntl(end, F_SETFD, FD_CLOEXEC);
            ::fcntl(end, F_SETFL, O_NONBLOCK);
        }
        crash_mode = old_;
        crash_fd = out_;
        const Bytes leave = leave_sequence(kind_);
        crash_size = leave.copy(crash_text.data(), crash_text.size());
        set_raw();
        set_signal(SIGWINCH, on_signal, SA_RESTART);
        set_signal(SIGCONT, on_signal, SA_RESTART);
        set_signal(SIGPIPE, SIG_IGN, 0);
        // A file over the limit of "ulimit -f" must be an error of writing, not the end of the program
        set_signal(SIGXFSZ, SIG_IGN, 0);
        for (const int number : kStops) {
            if (!is_ignored(number)) {  // nohup
                set_signal(number, on_signal, SA_RESTART);
            }
        }
        for (const int number : kCrashes) {
            set_signal(number, on_crash, static_cast<int>(SA_RESETHAND));
        }
        PosixTerminal::write(enter_sequence(kind_));
    }
    PosixTerminal(const PosixTerminal&) = delete;
    PosixTerminal& operator=(const PosixTerminal&) = delete;

    ~PosixTerminal() override {
        PosixTerminal::write(leave_sequence(kind_));
        ::tcsetattr(in_, TCSADRAIN, &old_);
        for (const int number : kCrashes) {
            set_signal(number, SIG_DFL, 0);
        }
        set_signal(SIGWINCH, SIG_DFL, 0);
        set_signal(SIGCONT, SIG_DFL, 0);
        // A second signal must not cut the last saving short, so those that stop stay as they are
        close();
    }

    Input read(std::chrono::milliseconds timeout) override {
        Input input;
        if (!take_signals(input) && !gone_) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(in_, &set);
            FD_SET(wake_read_, &set);
            timeval time{};
            time.tv_sec = static_cast<time_t>(timeout.count() / 1000);
            time.tv_usec = static_cast<suseconds_t>(timeout.count() % 1000 * 1000);
            // select(), because poll() does not work with terminals on some versions of macOS
            const int ready = ::select(std::max(in_, wake_read_) + 1, &set, nullptr, nullptr,
                                       timeout.count() < 0 ? nullptr : &time);
            if (ready > 0 && FD_ISSET(wake_read_, &set)) {
                std::array<char, 64> bytes{};
                while (::read(wake_read_, bytes.data(), bytes.size()) > 0) {
                }
            }
            if (ready > 0 && FD_ISSET(in_, &set)) {
                std::array<char, 65536> buffer;  // NOLINT: filled by read()
                const ssize_t got = ::read(in_, buffer.data(), buffer.size());
                if (got > 0) {
                    input.data.assign(buffer.data(), static_cast<size_t>(got));
                } else if (got == 0 || (errno != EINTR && errno != EAGAIN)) {
                    gone_ = true;
                }
            }
            take_signals(input);
        }
        input.stop = input.stop || gone_;
        return input;
    }

    void write(ByteView data) override {
        while (!data.empty()) {
            const ssize_t done = ::write(out_, data.data(), data.size());
            if (done > 0) {
                data.remove_prefix(static_cast<size_t>(done));
            } else if (errno == EAGAIN) {
                fd_set set;
                FD_ZERO(&set);
                FD_SET(out_, &set);
                timeval time{.tv_sec = 1, .tv_usec = 0};
                ::select(out_ + 1, nullptr, &set, nullptr, &time);
                if (stop_by != 0) {
                    return;
                }
            } else if (errno != EINTR) {
                gone_ = true;
                return;
            }
        }
    }

    ScreenSize size() const override {
        winsize found{};
        if (::ioctl(out_, TIOCGWINSZ, &found) != 0 || found.ws_row == 0 || found.ws_col == 0) {
            return {};
        }
        return {found.ws_row, found.ws_col};
    }

    int stop_signal() const override { return stop_by; }

  private:
    bool take_signals(Input& input) {
        if (continued != 0) {
            continued = 0;
            set_raw();
            write(enter_sequence(kind_));
            input.resized = true;
        }
        if (resized != 0) {
            resized = 0;
            input.resized = true;
        }
        input.stop = stop_by != 0;
        return input.resized || input.stop;
    }

    void set_raw() {
        termios mode = old_;
        mode.c_iflag &= ~static_cast<tcflag_t>(BRKINT | ICRNL | INLCR | IGNCR | INPCK | ISTRIP | IXON);
        mode.c_oflag &= ~static_cast<tcflag_t>(OPOST);
        mode.c_cflag |= CS8;
        mode.c_lflag &= ~static_cast<tcflag_t>(ECHO | ECHONL | ICANON | IEXTEN | ISIG);
        mode.c_cc[VMIN] = 1;
        mode.c_cc[VTIME] = 0;
        ::tcsetattr(in_, TCSADRAIN, &mode);
    }

    void close() {
        for (int* fd : {&own_, &wake_read_, &wake_write}) {
            if (*fd >= 0) {
                ::close(*fd);
                *fd = -1;
            }
        }
    }

    int in_ = -1;
    int out_ = -1;
    int own_ = -1;
    int wake_read_ = -1;
    termios old_{};
    bool gone_ = false;
};

}  // namespace

std::unique_ptr<Terminal> Terminal::open() {
    return std::make_unique<PosixTerminal>();
}

}  // namespace ded
