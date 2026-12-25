#include "i18n.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "unicode.h"

namespace ded {
namespace {

struct Row {
    const char* english;
    const char* russian;
    const char* french;
};

#include "translations.inc"

constexpr UiLanguage kLanguages[] = {{"en", "English"}, {"ru", "Русский"}, {"fr", "Français"}};

const UiLanguage* current = &kLanguages[0];

// The names in "%(name)s", in the order of the text
std::vector<std::string_view> names_in(std::string_view text) {
    std::vector<std::string_view> names;
    for (size_t at = text.find("%("); at != std::string_view::npos; at = text.find("%(", at + 1)) {
        names.push_back(text.substr(at + 2, text.find(')', at) - at - 2));
    }
    return names;
}

}  // namespace

std::span<const UiLanguage> languages() {
    return kLanguages;
}

void set_language(std::string_view code) {
    const auto* found = std::find_if(std::begin(kLanguages), std::end(kLanguages),
                                     [&](const UiLanguage& language) { return code == language.code; });
    current = found == std::end(kLanguages) ? &kLanguages[0] : found;
}

const char* language() {
    return current->code;
}

const char* tr(const char* text) {
    if (current == &kLanguages[0]) {
        return text;
    }
    const auto* row =
        std::lower_bound(std::begin(kRows), std::end(kRows), text,
                         [](const Row& a, const char* b) { return std::strcmp(a.english, b) < 0; });
    if (row == std::end(kRows) || std::strcmp(row->english, text) != 0) {
        return text;
    }
    return current == &kLanguages[1] ? row->russian : row->french;
}

Argument::Argument(const std::string& text) : value_(unicode::from_utf8(text)) {}
Argument::Argument(const char* text) : value_(unicode::from_utf8(text)) {}

void Argument::append_to(Text& out, char type, int width, char pad) const {
    Text text;
    if (const auto* number = std::get_if<long long>(&value_)) {
        char digits[32];
        std::snprintf(digits, sizeof digits, type == 'X' ? "%llX" : "%lld", *number);
        text = unicode::from_utf8(digits);
    } else if (const auto* view = std::get_if<TextView>(&value_)) {
        text = *view;
    } else {
        text = std::get<Text>(value_);
    }
    if (std::ssize(text) < width) {
        text.insert(0, static_cast<size_t>(width) - text.size(), static_cast<char32_t>(pad));
    }
    out += text;
}

Text say(const char* english, std::initializer_list<Argument> values) {
    const std::string_view text = tr(english);
    if (values.size() == 0) {
        return unicode::from_utf8(text);  // "%" is an ordinary character here
    }
    const auto names = names_in(english);
    Text out;
    size_t next = 0;
    size_t at = 0;
    while (at < text.size()) {
        const size_t mark = std::min(text.find('%', at), text.size());
        out += unicode::from_utf8(text.substr(at, mark - at));
        at = mark + 1;
        if (at >= text.size()) {
            break;
        }
        if (text[at] == '%') {
            out += U'%';
            ++at;
            continue;
        }
        size_t which = next;
        if (text[at] == '(') {
            const size_t end = text.find(')', at);
            const auto name = std::find(names.begin(), names.end(), text.substr(at + 1, end - at - 1));
            which = static_cast<size_t>(name - names.begin());
            at = end + 1;
        } else {
            ++next;
        }
        char pad = ' ';
        int width = 0;
        for (; text[at] >= '0' && text[at] <= '9'; ++at) {
            if (width == 0 && text[at] == '0') {
                pad = '0';
            }
            width = width * 10 + (text[at] - '0');
        }
        if (which < values.size()) {
            (values.begin() + which)->append_to(out, text[at], width, pad);
        }
        ++at;
    }
    return out;
}

}  // namespace ded
