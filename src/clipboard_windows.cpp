#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstring>
#include <cwchar>

#include "clipboard.h"

namespace ded::clipboard {
namespace {

// Another program may have the clipboard open for a moment.
class Clipboard {
  public:
    Clipboard() {
        for (int i = 0; i < 5 && !open_; ++i) {
            open_ = ::OpenClipboard(nullptr) != 0;
            if (!open_) {
                ::Sleep(20);
            }
        }
    }
    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;
    ~Clipboard() {
        if (open_) {
            ::CloseClipboard();
        }
    }
    bool is_open() const { return open_; }

  private:
    bool open_ = false;
};

std::wstring to_wide(TextView text) {
    std::wstring out;
    char32_t before = 0;
    for (const char32_t ch : text) {
        if (ch == U'\n' && before != U'\r') {
            out += L'\r';
        }
        if (ch >= 0x10000) {
            out += static_cast<wchar_t>(0xD800 + ((ch - 0x10000) >> 10U));
            out += static_cast<wchar_t>(0xDC00 + ((ch - 0x10000) & 0x3FFU));
        } else {
            out += static_cast<wchar_t>(ch);
        }
        before = ch;
    }
    return out;
}

Text from_wide(std::wstring_view wide) {
    Text out;
    for (size_t i = 0; i < wide.size(); ++i) {
        const char32_t ch = wide[i];
        if (ch == U'\r' && i + 1 < wide.size() && wide[i + 1] == L'\n') {
            continue;
        }
        if (IS_HIGH_SURROGATE(wide[i]) && i + 1 < wide.size() && IS_LOW_SURROGATE(wide[i + 1])) {
            out += 0x10000 + ((ch - 0xD800) << 10U) + (static_cast<char32_t>(wide[++i]) - 0xDC00);
        } else {
            out += ch;
        }
    }
    return out;
}

}  // namespace

bool copy(TextView text) {
    const std::wstring wide = to_wide(text);
    const size_t size = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE, size);
    if (memory == nullptr) {
        return false;
    }
    void* place = ::GlobalLock(memory);
    if (place != nullptr) {
        std::memcpy(place, wide.c_str(), size);
        ::GlobalUnlock(memory);
        const Clipboard clipboard;
        // The old content is dropped only when there is something to put in its place
        if (clipboard.is_open() && ::EmptyClipboard() != 0 &&
            ::SetClipboardData(CF_UNICODETEXT, memory) != nullptr) {
            return true;  // the memory belongs to Windows now
        }
    }
    ::GlobalFree(memory);
    return false;
}

std::optional<Text> paste() {
    if (::IsClipboardFormatAvailable(CF_UNICODETEXT) == 0) {
        return std::nullopt;
    }
    const Clipboard clipboard;
    HANDLE memory = clipboard.is_open() ? ::GetClipboardData(CF_UNICODETEXT) : nullptr;
    const auto* text = memory != nullptr ? static_cast<const wchar_t*>(::GlobalLock(memory)) : nullptr;
    if (text == nullptr) {
        return std::nullopt;
    }
    // The end is marked by a zero, but not every program takes care to write it
    const size_t size = ::GlobalSize(memory) / sizeof(wchar_t);
    Text out = from_wide({text, ::wcsnlen(text, size)});
    ::GlobalUnlock(memory);
    return out;
}

}  // namespace ded::clipboard
