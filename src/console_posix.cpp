#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

#include <cerrno>
#include <iostream>

#include "console.h"

namespace ded::console {
namespace {

// Switches the echo of the terminal off for a while.
class Quiet {
  public:
    explicit Quiet(int fd) : fd_(fd), active_(::tcgetattr(fd, &old_) == 0) {
        if (active_) {
            termios now = old_;
            now.c_lflag &= ~static_cast<tcflag_t>(ECHO | ISIG);  // Ctrl+C is read below as a character
            active_ = ::tcsetattr(fd, TCSAFLUSH, &now) == 0;
        }
    }
    Quiet(const Quiet&) = delete;
    Quiet& operator=(const Quiet&) = delete;
    ~Quiet() {
        if (active_) {
            ::tcsetattr(fd_, TCSAFLUSH, &old_);
        }
    }

  private:
    int fd_;
    termios old_{};
    bool active_;
};

void show(int fd, const std::string& text) {
    [[maybe_unused]] const ssize_t ignored = ::write(fd, text.data(), text.size());
}

}  // namespace

std::optional<std::string> ask_password(const std::string& question) {
    const int terminal = ::open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
    const int in = terminal >= 0 ? terminal : STDIN_FILENO;
    const int out = terminal >= 0 ? terminal : STDERR_FILENO;
    std::string line;
    bool ended = false;
    {
        const Quiet quiet(in);
        show(out, question);
        while (true) {
            char c = 0;
            const ssize_t got = ::read(in, &c, 1);
            if (got < 0 && errno == EINTR) {
                continue;
            }
            if (got <= 0 || c == '\x03') {
                ended = got <= 0 ? line.empty() : true;
                break;
            }
            if (c == '\n') {
                break;
            }
            line.push_back(c);
        }
        show(out, "\n");
    }
    if (terminal >= 0) {
        ::close(terminal);
    }
    return ended ? std::nullopt : std::optional(line);
}

void print_line(const std::string& text) {
    std::cout << text << std::endl;
}
void print_error(const std::string& text) {
    std::cerr << text << std::endl;
}

}  // namespace ded::console
