#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <iostream>

#include "console.h"

namespace ded::console {
namespace {

std::wstring to_wide(const std::string& text) {
    const int size =
        ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

std::string to_utf8(const std::wstring& text) {
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                           nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr,
                          nullptr);
    return out;
}

// To the console as characters, whatever its code page is; to a file or a pipe as UTF-8.
void print(DWORD which, const std::string& text) {
    HANDLE handle = ::GetStdHandle(which);
    DWORD mode = 0;
    DWORD done = 0;
    if (::GetConsoleMode(handle, &mode) != 0) {
        const std::wstring wide = to_wide(text);
        ::WriteConsoleW(handle, wide.data(), static_cast<DWORD>(wide.size()), &done, nullptr);
    } else {
        ::WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &done, nullptr);
    }
}

}  // namespace

std::optional<std::string> ask_password(const std::string& question) {
    HANDLE in = ::GetStdHandle(STD_INPUT_HANDLE);
    DWORD old = 0;
    if (::GetConsoleMode(in, &old) == 0) {
        print(STD_ERROR_HANDLE, question);
        std::string line;
        const bool read = static_cast<bool>(std::getline(std::cin, line));
        print(STD_ERROR_HANDLE, "\n");
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return read ? std::optional(line) : std::nullopt;
    }
    print(STD_ERROR_HANDLE, question);
    ::SetConsoleMode(in, ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
    std::wstring line;
    bool read = true;
    while (line.empty() || line.back() != L'\n') {
        wchar_t part[256];
        DWORD got = 0;
        if (::ReadConsoleW(in, part, 256, &got, nullptr) == 0 || got == 0) {
            read = false;
            break;
        }
        line.append(part, got);
    }
    ::SetConsoleMode(in, old);
    print(STD_ERROR_HANDLE, "\n");
    while (!line.empty() && (line.back() == L'\n' || line.back() == L'\r')) {
        line.pop_back();
    }
    return read ? std::optional(to_utf8(line)) : std::nullopt;
}

void print_line(const std::string& text) {
    print(STD_OUTPUT_HANDLE, text + "\n");
}
void print_error(const std::string& text) {
    print(STD_ERROR_HANDLE, text + "\n");
}

}  // namespace ded::console
