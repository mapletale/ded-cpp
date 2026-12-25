// Journal of saved files: which file was saved, on which day and at what time. Nothing about the
// text itself is stored.
//
// One text file per month in the state folder, one JSON object per line: {"t": local time,
// "path": path}. Lines are only added at the end, so several windows can write at once.
#pragma once

#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"

namespace ded::journal {

// Note that a file was saved. This must never disturb saving, so errors are silent. Temporary
// files, git messages, files of ded and the excluded folders are skipped.
void add(const std::filesystem::path& file, const std::vector<std::string>& exclude, std::time_t now);

// One entry for a file and a day, the latest first.
struct Entry {
    std::string day;    // YYYY-MM-DD
    std::string first;  // HH:MM
    std::string last;
    Text path;
};
std::vector<Entry> entries();

// Delete the journal, or only one day of it. Throws std::system_error.
void clear(const std::optional<std::string>& day = std::nullopt);

}  // namespace ded::journal
