#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>

#include "shared_file.h"

namespace ded::files {
namespace {

[[noreturn]] void fail() {
    throw std::system_error(errno, std::generic_category());
}

struct Descriptor {
    explicit Descriptor(int number) : fd(number) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { ::close(fd); }
    int fd;
};

}  // namespace

FileLock::Result FileLock::take(const std::filesystem::path& name, bool create,
                                std::optional<FileLock>& lock) {
    const int fd = ::open(name.c_str(), O_RDWR | O_CLOEXEC | (create ? O_CREAT : 0), 0600);
    if (fd < 0) {
        return errno == ENOENT ? Result::missing : Result::unknown;
    }
    FileLock opened(fd);
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0 && (errno == EWOULDBLOCK || errno == EAGAIN || errno == EACCES)) {
        return Result::busy;
    }
    lock = std::move(opened);
    return Result::locked;
}

FileLock::~FileLock() {
    if (handle_ >= 0) {
        ::close(static_cast<int>(handle_));
    }
}

void append_line(const std::filesystem::path& name, ByteView line) {
    const Descriptor file(::open(name.c_str(), O_RDWR | O_CREAT | O_APPEND | O_CLOEXEC, 0600));
    if (file.fd < 0) {
        fail();
    }
    Bytes data(line);
    data += '\n';
    const off_t size = ::lseek(file.fd, 0, SEEK_END);
    char last = '\n';
    if (size > 0 && ::pread(file.fd, &last, 1, size - 1) == 1 && last != '\n') {
        data.insert(0, 1, '\n');
    }
    if (::write(file.fd, data.data(), data.size()) != static_cast<ssize_t>(data.size())) {
        fail();
    }
}

void create_private_folder(const std::filesystem::path& name) {
    if (!std::filesystem::is_directory(name)) {
        if (name.has_parent_path()) {
            std::filesystem::create_directories(name.parent_path());
        }
        if (::mkdir(name.c_str(), 0700) != 0 && errno != EEXIST) {
            fail();
        }
    }
}

}  // namespace ded::files
