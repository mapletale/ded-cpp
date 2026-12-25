#include "sysinfo.h"

#include <algorithm>
#include <cstdio>
#include <thread>

#include "crypt.h"
#include "i18n.h"
#include "paths.h"
#include "unicode.h"

namespace ded::sysinfo {
namespace {

std::string gigabytes(uint64_t bytes) {
    char text[40];
    std::snprintf(text, sizeof text, "%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024 * 1024));
    return text;
}

std::string duration(uint64_t seconds) {
    const uint64_t minutes = seconds / 60;
    const uint64_t days = minutes / (24 * 60);
    char text[60];
    std::snprintf(text, sizeof text, "%02u:%02u", static_cast<unsigned>(minutes / 60 % 24),
                  static_cast<unsigned>(minutes % 60));
    return (days > 0 ? std::to_string(days) + "d " : "") + text;
}

std::string color_count(ColorDepth depth) {
    return std::to_string(static_cast<int>(depth));
}

std::string variable(const char* name) {
    const auto value = paths::variable(name);
    return value ? unicode::to_utf8(paths::to_text(*value)) : "";
}

std::string terminal_name() {
    std::string name = variable("TERM");
    std::string program = variable("TERM_PROGRAM");
    if (program.empty()) {
        program = variable("TERMINAL_EMULATOR");
    }
    if (program.empty() && !variable("WT_SESSION").empty()) {
        program = "Windows Terminal";
    }
    if (!variable("TMUX").empty()) {
        program += program.empty() ? "tmux" : " tmux";
    }
    if (name.empty()) {
        return program.empty() ? "?" : program;
    }
    return program.empty() ? name : name + " / " + program;
}

}  // namespace

std::vector<std::pair<Text, Text>> rows(const Terminal& terminal, ScreenSize size) {
    const Computer computer = look();
    std::vector<std::pair<Text, Text>> out;
    const auto add = [&](const char* name, const std::string& value) {
        out.emplace_back(say(name), unicode::from_utf8(value));
    };
    add(N_("OS"), computer.os);
    add(N_("Kernel"), computer.kernel);
    add(N_("Architecture"), computer.architecture);
    const unsigned cores = std::max(1U, std::thread::hardware_concurrency());
    add(N_("CPU"), (computer.cpu.empty() ? "" : computer.cpu + ", ") + std::to_string(cores) + " cores");
    if (computer.memory) {
        add(N_("Memory"),
            gigabytes(*computer.memory) +
                (computer.free_memory ? " (" + gigabytes(*computer.free_memory) + " free)" : ""));
    }
    if (computer.uptime) {
        add(N_("Uptime"), duration(*computer.uptime));
    }
    add(N_("User"), computer.user + "@" + computer.name);
    add(N_("Encryption"), "age v1, " + crypt::library_version());
    add(N_("Terminal"), terminal_name());
    add(N_("Screen"), std::to_string(size.cols) + "x" + std::to_string(size.rows) + ", " +
                          color_count(terminal.kind().colors) + " colors");
    add(N_("Locale"), computer.locale);
    return out;
}

}  // namespace ded::sysinfo
