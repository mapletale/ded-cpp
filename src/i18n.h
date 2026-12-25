// Translation of the interface. The source language is English; translations.inc has the others.
#pragma once

#include <concepts>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "bytes.h"

namespace ded {

struct UiLanguage {
    const char* code;  // in config.json
    const char* name;
};
std::span<const UiLanguage> languages();
void set_language(std::string_view code);  // English if there is no such language
const char* language();

// Marks a string that is translated later, where it is shown.
constexpr const char* N_(const char* text) {
    return text;
}

// The string in the language of the interface, or itself if there is no translation.
const char* tr(const char* text);

// A value for say(): a number or a text.
class Argument {
  public:
    template <std::integral Number>
    Argument(Number value) : value_(static_cast<long long>(value)) {}  // NOLINT
    Argument(TextView text) : value_(text) {}                          // NOLINT
    Argument(const Text& text) : value_(TextView(text)) {}             // NOLINT
    Argument(const std::string& text);                                 // NOLINT
    Argument(const char* text);                                        // NOLINT
    void append_to(Text& out, char type, int width, char pad) const;

  private:
    std::variant<long long, TextView, Text> value_;
};

// Translate and put the values in: %s, %d, %X, with a width such as %04X; %% is "%". Placeholders
// with names, "%(file)s", may stand in another order in a translation.
// Without values nothing is replaced.
Text say(const char* text, std::initializer_list<Argument> values);
template <typename... Values>
Text say(const char* text, const Values&... values) {
    return say(text, {Argument(values)...});
}

}  // namespace ded
