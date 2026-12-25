// "ded --check": can the encrypted files be read in full?
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ded {

struct CheckResult {
    bool fine;
    std::string text;  // what to print
};

// Gets a description of the encryption and returns a password; nothing means: give up.
using AskPassword = std::function<std::optional<std::string>(const std::string& about)>;

CheckResult check_file(const std::filesystem::path& path, const AskPassword& ask);

// Check files on the command line: 0 if all of them can be read, 1 if not.
int check_files(const std::vector<std::filesystem::path>& paths);

// A path as UTF-8, for messages.
std::string to_display(const std::filesystem::path& path);

}  // namespace ded
