// Translation of the interface. The source language is English.
#pragma once

namespace ded {

// Marks a string of the interface. The translation tables are not here yet, so it returns the
// string itself.
// Marks a string that is translated later, where it is shown.
constexpr const char* N_(const char* text) {
    return text;
}

inline const char* tr(const char* text) {
    return text;
}

}  // namespace ded
