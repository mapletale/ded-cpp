#include "recovery.h"

#include <algorithm>
#include <ctime>
#include <random>
#include <set>

#include "config.h"
#include "file_store.h"
#include "json.h"
#include "paths.h"
#include "sha1.h"
#include "unicode.h"

namespace ded::recovery {
namespace {

constexpr const char* kKinds[] = {".txt", ".age"};
constexpr LineEnd kLineEnds[] = {LineEnd::lf, LineEnd::crlf, LineEnd::cr};

path locks() {
    return config::state_folder() / "running";
}

path with(const path& base, const char* extension) {
    path name = base;
    name += extension;
    return name;
}

std::optional<std::filesystem::file_time_type> time_of(const path& name) {
    std::error_code error;
    const auto time = std::filesystem::last_write_time(name, error);
    return error ? std::nullopt : std::optional(time);
}

void discard(const path& name) {
    std::error_code ignored;
    std::filesystem::remove(name, ignored);
}

std::string random_name() {
    std::random_device random;
    std::string name;
    while (name.size() < 12) {
        name += "0123456789abcdef"[random() % 16];
    }
    return name;
}

}  // namespace

path folder() {
    return config::state_folder() / "autosave";
}

std::string key_of(const path& file) {
    return file.empty() ? kUntitled
                        : sha1_hex(unicode::to_utf8(paths::to_text(paths::absolute(file)))).substr(0, 20);
}

Bytes pack(const Lines& lines) {
    // Bytes that could not be decoded are written as three bytes too, unlike in to_utf8()
    Bytes out;
    size_t size = 0;
    for (const PackedText& line : lines.packed) {
        size += line.size() + 1;
    }
    out.reserve(size);
    bool first = true;
    for (const Text& line : lines) {
        if (!std::exchange(first, false)) {
            out += '\n';
        }
        for (const char32_t ch : line) {
            unicode::append_utf8(out, ch);
        }
    }
    return out;
}

Text unpack(ByteView data) {
    const auto byte = [&](size_t i) { return static_cast<unsigned char>(data[i]); };
    Text out;
    size_t start = 0;
    const auto flush = [&](size_t end) { out += unicode::from_utf8(data.substr(start, end - start)); };
    for (size_t i = 0; i + 2 < data.size(); ++i) {
        // ED A0..BF 80..BF is a surrogate
        if (byte(i) == 0xED && byte(i + 1) >= 0xA0 && byte(i + 1) <= 0xBF && (byte(i + 2) & 0xC0U) == 0x80) {
            flush(i);
            out += (char32_t{0xD000} | ((byte(i + 1) & 0x3FU) << 6U)) | (byte(i + 2) & 0x3FU);
            start = i + 3;
            i += 2;
        }
    }
    flush(data.size());
    return out;
}

Copy::Copy(path base_name) : base(std::move(base_name)) {
    const std::string name = unicode::to_utf8(paths::base_name(base));
    const size_t at = std::min(name.find('@'), name.size());
    key = name.substr(0, at);
    if (at < name.size()) {
        window = name.substr(at + 1, name.find('-', at) - at - 1);
    } else if (name.starts_with(kUntitled)) {
        key = kUntitled;
    }
}

path Copy::file() const {
    path newest;
    std::optional<std::filesystem::file_time_type> newest_time;
    for (const char* kind : kKinds) {
        const path name = with(base, kind);
        const auto time = time_of(name);
        if (time && (!newest_time || *time > *newest_time)) {
            newest = name;
            newest_time = time;
        }
    }
    return newest;
}

About Copy::about() const {
    About about;
    Json data;
    try {
        data = Json::parse(files::read(with(base, ".json")).data);
    } catch (const std::exception&) {
        return about;
    }
    const auto string = [&](TextView key_name) {
        const Json* value = data.find(key_name);
        return value != nullptr && value->string() != nullptr ? *value->string() : Text();
    };
    about.file = paths::from_text(string(U"path"));
    about.encoding = encodings::from_name(unicode::to_utf8(string(U"encoding")));
    for (const LineEnd end : kLineEnds) {
        if (unicode::to_utf8(string(U"eol")) == to_string(end)) {
            about.line_end = end;
        }
    }
    return about;
}

void Copies::open() {
    if (!window_.empty()) {
        return;
    }
    files::create_private_folder(locks());
    const std::string name = random_name();
    std::optional<files::FileLock> lock;
    if (files::FileLock::take(locks() / name, true, lock) == files::FileLock::Result::unknown) {
        throw std::system_error(std::make_error_code(std::errc::permission_denied));
    }
    lock_ = std::move(lock);
    window_ = name;
}

void Copies::close() {
    if (!window_.empty()) {
        lock_.reset();
        discard(locks() / window_);
        window_.clear();
    }
}

Copy Copies::write(const std::optional<Copy>& old, const path& file, ByteView data, bool encrypted,
                   const About& about) {
    open();
    files::create_private_folder(folder());
    const std::string key = key_of(file);
    std::optional<Copy> copy = old;
    if (!copy || copy->key != key || copy->window != window_) {
        copy = Copy(folder() / (key + "@" + window_ + "-" + std::to_string(++count_)));
    }
    Json::Object info{{U"path", about.file.empty() ? Json() : Json(paths::to_text(about.file))},
                      {U"time", static_cast<int64_t>(std::time(nullptr))}};
    if (about.encoding) {
        info.emplace_back(U"encoding", unicode::from_utf8(encodings::codec_name(*about.encoding)));
    }
    if (about.line_end) {
        info.emplace_back(U"eol", unicode::from_utf8(to_string(*about.line_end)));
    }
    files::write_private(with(copy->base, ".json"), Json(std::move(info)).dump(Json::Layout::one_line));
    files::write_private(with(copy->base, kKinds[encrypted ? 1 : 0]), data);
    discard(with(copy->base, kKinds[encrypted ? 0 : 1]));
    if (old && old->base != copy->base) {
        drop(*old);
    }
    return *copy;
}

bool Copies::is_alive(const Copy& copy) const {
    if (copy.window.empty()) {
        return false;
    }
    if (copy.window == window_) {
        return true;
    }
    std::optional<files::FileLock> lock;
    switch (files::FileLock::take(locks() / copy.window, false, lock)) {
        case files::FileLock::Result::locked:
        case files::FileLock::Result::missing:
            return false;
        case files::FileLock::Result::busy:
        case files::FileLock::Result::unknown:  // it cannot be checked: do not touch the copy
            break;
    }
    return true;
}

std::vector<Copy> Copies::all() const {
    std::set<path> bases;
    for (const auto& entry : paths::list(folder())) {
        for (const char* kind : kKinds) {
            if (entry.name.extension() == kind) {
                bases.insert(folder() / entry.name.stem());
            }
        }
    }
    std::vector<std::pair<std::filesystem::file_time_type, Copy>> found;
    for (const path& base : bases) {
        const Copy copy(base);
        if (const auto time = time_of(copy.file())) {  // it may be gone in the meantime
            found.emplace_back(*time, copy);
        }
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second.base > b.second.base;
    });
    std::vector<Copy> out;
    for (auto& [time, copy] : found) {
        out.push_back(std::move(copy));
    }
    return out;
}

std::vector<Copy> Copies::left(const std::string& key) const {
    std::vector<Copy> found = all();
    std::erase_if(found, [&](const Copy& copy) { return copy.key != key || is_alive(copy); });
    return found;
}

void Copies::drop(const Copy& copy) const {
    for (const char* extension : {".txt", ".age", ".json"}) {
        discard(with(copy.base, extension));
    }
    if (!copy.window.empty() && copy.window != window_) {
        const std::vector<Copy> others = all();
        if (std::none_of(others.begin(), others.end(),
                         [&](const Copy& other) { return other.window == copy.window; })) {
            discard(locks() / copy.window);
        }
    }
}

}  // namespace ded::recovery
