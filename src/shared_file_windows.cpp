#include <windows.h>

#include <system_error>

#include "shared_file.h"

namespace ded::files {
namespace {

[[noreturn]] void fail() {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category());
}

HANDLE open(const std::filesystem::path& name, DWORD access, bool create) {
    return CreateFileW(name.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                       create ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

struct Owner {
    explicit Owner(HANDLE opened) : handle(opened) {}
    Owner(const Owner&) = delete;
    Owner& operator=(const Owner&) = delete;
    ~Owner() { CloseHandle(handle); }
    HANDLE handle;
};

}  // namespace

FileLock::Result FileLock::take(const std::filesystem::path& name, bool create,
                                std::optional<FileLock>& lock) {
    const HANDLE handle = open(name, GENERIC_READ | GENERIC_WRITE, create);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Result::missing
                                                                              : Result::unknown;
    }
    FileLock opened(reinterpret_cast<intptr_t>(handle));
    // The first byte, as msvcrt.locking() in the original ded
    OVERLAPPED start{};
    if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &start)) {
        const DWORD error = GetLastError();
        if (error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING) {
            return Result::busy;
        }
    }
    lock = std::move(opened);
    return Result::locked;
}

FileLock::~FileLock() {
    if (handle_ != -1) {
        CloseHandle(reinterpret_cast<HANDLE>(handle_));
    }
}

void append_line(const std::filesystem::path& name, ByteView line) {
    const Owner file(open(name, FILE_GENERIC_READ | FILE_APPEND_DATA, true));
    if (file.handle == INVALID_HANDLE_VALUE) {
        fail();
    }
    Bytes data(line);
    data += '\n';
    LARGE_INTEGER back{};
    back.QuadPart = -1;
    char last = '\n';
    DWORD count = 0;
    if (SetFilePointerEx(file.handle, back, nullptr, FILE_END) &&
        ReadFile(file.handle, &last, 1, &count, nullptr) && count == 1 && last != '\n') {
        data.insert(0, 1, '\n');
    }
    if (!WriteFile(file.handle, data.data(), static_cast<DWORD>(data.size()), &count, nullptr)) {
        fail();
    }
}

// The folders of a user are private already.
void create_private_folder(const std::filesystem::path& name) {
    std::filesystem::create_directories(name);
}

}  // namespace ded::files
