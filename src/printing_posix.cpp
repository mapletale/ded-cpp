#include <string>

#include "child_process.h"
#include "exporting.h"
#include "paths.h"
#include "printing.h"
#include "textutil.h"
#include "unicode.h"

namespace ded::printing {

std::vector<Text> printers() {
    std::vector<Text> out;
    const auto program = process::find("lpstat");
    const auto result =
        program ? process::run({*program, "-e"}, {.keep_output = true, .patience = std::chrono::seconds(5)})
                : std::nullopt;
    if (result) {
        for (const Text& line : textutil::split_lines(unicode::from_utf8(result->output))) {
            if (const TextView name = textutil::strip(line); !name.empty()) {
                out.emplace_back(name);
            }
        }
    }
    return out;
}

void print(TextView text, const Text& printer, int copies) {
    std::vector<std::filesystem::path> command;
    const std::string count = std::to_string(copies);
    if (const auto lp = process::find("lp")) {
        command = {*lp, "-n", count};
        if (!printer.empty()) {
            command.insert(command.end(), {"-d", paths::from_text(printer)});
        }
    } else if (const auto lpr = process::find("lpr")) {
        command = {*lpr, "-#", count};
        if (!printer.empty()) {
            command.insert(command.end(), {"-P", paths::from_text(printer)});
        }
    } else {
        throw NoSystem();
    }
    const Bytes data = unicode::to_utf8(exporting::without_broken_bytes(text));
    const auto result =
        process::run(command, {.input = data, .keep_errors = true, .patience = std::chrono::seconds(30)});
    if (!result || result->exit_code != 0) {
        const Text words = result ? Text(textutil::strip(unicode::from_utf8(result->errors))) : Text();
        throw Error(words.empty() ? command[0].filename().string() : unicode::to_utf8(words));
    }
}

}  // namespace ded::printing
