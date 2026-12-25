#include <algorithm>
#include <cstdlib>

#include "child_process.h"
#include "clipboard.h"
#include "unicode.h"

namespace ded::clipboard {
namespace {

using Command = std::vector<std::filesystem::path>;

bool has(const char* variable) {
    const char* value = std::getenv(variable);
    return value != nullptr && *value != '\0';
}

std::vector<Command> commands(bool writes) {
    std::vector<Command> out;
#ifdef __APPLE__
    out.push_back({writes ? "pbpaste" : "pbcopy"});
#endif
    if (has("WAYLAND_DISPLAY")) {
        out.push_back(writes ? Command{"wl-paste", "--no-newline"} : Command{"wl-copy"});
    }
    if (has("DISPLAY")) {
        out.push_back({"xclip", "-selection", "clipboard", writes ? "-out" : "-in"});
        out.push_back({"xsel", "--clipboard", writes ? "--output" : "--input"});
    }
    return out;
}

}  // namespace

bool copy(const PackedText& text) {
    const auto all = commands(false);
    if (all.empty()) {
        return false;
    }
    const Bytes data = text.to_utf8();
    return std::any_of(all.begin(), all.end(), [&](const Command& command) {
        const auto result = process::run(command, {.input = data});
        return result && result->exit_code == 0;
    });
}

std::optional<Text> paste() {
    for (const Command& command : commands(true)) {
        const auto result = process::run(command, {.keep_output = true});
        if (result && result->exit_code == 0) {
            const Text text = unicode::from_utf8(result->output);
            Text out;
            out.reserve(text.size());
            for (size_t i = 0; i < text.size(); ++i) {
                if (text[i] != U'\r' || i + 1 == text.size() || text[i + 1] != U'\n') {
                    out += text[i];
                }
            }
            return out;
        }
    }
    return std::nullopt;
}

}  // namespace ded::clipboard
