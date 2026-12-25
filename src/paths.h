// Names of files and folders: as text for the screen, and where things of the user are.
#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"

namespace ded::paths {

using std::filesystem::path;

// A name as text. What is not Unicode in it is kept, see bytes.h.
Text to_text(const path& name);
path from_text(TextView text);
// The last part of the name.
Text base_name(const path& name);

// Without "..", links are not followed. A relative name starts from the current folder.
path absolute(const path& name);
bool same(const path& a, const path& b);               // the same file, also through links
bool is_inside(const path& name, const path& folder);  // links are followed

std::optional<path> variable(const char* name);  // of the environment; nothing if it is empty
path home();
path expand_user(const path& name);  // "~/notes.txt"
// "~/notes.txt" for the screen
Text shorten_home(TextView name);
path current_folder();
path temporary_folder();

bool is_writable(const path& name);  // may this user write there?

struct Entry {
    path name;
    bool folder = false;
    uint64_t size = 0;
    std::time_t modified = 0;  // 0: not known
};
std::optional<Entry> find(const path& name);
std::vector<Entry> list(const path& folder);  // empty if it cannot be read

std::tm local_time(std::time_t time);
// As strftime(); empty if the format is wrong.
Text format_time(const std::tm& time, const std::string& format);

}  // namespace ded::paths
