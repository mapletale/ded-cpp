#include "check.h"

#include "console.h"
#include "crypt.h"
#include "errors.h"
#include "file_store.h"
#include "i18n.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

std::string print(const Text& text) {
    return unicode::to_utf8(text);
}

}  // namespace

std::string to_display(const std::filesystem::path& path) {
    return unicode::to_utf8(paths::to_text(path));
}

CheckResult check_file(const std::filesystem::path& path, const AskPassword& ask) {
    Bytes data;
    try {
        data = files::read(path).data;
    } catch (const std::system_error& error) {
        return {false, error_text(error)};
    }
    if (!crypt::is_encrypted(data)) {
        return {true, tr("not encrypted")};
    }
    try {
        const std::string about = crypt::describe(data);
        const std::optional<std::string> password = ask(about);
        if (!password) {
            return {false, tr("not checked")};
        }
        const size_t size = crypt::unlock(data, ByteView(*password)).plain.size();
        return {true, print(say("OK, %d bytes of text (%s)", size, about))};
    } catch (const crypt::Error& error) {
        return {false, std::string(error.what()) + " [" + crypt::to_string(error.problem) + "]"};
    }
}

int check_files(const std::vector<std::filesystem::path>& paths) {
    std::string last;
    const AskPassword ask = [&last](const std::string& about) -> std::optional<std::string> {
        const char* question = last.empty() ? N_("Password (%s): ") : N_("Password (%s), Enter - the same: ");
        std::optional<std::string> typed = console::ask_password(print(say(question, about)));
        if (typed && typed->empty()) {
            return last;
        }
        if (typed) {
            last = *typed;
        }
        return typed;
    };
    int bad = 0;
    for (const auto& path : paths) {
        console::print_line(to_display(path));
        const CheckResult result = check_file(path, ask);
        console::print_line("  " + result.text);
        bad += result.fine ? 0 : 1;
    }
    return bad == 0 ? 0 : 1;
}

}  // namespace ded
