// What the About box says about the computer.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "screen.h"
#include "terminal.h"
#include "textutil.h"

namespace ded::sysinfo {

struct Computer {
    std::string os = "?";
    std::string kernel = "?";
    std::string architecture = "?";
    std::string cpu;
    std::optional<uint64_t> memory;  // bytes
    std::optional<uint64_t> free_memory;
    std::optional<uint64_t> uptime;  // seconds
    std::string user = "?";
    std::string name = "?";
    std::string locale = "?";
};

Computer look();  // the systems differ: sysinfo_posix.cpp and sysinfo_windows.cpp

// Names (already translated) and values
std::vector<std::pair<Text, Text>> rows(const Terminal& terminal, ScreenSize size);

}  // namespace ded::sysinfo
