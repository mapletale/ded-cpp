#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <array>
#include <string>
#include <thread>

#include "child_process.h"

namespace ded::process {
namespace {

using std::filesystem::path;

class Handle {
  public:
    explicit Handle(HANDLE handle = nullptr) : handle_(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { close(); }
    HANDLE get() const { return handle_; }
    HANDLE* place() { return &handle_; }
    void close() {
        if (handle_ != nullptr) {
            ::CloseHandle(handle_);
            handle_ = nullptr;
        }
    }

  private:
    HANDLE handle_;
};

// One argument, the way that C programs take the command line apart
std::wstring quoted(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return argument;
    }
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        out.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += ch;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

// A pipe or "nowhere"; the program inherits its end.
bool open_stream(bool wanted, bool we_write, Handle& ours, Handle& theirs) {
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    if (!wanted) {
        *theirs.place() =
            ::CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          &inherited, OPEN_EXISTING, 0, nullptr);
        if (theirs.get() == INVALID_HANDLE_VALUE) {
            *theirs.place() = nullptr;
        }
        return theirs.get() != nullptr;
    }
    return ::CreatePipe((we_write ? theirs : ours).place(), (we_write ? ours : theirs).place(), &inherited,
                        0) != 0 &&
           ::SetHandleInformation(ours.get(), HANDLE_FLAG_INHERIT, 0) != 0;
}

void read_all(HANDLE from, Bytes& out) {
    std::array<char, 65536> buffer{};
    DWORD got = 0;
    while (::ReadFile(from, buffer.data(), static_cast<DWORD>(buffer.size()), &got, nullptr) != 0 &&
           got > 0) {
        out.append(buffer.data(), got);
    }
}

void write_all(Handle& to, ByteView data) {
    DWORD done = 0;
    while (!data.empty() &&
           ::WriteFile(to.get(), data.data(), static_cast<DWORD>(std::min<size_t>(data.size(), 65536)), &done,
                       nullptr) != 0) {
        data.remove_prefix(done);
    }
    to.close();
}

}  // namespace

std::optional<path> find(const std::string& name) {
    std::wstring found(MAX_PATH, L'\0');
    while (true) {
        const DWORD length = ::SearchPathW(nullptr, path(name).c_str(), L".exe",
                                           static_cast<DWORD>(found.size()), found.data(), nullptr);
        if (length == 0) {
            return std::nullopt;
        }
        const bool fits = length < found.size();
        found.resize(length);
        if (fits) {
            return path(found);
        }
    }
}

std::optional<Result> run(const std::vector<path>& command, const Options& options) {
    std::array<Handle, 3> ours;
    std::array<Handle, 3> theirs;
    if (!open_stream(!options.input.empty(), true, ours[0], theirs[0]) ||
        !open_stream(options.keep_output, false, ours[1], theirs[1]) ||
        !open_stream(options.keep_errors, false, ours[2], theirs[2])) {
        return std::nullopt;
    }
    // A job ends with everything that the program has started
    const Handle job(::CreateJobObjectW(nullptr, nullptr));
    std::wstring line;
    for (const path& argument : command) {
        line += (line.empty() ? L"" : L" ") + quoted(argument.native());
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = theirs[0].get();
    startup.hStdOutput = theirs[1].get();
    startup.hStdError = theirs[2].get();
    PROCESS_INFORMATION started{};
    if (::CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                         nullptr, nullptr, &startup, &started) == 0) {
        return std::nullopt;
    }
    const Handle process(started.hProcess);
    const Handle thread(started.hThread);
    if (job.get() != nullptr) {
        ::AssignProcessToJobObject(job.get(), process.get());
    }
    ::ResumeThread(thread.get());
    for (Handle& handle : theirs) {
        handle.close();
    }
    Result result;
    std::array<std::jthread, 3> transfers;
    if (ours[0].get() != nullptr) {
        transfers[0] = std::jthread([&] { write_all(ours[0], options.input); });
    }
    if (ours[1].get() != nullptr) {
        transfers[1] = std::jthread([&] { read_all(ours[1].get(), result.output); });
    }
    if (ours[2].get() != nullptr) {
        transfers[2] = std::jthread([&] { read_all(ours[2].get(), result.errors); });
    }
    const bool finished =
        ::WaitForSingleObject(process.get(), static_cast<DWORD>(options.patience.count())) == WAIT_OBJECT_0;
    DWORD code = 0;
    ::GetExitCodeProcess(process.get(), &code);
    if (!finished) {
        ::TerminateProcess(process.get(), 1);
    }
    // The pipes close when all programs that have them are gone, and the threads end
    if (job.get() != nullptr) {
        ::TerminateJobObject(job.get(), 1);
    }
    for (std::jthread& transfer : transfers) {
        if (transfer.joinable()) {
            transfer.join();
        }
    }
    if (!finished) {
        return std::nullopt;
    }
    result.exit_code = static_cast<int>(code);
    return result;
}

}  // namespace ded::process
