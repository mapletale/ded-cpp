#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "check.h"
#include "config.h"
#include "console.h"
#include "editor.h"
#include "encodings.h"
#include "errors.h"
#include "i18n.h"
#include "unicode.h"

namespace {

using ded::say;
using ded::tr;

std::string print(const ded::Text& text) {
    return ded::unicode::to_utf8(text);
}

struct Option {
    const char* name;
    const char* about;
};
constexpr Option kOptions[] = {
    {"-e, --encoding NAME", ded::N_("file encoding (utf-8, cp1251, koi8-r, cp866 ...)")},
    {"-r, --read", ded::N_("open the files in reading mode (FB2, EPUB, DOCX, ODT, TXT, HTML, Markdown)")},
    {"-d, --diff", ded::N_("compare two files side by side")},
    {"--check", ded::N_("check encrypted files: ask for the password, read everything, change nothing")},
    {"-V, --version", ded::N_("show the version")},
    {"-h, --help", ded::N_("show this help")},
};

void print_help() {
    ded::console::print_line(std::string(tr("usage: ded [options] [files]")) + "\n\n" +
                             tr("Dornix Editor (ded) - a fast console text editor.") + "\n\n" +
                             tr("files to open (+N or file:N jumps to a line)") + "\n");
    for (const Option& option : kOptions) {
        std::string name = option.name;
        name.resize(std::max<size_t>(name.size() + 2, 22), ' ');
        ded::console::print_line("  " + name + tr(option.about));
    }
}

int usage_error(const std::string& text) {
    ded::console::print_error("ded: " + text + "\n" + tr("See ded --help."));
    return 2;
}

int run(const std::vector<std::filesystem::path>& arguments) {
    ded::set_language(ded::Config::load().language);
    ded::EditorOptions options;
    bool check = false;
    bool only_files = false;
    for (size_t i = 0; i < arguments.size(); ++i) {
        const std::string text = ded::to_display(arguments[i]);
        std::optional<std::string> encoding;
        if (only_files || text.size() < 2 || text[0] != '-') {
            options.files.push_back(arguments[i]);
        } else if (text == "--") {
            only_files = true;
        } else if (text == "-h" || text == "--help") {
            print_help();
            return 0;
        } else if (text == "-V" || text == "--version") {
            ded::console::print_line("ded " DED_VERSION);
            return 0;
        } else if (text == "-r" || text == "--read") {
            options.read = true;
        } else if (text == "-d" || text == "--diff") {
            options.compare = true;
        } else if (text == "--check") {
            check = true;
        } else if (text == "-e" || text == "--encoding") {
            if (++i == arguments.size()) {
                return usage_error(print(say("%s needs a value", text)));
            }
            encoding = ded::to_display(arguments[i]);
        } else if (text.starts_with("--encoding=")) {
            encoding = text.substr(text.find('=') + 1);
        } else {
            return usage_error(print(say("unknown option: %s", text)));
        }
        if (encoding) {
            options.encoding = ded::encodings::from_name(*encoding);
            if (!options.encoding) {
                return usage_error(print(say("unknown encoding: %s", *encoding)));
            }
        }
    }
    if (check) {
        return options.files.empty() ? usage_error(tr("--check needs a file"))
                                     : ded::check_files(options.files);
    }
    if (options.compare && options.files.size() != 2) {
        return usage_error(tr("--diff needs two files"));
    }
    return ded::run_editor(options);
}

int run_safely(const std::vector<std::filesystem::path>& arguments) {
    try {
        return run(arguments);
    } catch (const std::exception& error) {
        ded::console::print_error("ded: " + ded::error_text(error));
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
