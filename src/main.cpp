#include <filesystem>
#include <string>
#include <vector>

#include "check.h"
#include "console.h"
#include "i18n.h"

namespace {

using ded::tr;

constexpr const char* kUsage =
    "usage: ded [-h] [-V] --check FILE...\n"
    "\n"
    "Dornix Editor (ded) - a console text editor. The editor itself is not here yet.\n"
    "\n"
    "  -h, --help     show this help\n"
    "  -V, --version  show the version\n"
    "  --check        check encrypted files: ask for the password, read everything, change nothing";

int usage_error(const std::string& text) {
    ded::console::print_error("ded: " + text);
    return 2;
}

int run(const std::vector<std::filesystem::path>& arguments) {
    bool check = false;
    bool only_files = false;
    std::vector<std::filesystem::path> files;
    for (const auto& argument : arguments) {
        const std::string text = ded::to_display(argument);
        if (only_files || text.size() < 2 || text[0] != '-') {
            files.push_back(argument);
        } else if (text == "--") {
            only_files = true;
        } else if (text == "-h" || text == "--help") {
            ded::console::print_line(tr(kUsage));
            return 0;
        } else if (text == "-V" || text == "--version") {
            ded::console::print_line("ded " DED_VERSION);
            return 0;
        } else if (text == "--check") {
            check = true;
        } else {
            return usage_error(tr("unknown option: ") + text);
        }
    }
    if (check) {
        return files.empty() ? usage_error(tr("--check needs a file")) : ded::check_files(files);
    }
    return usage_error(tr("the editor is not here yet, see ded --help"));
}

int run_safely(const std::vector<std::filesystem::path>& arguments) {
    try {
        return run(arguments);
    } catch (const std::exception& error) {
        ded::console::print_error(std::string("ded: ") + error.what());
        return 1;
    }
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return run_safely({argv + 1, argv + argc});
}
#else
int main(int argc, char** argv) {
    return run_safely({argv + 1, argv + argc});
}
#endif
