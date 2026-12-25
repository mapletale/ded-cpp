// JSON files shared with the original ded: settings, state, keys, journal.
//
// Strings are Text, so a file name that is not UTF-8 survives: Python writes it as "\udc80", which
// other libraries refuse. The order of keys is kept.
#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

#include "bytes.h"

namespace ded {

class Json {
  public:
    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<Text, Json>>;
    // Kept as written, so a number of any size stays the same.
    struct Number {
        std::string digits;
        bool operator==(const Number&) const = default;
    };

    class Error : public std::runtime_error {
        using std::runtime_error::runtime_error;
    };

    Json() = default;
    // Not explicit: values are listed in braces.
    Json(bool value) : value_(value) {}                             // NOLINT
    Json(int value) : Json(static_cast<int64_t>(value)) {}          // NOLINT
    Json(int64_t value) : value_(Number{std::to_string(value)}) {}  // NOLINT
    Json(Text value) : value_(std::move(value)) {}                  // NOLINT
    Json(Array value) : value_(std::move(value)) {}                 // NOLINT
    Json(Object value) : value_(std::move(value)) {}                // NOLINT
    Json(const char*) = delete;

    // Read a file as Python does. Throws Error with the place of the mistake.
    static Json parse(ByteView data);

    // Null if it is something else.
    const bool* boolean() const { return std::get_if<bool>(&value_); }
    const Text* string() const { return std::get_if<Text>(&value_); }
    const Array* array() const { return std::get_if<Array>(&value_); }
    Array* array() { return std::get_if<Array>(&value_); }
    const Object* object() const { return std::get_if<Object>(&value_); }
    Object* object() { return std::get_if<Object>(&value_); }
    // A whole number; one that is too large becomes the largest possible.
    std::optional<int64_t> integer() const;
    // The value of a key; null if this is not an object or there is no such key.
    const Json* find(TextView key) const;

    // One key in a line, or everything in one line.
    enum class Layout { lines, one_line };
    // As UTF-8. Text that is not Unicode makes all of it ASCII, with \udc80 for the byte 80.
    Bytes dump(Layout layout) const;

    bool operator==(const Json&) const = default;

  private:
    friend class JsonParser;
    void write(Bytes& out, Layout layout, bool ascii, size_t depth) const;
    bool is_unicode() const;

    std::variant<std::monostate, bool, Number, Text, Array, Object> value_;
};

}  // namespace ded
