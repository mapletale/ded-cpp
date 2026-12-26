// The calls to the system for Linux and macOS.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <copyfile.h>
#elif defined(__linux__)
#include <sys/xattr.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <string>
#include <utility>

#include "file_system.h"

namespace ded::files::sys {
namespace {

constexpr size_t kLargestWrite = size_t{1} << 30U;  // macOS refuses 2 GB and more

[[noreturn]] void fail_now(const char* call) {
    fail({errno, std::generic_category()}, call);
}

// Repeat a call that was interrupted by a signal.
template <typename Call>
auto retry(Call call) {
    auto result = call();
    while (result == -1 && errno == EINTR) {
        result = call();
    }
    return result;
}

Info to_info(const struct stat& st) {
#if defined(__APPLE__)
    const timespec& time = st.st_mtimespec;
#else
    const timespec& time = st.st_mtim;
#endif
    Info out;
    out.regular = S_ISREG(st.st_mode);
    out.links = static_cast<uint64_t>(st.st_nlink);
    out.stamp.modified = static_cast<int64_t>(time.tv_sec) * 1'000'000'000 + time.tv_nsec;
    out.stamp.size = static_cast<uint64_t>(st.st_size);
    out.mode = st.st_mode & 07777U;
    out.owner = st.st_uid;
    out.group = st.st_gid;
    return out;
}

int descriptor(intptr_t handle) {
    return static_cast<int>(handle);
}

File open_file(const path& name, int flags) {
    step("open");
    const int fd = retry([&] { return ::open(name.c_str(), flags | O_CLOEXEC); });
    if (fd < 0) {
        fail_now("open");
    }
    File file(fd);
    done("open");
    return file;
}

}  // namespace

File::File(File&& other) noexcept : handle_(std::exchange(other.handle_, -1)) {}

File::~File() {
    if (handle_ >= 0) {
        ::close(descriptor(handle_));
    }
}

Info File::info() const {
    struct stat st{};
    step("fstat");
    if (::fstat(descriptor(handle_), &st) != 0) {
        fail_now("fstat");
    }
    done("fstat");
    return to_info(st);
}

Bytes File::read_all() const {
    step("read");
    Bytes out;
    // The size is only a hint: files in /proc say 0, and a log may grow while it is read
    size_t room = static_cast<size_t>(info().stamp.size) + 1;
    size_t used = 0;
    while (true) {
        out.resize(used + room);
        const ssize_t got = retry(
            [&] { return ::read(descriptor(handle_), out.data() + used, std::min(room, kLargestWrite)); });
        if (got < 0) {
            fail_now("read");
        }
        if (got == 0) {
            break;
        }
        used += static_cast<size_t>(got);
        room = std::max<size_t>(out.size() - used, 65536);
    }
    out.resize(used);
    done("read");
    return out;
}

void File::write_all(ByteView data) const {
    const size_t half = is_tested() ? data.size() / 2 + 1 : kLargestWrite;
    while (!data.empty()) {
        step("write");
        const ssize_t written =
            retry([&] { return ::write(descriptor(handle_), data.data(), std::min(data.size(), half)); });
        if (written < 0) {
            fail_now("write");
        }
        if (written == 0) {
            fail(std::make_error_code(std::errc::io_error), "write");
        }
        data.remove_prefix(static_cast<size_t>(written));
        done("write");
    }
}

void File::truncate(uint64_t size) const {
    step("truncate");
    if (retry([&] { return ::ftruncate(descriptor(handle_), static_cast<off_t>(size)); }) != 0) {
        fail_now("truncate");
    }
    done("truncate");
}

void File::sync() const {
    // Some disks (network ones, usually) do not know the command that waits for the data
    const auto unknown = [](int code) {
        return code == EINVAL || code == ENOSYS || code == ENOTSUP || code == EOPNOTSUPP;
    };
    try {
        step("sync");
        if (retry([&] { return ::fsync(descriptor(handle_)); }) != 0) {
            fail_now("sync");
        }
    } catch (const std::system_error& error) {
        if (!unknown(error.code().value())) {
            throw;
        }
    }
#if defined(F_FULLFSYNC)
    // macOS: fsync alone leaves the data in the memory of the drive
    ::fcntl(descriptor(handle_), F_FULLFSYNC);
#endif
    done("sync");
}

void File::close() {
    step("close");
    // After an error the descriptor is gone too, and it must not be closed twice
    if (::close(descriptor(std::exchange(handle_, -1))) != 0 && errno != EINTR) {
        fail_now("close");
    }
    done("close");
}

std::optional<Info> info(const path& name) {
    struct stat st{};
    step("stat");
    if (::stat(name.c_str(), &st) != 0) {
        if (errno == ENOENT || errno == ENOTDIR) {
            return std::nullopt;
        }
        fail_now("stat");
    }
    done("stat");
    return to_info(st);
}

File open_to_read(const path& name) {
    return open_file(name, O_RDONLY);
}
File open_to_change(const path& name) {
    return open_file(name, O_RDWR);
}

std::pair<File, path> create_temporary(const path& folder) {
    std::string name = (folder / ".ded-XXXXXX").native();
    step("create");
    const int fd = ::mkstemp(name.data());
    if (fd < 0) {
        fail_now("create");
    }
    File file(fd);
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    done("create");
    return {std::move(file), path(name)};
}

path create_temporary_folder(const path& folder) {
    std::string name = (folder / "ded-XXXXXX").native();
    if (::mkdtemp(name.data()) == nullptr) {
        fail_now("create");
    }
    return name;
}

void set_mode(const path& name, unsigned mode) {
    try {
        step("chmod");
    } catch (const std::system_error&) {
        return;
    }
    // Fails on a disk without permissions (FAT, some network ones)
    if (::chmod(name.c_str(), static_cast<mode_t>(mode)) == 0) {
        done("chmod");
    }
}

bool set_read_only(const path& /*name*/, bool /*wanted*/) noexcept {
    return false;
}

void copy_attributes(const path& from, const path& to) {
    struct stat old{};
    struct stat now{};
    if (::stat(from.c_str(), &old) != 0 || ::stat(to.c_str(), &now) != 0) {
        return;
    }
#if defined(__APPLE__)
    ::copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_ACL | COPYFILE_XATTR);
#elif defined(__linux__)
    // Access lists are among the extended attributes
    const ssize_t length = ::listxattr(from.c_str(), nullptr, 0);
    if (length > 0) {
        std::string names(static_cast<size_t>(length), '\0');
        const ssize_t got = ::listxattr(from.c_str(), names.data(), names.size());
        names.resize(got > 0 ? static_cast<size_t>(got) : 0);
        for (size_t pos = 0; pos < names.size();) {
            const std::string name = names.c_str() + pos;
            pos += name.size() + 1;
            const ssize_t size = ::getxattr(from.c_str(), name.c_str(), nullptr, 0);
            if (size < 0) {
                continue;
            }
            std::string value(static_cast<size_t>(size), '\0');
            const ssize_t read = ::getxattr(from.c_str(), name.c_str(), value.data(), value.size());
            if (read >= 0) {
                ::setxattr(to.c_str(), name.c_str(), value.data(), static_cast<size_t>(read), 0);
            }
        }
    }
#endif
    // So that "sudo ded file" does not take the file over. The caller sets the mode afterwards:
    // changing the owner clears a part of it.
    if (old.st_uid != now.st_uid || old.st_gid != now.st_gid) {
        [[maybe_unused]] const int ignored = ::chown(to.c_str(), old.st_uid, old.st_gid);
    }
}

unsigned mode_of_new_files() {
    const mode_t mask = ::umask(0);
    ::umask(mask);
    return 0666U & ~static_cast<unsigned>(mask);
}

void rename(const path& from, const path& to) {
    step("rename");
    if (::rename(from.c_str(), to.c_str()) != 0) {
        fail_now("rename");
    }
    done("rename");
}

void remove(const path& name) noexcept {
    try {
        step("remove");
        ::unlink(name.c_str());
        done("remove");
    } catch (const std::exception&) {  // it is only a leftover
    }
}

void sync_folder(const path& folder) noexcept {
    try {
        step("sync folder");
        const int fd = retry([&] { return ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); });
        if (fd >= 0) {
            ::fsync(fd);
            ::close(fd);
        }
        done("sync folder");
    } catch (const std::exception&) {  // the file is in place already
    }
}

bool is_replace_refused(const std::error_code& error) {
    switch (error.value()) {
        case EACCES:
        case EPERM:
        case EBUSY:
        case EXDEV:
        case EROFS:
            return true;
        default:
            return false;
    }
}

}  // namespace ded::files::sys
