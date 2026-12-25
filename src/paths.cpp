#include "paths.h"

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

#include "unicode.h"

namespace ded::paths {
namespace {

path without_last_slash(const path& name) {
    return name.has_filename() || !name.has_relative_path() ? name : name.parent_path();
}

// Windows ends the program if strftime() gets something else.
bool is_time_format(std::string_view format) {
#ifdef _WIN32
    constexpr std::string_view kFlags = "#";
#else
    constexpr std::string_view kFlags = "-_0^#";
#endif
    for (size_t at = format.find('%'); at != std::string_view::npos; at = format.find('%', at + 1)) {
        ++at;
        if (at < format.size() && kFlags.find(format[at]) != std::string_view::npos) {
            ++at;
        }
        if (at >= format.size() ||
            std::string_view("aAbBcCdDeFgGhHIjmMnprRStTuUVwWxXyYzZ%").find(format[at]) ==
                std::string_view::npos) {
            return false;
        }
    }
    return true;
}

path follow_links(const path& name) {
    std::error_code error;
    path found = std::filesystem::weakly_canonical(name, error);
    return error ? paths::absolute(name) : found;
}

}  // namespace

#ifdef _WIN32

Text to_text(const path& name) {
    const std::wstring& wide = name.native();
    Text out;
    for (size_t i = 0; i < wide.size(); ++i) {
        const char32_t ch = wide[i];
        if (ch >= 0xD800 && ch <= 0xDBFF && i + 1 < wide.size() && wide[i + 1] >= 0xDC00 &&
            wide[i + 1] <= 0xDFFF) {
            out += 0x10000 + ((ch - 0xD800) << 10U) + (static_cast<char32_t>(wide[++i]) - 0xDC00);
        } else {
            out += ch;
        }
    }
    return out;
}

path from_text(TextView text) {
    std::wstring wide;
    for (const char32_t ch : text) {
        if (ch >= 0x10000) {
            wide += static_cast<wchar_t>(0xD800 + ((ch - 0x10000) >> 10U));
            wide += static_cast<wchar_t>(0xDC00 + ((ch - 0x10000) & 0x3FFU));
        } else {
            wide += static_cast<wchar_t>(ch);
        }
    }
    return wide;
}

std::optional<path> variable(const char* name) {
    const std::wstring wide(name, name + std::char_traits<char>::length(name));
    const wchar_t* value = _wgetenv(wide.c_str());
    return value != nullptr && *value != L'\0' ? std::optional<path>(value) : std::nullopt;
}

path home() {
    if (auto found = variable("USERPROFILE")) {
        return *found;
    }
    return variable("HOMEDRIVE").value_or(L"C:") / variable("HOMEPATH").value_or(L"\\");
}

bool is_writable(const path& name) {
    const DWORD attributes = GetFileAttributesW(name.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) == 0;
}

std::optional<Entry> find(const path& name) {
    struct _stat64 info{};
    if (_wstat64(name.c_str(), &info) != 0) {
        return std::nullopt;
    }
    return Entry{name, (info.st_mode & _S_IFDIR) != 0, static_cast<uint64_t>(info.st_size), info.st_mtime};
}

std::tm local_time(std::time_t time) {
    std::tm out{};
    localtime_s(&out, &time);
    return out;
}

#else

Text to_text(const path& name) {
    return unicode::from_utf8(name.native());
}

path from_text(TextView text) {
    return unicode::to_utf8(text);
}

std::optional<path> variable(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' ? std::optional<path>(value) : std::nullopt;
}

path home() {
    if (auto found = variable("HOME")) {
        return *found;
    }
    const passwd* user = ::getpwuid(::getuid());
    return user != nullptr && user->pw_dir != nullptr ? user->pw_dir : "/";
}

bool is_writable(const path& name) {
    return ::access(name.c_str(), W_OK) == 0;
}

std::optional<Entry> find(const path& name) {
    struct stat info{};
    if (::stat(name.c_str(), &info) != 0) {
        return std::nullopt;
    }
    return Entry{name, S_ISDIR(info.st_mode), static_cast<uint64_t>(info.st_size), info.st_mtime};
}

std::tm local_time(std::time_t time) {
    std::tm out{};
    ::localtime_r(&time, &out);
    return out;
}

#endif

Text base_name(const path& name) {
    return to_text(name.filename());
}

path absolute(const path& name) {
    return without_last_slash((current_folder() / name).lexically_normal());
}

bool same(const path& a, const path& b) {
    std::error_code error;
    if (std::filesystem::equivalent(a, b, error)) {
        return true;
    }
    return follow_links(a) == follow_links(b);
}

bool is_inside(const path& name, const path& folder) {
    const path inner = follow_links(name);
    const path outer = without_last_slash(follow_links(folder));
    const auto ends = std::mismatch(outer.begin(), outer.end(), inner.begin(), inner.end());
    return ends.first == outer.end();
}

path expand_user(const path& name) {
    const Text text = to_text(name);
    if (text.empty() || text[0] != U'~') {
        return name;
    }
    const size_t end =
        std::min(text.find_first_of(path::preferred_separator == '/' ? U"/" : U"\\/"), text.size());
    path folder;
    if (end == 1) {
        folder = home();
    } else {
#ifdef _WIN32
        return name;
#else
        const passwd* user = ::getpwnam(unicode::to_utf8(text.substr(1, end - 1)).c_str());
        if (user == nullptr) {
            return name;
        }
        folder = user->pw_dir;
#endif
    }
    return end + 1 < text.size() ? folder / from_text(TextView(text).substr(end + 1)) : folder;
}

Text shorten_home(TextView name) {
    const Text folder = to_text(home());
    const auto slash = static_cast<char32_t>(path::preferred_separator);
    if (name.size() > folder.size() && name.starts_with(folder) && name[folder.size()] == slash) {
        return U"~" + Text(name.substr(folder.size()));
    }
    return Text(name);
}

path current_folder() {
    std::error_code error;
    path folder = std::filesystem::current_path(error);
    return error ? home() : folder;  // it may have been deleted
}

path temporary_folder() {
    std::error_code error;
    path folder = std::filesystem::temp_directory_path(error);
    return error ? home() : folder;
}

std::vector<Entry> list(const path& folder) {
    std::vector<Entry> out;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end;
         it.increment(error)) {
        auto entry = find(it->path());
        out.push_back({it->path().filename(), entry && entry->folder, entry ? entry->size : 0,
                       entry ? entry->modified : 0});
    }
    return out;
}

Text format_time(const std::tm& time, const std::string& format) {
    if (!is_time_format(format)) {
        return {};
    }
    // A space at the end tells an empty result from one that did not fit
    const std::string full = format + " ";
    for (size_t size = 128; size <= 65536; size *= 8) {
        std::string out(size, '\0');
        if (const size_t used = std::strftime(out.data(), out.size(), full.c_str(), &time)) {
            out.resize(used - 1);
            return unicode::from_utf8(out);
        }
    }
    return {};
}

}  // namespace ded::paths
