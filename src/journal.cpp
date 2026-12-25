#include "journal.h"

#include <algorithm>
#include <map>

#include "config.h"
#include "file_store.h"
#include "json.h"
#include "paths.h"
#include "shared_file.h"
#include "unicode.h"

namespace ded::journal {
namespace {

namespace fs = std::filesystem;

// Does the text look like the sample, where 0 is any digit?
bool looks_like(std::string_view text, std::string_view sample) {
    return text.size() >= sample.size() &&
           std::equal(sample.begin(), sample.end(), text.begin(), [](char wanted, char found) {
               return wanted == '0' ? found >= '0' && found <= '9' : wanted == found;
           });
}

fs::path folder() {
    return config::state_folder() / "journal";
}

std::vector<std::string> months() {  // names of the files, the newest first
    std::vector<std::string> names;
    for (const auto& entry : paths::list(folder())) {
        const std::string name = unicode::to_utf8(paths::to_text(entry.name));
        if (name.size() == 13 && looks_like(name, "0000-00.jsonl")) {
            names.push_back(name);
        }
    }
    std::sort(names.rbegin(), names.rend());
    return names;
}

bool is_skipped(const fs::path& file, const std::vector<std::string>& exclude) {
    const fs::path parent = file.parent_path();
    if (std::find(parent.begin(), parent.end(), fs::path(".git")) != parent.end()) {
        return true;
    }
    std::vector<fs::path> folders{paths::temporary_folder(), config::folder(), config::state_folder()};
    for (const std::string& name : exclude) {
        if (!textutil::is_blank(unicode::from_utf8(name))) {
            folders.push_back(paths::expand_user(paths::from_text(unicode::from_utf8(name))));
        }
    }
    return std::any_of(folders.begin(), folders.end(),
                       [&](const fs::path& outer) { return paths::is_inside(file, outer); });
}

struct Line {
    std::string time;  // YYYY-MM-DDTHH:MM:SS
    Text path;
};

std::vector<Line> read(const std::string& name) {
    std::vector<Line> out;
    const Bytes data = files::read(folder() / name).data;
    for (size_t at = 0; at < data.size();) {
        const size_t end = std::min(data.find('\n', at), data.size());
        try {
            const Json entry = Json::parse(ByteView(data).substr(at, end - at));
            const Json* time = entry.find(U"t");
            const Json* path = entry.find(U"path");
            if (time != nullptr && time->string() != nullptr && path != nullptr &&
                path->string() != nullptr && !path->string()->empty()) {
                Line line{unicode::to_utf8(*time->string()), *path->string()};
                if (looks_like(line.time, "0000-00-00T00:00:00")) {
                    out.push_back(std::move(line));
                }
            }
        } catch (const Json::Error&) {  // NOLINT: a damaged line
        }
        at = end + 1;
    }
    return out;
}

Bytes to_line(const Line& line) {
    return Json(Json::Object{{U"t", unicode::from_utf8(line.time)}, {U"path", line.path}})
        .dump(Json::Layout::one_line);
}

}  // namespace

void add(const fs::path& file, const std::vector<std::string>& exclude, std::time_t now) {
    try {
        const fs::path full = paths::absolute(file);
        if (is_skipped(full, exclude)) {
            return;
        }
        std::tm time = paths::local_time(now);
        const std::string stamp = unicode::to_utf8(paths::format_time(time, "%Y-%m-%dT%H:%M:%S"));
        files::create_private_folder(folder());
        const fs::path name = folder() / (stamp.substr(0, 7) + ".jsonl");
        const bool is_new = !fs::exists(name);
        files::append_line(name, to_line({stamp, paths::to_text(full)}));
        if (is_new) {  // a year is kept
            time.tm_year -= 1;
            const std::string oldest = unicode::to_utf8(paths::format_time(time, "%Y-%m.jsonl"));
            for (const std::string& month : months()) {
                if (month < oldest) {
                    fs::remove(folder() / month);
                }
            }
        }
    } catch (const std::system_error&) {  // NOLINT: see journal.h
    }
}

std::vector<Entry> entries() {
    std::map<std::pair<std::string, Text>, std::pair<std::string, std::string>> days;
    // In the order in which they are met, for those saved in the same second
    std::vector<const decltype(days)::value_type*> order;
    for (const std::string& name : months()) {
        std::vector<Line> lines;
        try {
            lines = read(name);
        } catch (const std::system_error&) {
            continue;
        }
        for (const Line& line : lines) {
            const auto [it, is_new] =
                days.try_emplace({line.time.substr(0, 10), line.path}, line.time, line.time);
            it->second.first = std::min(it->second.first, line.time);
            it->second.second = std::max(it->second.second, line.time);
            if (is_new) {
                order.push_back(&*it);
            }
        }
    }
    std::stable_sort(order.begin(), order.end(),
                     [](const auto* a, const auto* b) { return a->second.second > b->second.second; });
    std::vector<Entry> out;
    for (const auto* item : order) {
        const auto& [key, times] = *item;
        out.push_back({key.first, times.first.substr(11, 5), times.second.substr(11, 5), key.second});
    }
    return out;
}

void clear(const std::optional<std::string>& day) {
    for (const std::string& name : months()) {
        if (!day) {
            fs::remove(folder() / name);
            continue;
        }
        if (!name.starts_with(day->substr(0, 7))) {
            continue;
        }
        Bytes left;
        for (const Line& line : read(name)) {
            if (!line.time.starts_with(*day)) {
                left += to_line(line) + '\n';
            }
        }
        if (left.empty()) {
            fs::remove(folder() / name);
        } else {
            files::write_private(folder() / name, left);
        }
    }
}

}  // namespace ded::journal
