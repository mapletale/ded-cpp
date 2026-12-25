#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <array>
#include <stdexcept>
#include <vector>

#include "i18n.h"
#include "terminal.h"
#include "unicode.h"

namespace ded {
namespace {

HANDLE stop_wanted = nullptr;  // the window is being closed, or the person logs off
HANDLE stop_done = nullptr;    // the program has saved everything

// Windows ends the process when this returns, or after about five seconds.
BOOL WINAPI on_control(DWORD event) {
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT) {
        return TRUE;
    }
    ::SetEvent(stop_wanted);
    ::WaitForSingleObject(stop_done, INFINITE);
    return TRUE;
}

class WindowsTerminal final : public Terminal {
  public:
    WindowsTerminal() {
        kind_.colors = ColorDepth::full;
        sends_ctrl_backspace_ = true;
        in_ = ::CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, 0, nullptr);
        out_ = ::CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, 0, nullptr);
        if (in_ == INVALID_HANDLE_VALUE || out_ == INVALID_HANDLE_VALUE ||
            ::GetConsoleMode(in_, &old_in_) == 0 || ::GetConsoleMode(out_, &old_out_) == 0) {
            close();
            throw std::runtime_error(tr("there is no terminal"));
        }
        if (::SetConsoleMode(out_, ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT |
                                       ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN) ==
                0 ||
            // The keys come as from any other terminal. Without ENABLE_PROCESSED_INPUT Ctrl+C is a key
            ::SetConsoleMode(
                in_, ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS) == 0) {
            restore();
            close();
            throw std::runtime_error(tr("this console is too old: ded needs Windows 10 or later"));
        }
        stop_wanted = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        stop_done = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ::SetConsoleCtrlHandler(on_control, TRUE);
        last_size_ = WindowsTerminal::size();
        WindowsTerminal::write(enter_sequence(kind_));
    }
    WindowsTerminal(const WindowsTerminal&) = delete;
    WindowsTerminal& operator=(const WindowsTerminal&) = delete;

    ~WindowsTerminal() override {
        WindowsTerminal::write(leave_sequence(kind_));
        restore();
        close();
        ::SetEvent(stop_done);
    }

    Input read(std::chrono::milliseconds timeout) override {
        Input input;
        const std::array handles{stop_wanted, in_};
        // The size is looked at from time to time, because not every change is reported
        const DWORD wait = timeout.count() < 0 ? 1000 : static_cast<DWORD>(timeout.count());
        do {
            const DWORD ready =
                ::WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE, wait);
            if (ready == WAIT_OBJECT_0) {
                input.stop = true;
            } else if (ready == WAIT_OBJECT_0 + 1) {
                take(input);
            } else if (ready == WAIT_FAILED) {
                input.stop = true;
            }
            const ScreenSize now = size();
            input.resized = now != last_size_;
            last_size_ = now;
        } while (timeout.count() < 0 && !input.stop && !input.resized && input.data.empty());
        return input;
    }

    void write(ByteView data) override {
        // As characters, so that the code page of the console does not matter
        const int size =
            ::MultiByteToWideChar(CP_UTF8, 0, data.data(), static_cast<int>(data.size()), nullptr, 0);
        std::wstring wide(static_cast<size_t>(size), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, data.data(), static_cast<int>(data.size()), wide.data(), size);
        constexpr size_t kPart = 8192;
        for (size_t at = 0; at < wide.size();) {
            size_t count = std::min(kPart, wide.size() - at);
            if (at + count < wide.size() && IS_HIGH_SURROGATE(wide[at + count - 1])) {
                --count;
            }
            DWORD done = 0;
            if (::WriteConsoleW(out_, wide.data() + at, static_cast<DWORD>(count), &done, nullptr) == 0 ||
                done == 0) {
                return;
            }
            at += done;
        }
    }

    ScreenSize size() const override {
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if (::GetConsoleScreenBufferInfo(out_, &info) == 0) {
            return {};
        }
        return {info.srWindow.Bottom - info.srWindow.Top + 1, info.srWindow.Right - info.srWindow.Left + 1};
    }

  private:
    void take(Input& input) {
        std::array<INPUT_RECORD, 1024> records{};
        DWORD count = 0;
        if (::ReadConsoleInputW(in_, records.data(), static_cast<DWORD>(records.size()), &count) == 0) {
            input.stop = true;
            return;
        }
        for (DWORD i = 0; i < count; ++i) {
            if (records[i].EventType != KEY_EVENT) {
                continue;
            }
            const KEY_EVENT_RECORD& key = records[i].Event.KeyEvent;
            const wchar_t ch = key.uChar.UnicodeChar;
            // A character typed as Alt and digits comes when Alt is released
            const bool alt_code = key.bKeyDown == 0 && key.wVirtualKeyCode == VK_MENU && ch != 0;
            if (key.bKeyDown == 0 && !alt_code) {
                continue;
            }
            const bool ctrl_space = ch == 0 && key.wVirtualKeyCode == VK_SPACE;
            if (ch != 0 || ctrl_space) {
                for (int repeat = 0; repeat < std::max<int>(key.wRepeatCount, 1); ++repeat) {
                    add(input.data, ch);
                }
            }
        }
    }

    void add(Bytes& out, wchar_t unit) {
        if (IS_HIGH_SURROGATE(unit)) {
            high_ = unit;
        } else if (IS_LOW_SURROGATE(unit)) {
            if (high_ != 0) {
                unicode::append_utf8(out, 0x10000 + ((static_cast<char32_t>(high_) - 0xD800) << 10U) +
                                              (static_cast<char32_t>(unit) - 0xDC00));
            }
            high_ = 0;
        } else {
            unicode::append_utf8(out, unit);
            high_ = 0;
        }
    }

    void restore() {
        ::SetConsoleMode(in_, old_in_);
        ::SetConsoleMode(out_, old_out_);
    }

    void close() {
        for (HANDLE handle : {in_, out_}) {
            if (handle != INVALID_HANDLE_VALUE) {
                ::CloseHandle(handle);
            }
        }
    }

    HANDLE in_ = INVALID_HANDLE_VALUE;
    HANDLE out_ = INVALID_HANDLE_VALUE;
    DWORD old_in_ = 0;
    DWORD old_out_ = 0;
    ScreenSize last_size_;
    wchar_t high_ = 0;
};

}  // namespace

std::unique_ptr<Terminal> Terminal::open() {
    return std::make_unique<WindowsTerminal>();
}

}  // namespace ded
