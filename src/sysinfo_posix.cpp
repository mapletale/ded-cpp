#include <langinfo.h>
#include <pwd.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <clocale>
#include <cstdlib>
#include <fstream>
#include <functional>

#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include <ctime>
#endif

#include "sysinfo.h"

namespace ded::sysinfo {
namespace {

std::string user_name() {
    if (const char* name = std::getenv("USER"); name != nullptr && *name != '\0') {
        return name;
    }
    const passwd* entry = ::getpwuid(::getuid());
    return entry != nullptr ? entry->pw_name : "?";
}

#ifdef __APPLE__

std::string text_of(const char* name) {
    size_t size = 0;
    if (::sysctlbyname(name, nullptr, &size, nullptr, 0) != 0 || size == 0) {
        return "";
    }
    std::string value(size, '\0');
    if (::sysctlbyname(name, value.data(), &size, nullptr, 0) != 0) {
        return "";
    }
    return value.c_str();
}

void look_deeper(Computer& computer) {
    computer.os = "macOS " + text_of("kern.osproductversion");
    computer.cpu = text_of("machdep.cpu.brand_string");
    uint64_t memory = 0;
    size_t size = sizeof memory;
    if (::sysctlbyname("hw.memsize", &memory, &size, nullptr, 0) == 0) {
        computer.memory = memory;
    }
    timeval started{};
    size = sizeof started;
    if (::sysctlbyname("kern.boottime", &started, &size, nullptr, 0) == 0 && started.tv_sec > 0) {
        computer.uptime = static_cast<uint64_t>(std::max<time_t>(0, std::time(nullptr) - started.tv_sec));
    }
}

#else

// The rest of the first line that starts with the name; nothing if there is none.
std::string value_of(const char* file, const std::string& name) {
    std::ifstream lines(file);
    for (std::string line; std::getline(lines, line);) {
        if (line.starts_with(name)) {
            const size_t start = line.find_first_not_of(" \t:=\"", name.size());
            const size_t end = line.find_last_not_of(" \t\"\r");
            return start == std::string::npos || end < start ? "" : line.substr(start, end - start + 1);
        }
    }
    return "";
}

std::optional<uint64_t> kilobytes_of(const std::string& name) {
    const std::string value = value_of("/proc/meminfo", name);
    if (value.empty()) {
        return std::nullopt;
    }
    return std::strtoull(value.c_str(), nullptr, 10) * 1024;
}

void look_deeper(Computer& computer) {
    if (const std::string name = value_of("/etc/os-release", "PRETTY_NAME="); !name.empty()) {
        computer.os = name;
    }
    computer.cpu = value_of("/proc/cpuinfo", "model name");
    computer.memory = kilobytes_of("MemTotal");
    computer.free_memory = kilobytes_of("MemAvailable");
    if (double seconds = 0; std::ifstream("/proc/uptime") >> seconds) {
        computer.uptime = static_cast<uint64_t>(seconds);
    }
}

#endif

}  // namespace

Computer look() {
    Computer computer;
    utsname system{};
    if (::uname(&system) >= 0) {
        computer.os = computer.kernel = std::string(system.sysname) + " " + system.release;
        computer.architecture = system.machine;
        computer.name = system.nodename;
    }
    look_deeper(computer);
    computer.user = user_name();
    const char* locale = std::setlocale(LC_CTYPE, nullptr);
    computer.locale = std::string(locale != nullptr ? locale : "?") + " (" + ::nl_langinfo(CODESET) + ")";
    return computer;
}

}  // namespace ded::sysinfo
