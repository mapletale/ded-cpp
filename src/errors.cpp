#include "errors.h"

#ifdef _WIN32
#include <windows.h>

#include <array>

#include "paths.h"
#include "unicode.h"
#endif

namespace ded {

std::string error_text(const std::error_code& error) {
#ifdef _WIN32
    if (error.category() == std::system_category()) {
        std::array<wchar_t, 1024> text{};
        DWORD size = ::FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                      static_cast<DWORD>(error.value()), 0, text.data(),
                                      static_cast<DWORD>(text.size()), nullptr);
        while (size > 0 && (text[size - 1] == L'\n' || text[size - 1] == L'\r' || text[size - 1] == L' ')) {
            --size;
        }
        if (size > 0) {
            return unicode::to_utf8(paths::to_text(std::wstring(text.data(), size)));
        }
    }
#endif
    return error.message();
}

std::string error_text(const std::exception& error) {
    const auto* system = dynamic_cast<const std::system_error*>(&error);
    return system != nullptr ? error_text(system->code()) : error.what();
}

}  // namespace ded
