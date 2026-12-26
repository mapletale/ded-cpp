// The calls to the system for Windows.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// must come after windows.h
#include <aclapi.h>

#include <algorithm>
#include <random>
#include <string>
#include <utility>

#include "file_system.h"

namespace ded::files::sys {
namespace {

constexpr DWORD kLargestWrite = 1U << 30U;
constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

std::error_code last_error() {
    return {static_cast<int>(::GetLastError()), std::system_category()};
}
[[noreturn]] void fail_now(const char* call) {
    fail(last_error(), call);
}

HANDLE to_handle(intptr_t handle) {
    return reinterpret_cast<HANDLE>(handle);  // NOLINT: this is what a handle is
}

// Virus scanners and search indexes hold a new file open for a moment.
bool is_busy(DWORD code) {
    return code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION;
}

template <typename Call>
bool retry(Call call) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (call()) {
            return true;
        }
        const DWORD code = ::GetLastError();
        if (!is_busy(code)) {
            return false;
        }
        ::Sleep(20);
        ::SetLastError(code);
    }
    return false;
}

Info to_info(const BY_HANDLE_FILE_INFORMATION& data) {
    Info out;
    out.regular = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
    out.links = data.nNumberOfLinks;
    out.stamp.modified = static_cast<int64_t>((uint64_t{data.ftLastWriteTime.dwHighDateTime} << 32U) |
                                              data.ftLastWriteTime.dwLowDateTime);
    out.stamp.size = (uint64_t{data.nFileSizeHigh} << 32U) | data.nFileSizeLow;
    out.mode = data.dwFileAttributes;
    return out;
}

File open_file(const path& name, DWORD access) {
    step("open");
    HANDLE handle = INVALID_HANDLE_VALUE;
    if (!retry([&] {
            handle = ::CreateFileW(name.c_str(), access, kShareAll, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
            return handle != INVALID_HANDLE_VALUE;
        })) {
        fail_now("open");
    }
    File file(reinterpret_cast<intptr_t>(handle));
    done("open");
    return file;
}

void copy_access_list(const path& from, const path& to) {
    PACL list = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (::GetNamedSecurityInfoW(from.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                &list, nullptr, &descriptor) != ERROR_SUCCESS) {
        return;
    }
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (::GetSecurityDescriptorControl(descriptor, &control, &revision) != 0) {
        const DWORD inherit = (control & SE_DACL_PROTECTED) != 0 ? PROTECTED_DACL_SECURITY_INFORMATION
                                                                 : UNPROTECTED_DACL_SECURITY_INFORMATION;
        std::wstring name = to.native();
        ::SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | inherit, nullptr,
                                nullptr, list, nullptr);
    }
    ::LocalFree(descriptor);
}

}  // namespace

File::File(File&& other) noexcept : handle_(std::exchange(other.handle_, -1)) {}

File::~File() {
    if (handle_ != -1) {
        ::CloseHandle(to_handle(handle_));
    }
}

Info File::info() const {
    BY_HANDLE_FILE_INFORMATION data{};
    step("fstat");
    if (::GetFileInformationByHandle(to_handle(handle_), &data) == 0) {
        fail_now("fstat");
    }
    done("fstat");
    return to_info(data);
}

Bytes File::read_all() const {
    step("read");
    Bytes out;
    size_t room = static_cast<size_t>(info().stamp.size) + 1;
    size_t used = 0;
    while (true) {
        out.resize(used + room);
        DWORD got = 0;
        const auto ask = static_cast<DWORD>(std::min<size_t>(room, kLargestWrite));
        if (::ReadFile(to_handle(handle_), out.data() + used, ask, &got, nullptr) == 0) {
            fail_now("read");
        }
        if (got == 0) {
            break;
        }
        used += got;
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
        DWORD written = 0;
        if (::WriteFile(to_handle(handle_), data.data(), static_cast<DWORD>(std::min(data.size(), half)),
                        &written, nullptr) == 0) {
            fail_now("write");
        }
        if (written == 0) {
            fail(std::make_error_code(std::errc::io_error), "write");
        }
        data.remove_prefix(written);
        done("write");
    }
}

void File::truncate(uint64_t size) const {
    step("truncate");
    FILE_END_OF_FILE_INFO end{};
    end.EndOfFile.QuadPart = static_cast<LONGLONG>(size);
    if (::SetFileInformationByHandle(to_handle(handle_), FileEndOfFileInfo, &end, sizeof end) == 0) {
        fail_now("truncate");
    }
    done("truncate");
}

void File::sync() const {
    try {
        step("sync");
        if (::FlushFileBuffers(to_handle(handle_)) == 0) {
            fail_now("sync");
        }
    } catch (const std::system_error& error) {
        // Some disks (network ones, usually) do not know this command
        const int code = error.code().value();
        const bool unknown = error.code().category() == std::system_category()
                                 ? code == ERROR_INVALID_FUNCTION || code == ERROR_NOT_SUPPORTED
                                 : error.code() == std::errc::invalid_argument;
        if (!unknown) {
            throw;
        }
    }
    done("sync");
}

void File::close() {
    step("close");
    if (::CloseHandle(to_handle(std::exchange(handle_, -1))) == 0) {
        fail_now("close");
    }
    done("close");
}

std::optional<Info> info(const path& name) {
    step("stat");
    // Opening a folder needs the backup flag
    HANDLE handle = ::CreateFileW(name.c_str(), FILE_READ_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = ::GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) {
            return std::nullopt;
        }
        fail_now("stat");
    }
    const File file(reinterpret_cast<intptr_t>(handle));
    Info out = file.info();
    // Consoles, pipes and other devices are not files
    out.regular = out.regular && ::GetFileType(handle) == FILE_TYPE_DISK;
    done("stat");
    return out;
}

File open_to_read(const path& name) {
    return open_file(name, GENERIC_READ);
}
File open_to_change(const path& name) {
    return open_file(name, GENERIC_READ | GENERIC_WRITE);
}

namespace {

std::wstring random_letters() {
    static constexpr wchar_t kLetters[] = L"abcdefghijklmnopqrstuvwxyz0123456789";
    static std::random_device random;
    std::wstring out;
    for (int i = 0; i < 8; ++i) {
        out += kLetters[random() % 36U];
    }
    return out;
}

}  // namespace

// The temporary folder of the user is closed to others.
path create_temporary_folder(const path& folder) {
    path name = folder / (L"ded-" + random_letters());
    if (::CreateDirectoryW(name.c_str(), nullptr) == 0) {
        fail_now("create");
    }
    return name;
}

std::pair<File, path> create_temporary(const path& folder) {
    step("create");
    for (int attempt = 0; attempt < 100; ++attempt) {
        const path full = folder / (L".ded-" + random_letters());
        HANDLE handle = ::CreateFileW(full.c_str(), GENERIC_READ | GENERIC_WRITE, kShareAll, nullptr,
                                      CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            File file(reinterpret_cast<intptr_t>(handle));
            done("create");
            return {std::move(file), full};
        }
        if (::GetLastError() != ERROR_FILE_EXISTS) {
            fail_now("create");
        }
    }
    fail_now("create");
}

// Files get their access list from the folder; there are no POSIX permissions.
void set_mode(const path& /*name*/, unsigned /*mode*/) {}
unsigned mode_of_new_files() {
    return 0;
}

bool set_read_only(const path& name, bool wanted) noexcept {
    const DWORD old = ::GetFileAttributesW(name.c_str());
    if (old == INVALID_FILE_ATTRIBUTES || (old & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
        ((old & FILE_ATTRIBUTE_READONLY) != 0) == wanted) {
        return false;
    }
    const DWORD now = old ^ FILE_ATTRIBUTE_READONLY;
    return ::SetFileAttributesW(name.c_str(), now != 0 ? now : FILE_ATTRIBUTE_NORMAL) != 0;
}

void copy_attributes(const path& from, const path& to) {
    copy_access_list(from, to);
    const DWORD old = ::GetFileAttributesW(from.c_str());
    constexpr DWORD kKept =
        FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED;
    if (old != INVALID_FILE_ATTRIBUTES && (old & kKept) != 0) {
        ::SetFileAttributesW(to.c_str(), (old & kKept) | FILE_ATTRIBUTE_ARCHIVE);
    }
}

void rename(const path& from, const path& to) {
    step("rename");
    if (!retry([&] {
            return ::MoveFileExW(from.c_str(), to.c_str(),
                                 MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        })) {
        fail_now("rename");
    }
    done("rename");
}

void remove(const path& name) noexcept {
    try {
        step("remove");
        retry([&] { return ::DeleteFileW(name.c_str()) != 0; });
        done("remove");
    } catch (const std::exception&) {  // it is only a leftover
    }
}

// The rename above has waited for the disk already.
void sync_folder(const path& /*folder*/) noexcept {}

bool is_replace_refused(const std::error_code& error) {
    if (error.category() != std::system_category()) {
        return error == std::errc::permission_denied || error == std::errc::operation_not_permitted ||
               error == std::errc::read_only_file_system || error == std::errc::device_or_resource_busy;
    }
    switch (error.value()) {
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_WRITE_PROTECT:
        case ERROR_NOT_SAME_DEVICE:
        case ERROR_USER_MAPPED_FILE:
            return true;
        default:
            return false;
    }
}

}  // namespace ded::files::sys
