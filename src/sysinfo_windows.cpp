#include <windows.h>

#include <array>

#include "paths.h"
#include "sysinfo.h"
#include "unicode.h"

namespace ded::sysinfo {
namespace {

std::string utf8(const wchar_t* text) {
    return unicode::to_utf8(paths::to_text(std::filesystem::path(text)));
}

std::string registry(const wchar_t* key, const wchar_t* name) {
    std::array<wchar_t, 256> value{};
    DWORD size = sizeof(value) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, value.data(), &size) !=
        ERROR_SUCCESS) {
        return "";
    }
    return utf8(value.data());
}

std::string architecture() {
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    switch (info.wProcessorArchitecture) {
        case PROCESSOR_ARCHITECTURE_AMD64:
            return "AMD64";
        case PROCESSOR_ARCHITECTURE_ARM64:
            return "ARM64";
        case PROCESSOR_ARCHITECTURE_INTEL:
            return "x86";
        default:
            return "?";
    }
}

}  // namespace

Computer look() {
    constexpr const wchar_t* kVersion = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    Computer computer;
    // The product name in the registry still says "Windows 10" on Windows 11: that one starts at build 22000
    const std::string build = registry(kVersion, L"CurrentBuildNumber");
    const std::string release = std::atoi(build.c_str()) >= 22000 ? "11" : "10";
    computer.os = "Windows " + release + " (" + registry(kVersion, L"DisplayVersion") + ")";
    computer.kernel = "Windows NT 10.0." + build;
    computer.architecture = architecture();
    computer.cpu = registry(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString");
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof memory;
    if (GlobalMemoryStatusEx(&memory) != 0) {
        computer.memory = memory.ullTotalPhys;
        computer.free_memory = memory.ullAvailPhys;
    }
    computer.uptime = GetTickCount64() / 1000;
    if (const auto name = paths::variable("USERNAME")) {
        computer.user = unicode::to_utf8(paths::to_text(*name));
    }
    std::array<wchar_t, MAX_COMPUTERNAME_LENGTH + 1> host{};
    DWORD size = static_cast<DWORD>(host.size());
    if (GetComputerNameW(host.data(), &size) != 0) {
        computer.name = utf8(host.data());
    }
    std::array<wchar_t, LOCALE_NAME_MAX_LENGTH> locale{};
    if (GetUserDefaultLocaleName(locale.data(), static_cast<int>(locale.size())) > 0) {
        computer.locale = utf8(locale.data()) + " (UTF-8)";
    }
    return computer;
}

}  // namespace ded::sysinfo
