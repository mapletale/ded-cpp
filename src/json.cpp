#include "json.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>

#include "unicode.h"

namespace ded {
namespace {

constexpr int kDeepest = 500;

bool is_surrogate(char32_t ch) {
    return ch >= 0xD800 && ch <= 0xDFFF;
}

void write_escape(Bytes& out, unsigned value) {
    static constexpr ByteView kDigits = "0123456789abcdef";
    out += "\\u";
    for (int shift = 12; shift >= 0; shift -= 4) {
        out += kDigits[(value >> static_cast<unsigned>(shift)) & 15U];
    }
}

void write_string(Bytes& out, TextView text, bool ascii) {
    out += '"';
    for (const char32_t ch : text) {
        switch (ch) {
            case U'"':
                out += "\\\"";
                break;
            case U'\\':
                out += "\\\\";
                break;
            case U'\n':
                out += "\\n";
                break;
            case U'\r':
                out += "\\r";
                break;
            case U'\t':
                out += "\\t";
                break;
            case U'\f':
                out += "\\f";
                break;
            case U'\b':
                out += "\\b";
                break;
            default:
                if (ch < 0x20 || (ascii && ch >= 0x7F && ch < 0x10000)) {
                    write_escape(out, ch);
                } else if (ascii && ch >= 0x10000) {
                    write_escape(out, 0xD800 + ((ch - 0x10000) >> 10U));
                    write_escape(out, 0xDC00 + ((ch - 0x10000) & 0x3FFU));
                } else {
                    unicode::append_utf8(out, ch);
                }
        }
    }
    out += '"';
}

}  // namespace

class JsonParser {
  public:
    explicit JsonParser(Text text) : text_(std::move(text)) {}

    Json parse() {
        skip_spaces();
        Json value = parse_value(0);
        skip_spaces();
        if (at_ < text_.size()) {
            fail("Extra data", at_);
        }
        return value;
    }

  private:
    [[noreturn]] void fail(const char* what, size_t at) const {
        const TextView before = TextView(text_).substr(0, at);
        const auto line = std::count(before.begin(), before.end(), U'\n') + 1;
        const size_t start = before.rfind(U'\n');
        const size_t column = start == TextView::npos ? at + 1 : at - start;
        throw Json::Error(std::string(what) + ": line " + std::to_string(line) + " column " +
                          std::to_string(column) + " (char " + std::to_string(at) + ")");
    }

    char32_t peek() const { return at_ < text_.size() ? text_[at_] : U'\0'; }

    void skip_spaces() {
        while (peek() == U' ' || peek() == U'\t' || peek() == U'\n' || peek() == U'\r') {
            ++at_;
        }
    }

    bool take(TextView word) {
        if (TextView(text_).substr(at_, word.size()) != word) {
            return false;
        }
        at_ += word.size();
        return true;
    }

    Json parse_value(int depth) {
        if (depth > kDeepest) {
            fail("Too deep", at_);
        }
        const char32_t ch = peek();
        if (ch == U'"') {
            return parse_string();
        }
        if (ch == U'{') {
            return parse_object(depth);
        }
        if (ch == U'[') {
            return parse_array(depth);
        }
        if (take(U"null")) {
            return {};
        }
        if (take(U"true")) {
            return true;
        }
        if (take(U"false")) {
            return false;
        }
        return parse_number();
    }

    Json parse_number() {
        // Python writes and reads these too
        for (const TextView word : {U"NaN", U"Infinity", U"-Infinity"}) {
            if (take(word)) {
                return number(word);
            }
        }
        const size_t start = at_;
        size_t end = at_ + (peek() == U'-' ? 1U : 0U);
        const auto digits = [&] {
            const size_t from = end;
            while (end < text_.size() && text_[end] >= U'0' && text_[end] <= U'9') {
                ++end;
            }
            return end > from;
        };
        if (end < text_.size() && text_[end] == U'0') {
            ++end;
        } else if (!digits()) {
            fail("Expecting value", start);
        }
        size_t whole = end;
        if (end < text_.size() && text_[end] == U'.') {
            ++end;
            whole = digits() ? end : whole;
            end = whole;
        }
        if (end < text_.size() && (text_[end] == U'e' || text_[end] == U'E')) {
            ++end;
            if (end < text_.size() && (text_[end] == U'+' || text_[end] == U'-')) {
                ++end;
            }
            whole = digits() ? end : whole;
        }
        at_ = whole;
        return number(TextView(text_).substr(start, whole - start));
    }

    static Json number(TextView digits) {
        Json value;
        value.value_ = Json::Number{unicode::to_utf8(digits)};
        return value;
    }

    std::optional<char32_t> parse_hex(size_t at) const {
        char32_t value = 0;
        for (size_t i = at; i < at + 4; ++i) {
            const char32_t ch = i < text_.size() ? unicode::to_lower(text_[i]) : U' ';
            if (ch >= U'0' && ch <= U'9') {
                value = value * 16 + (ch - U'0');
            } else if (ch >= U'a' && ch <= U'f') {
                value = value * 16 + (ch - U'a' + 10);
            } else {
                return std::nullopt;
            }
        }
        return value;
    }

    char32_t parse_escape(size_t start) {
        const char32_t ch = peek();
        if (at_ >= text_.size()) {
            fail("Unterminated string starting at", start);
        }
        ++at_;
        static constexpr TextView kNames = U"\"\\/bfnrt";
        static constexpr TextView kValues = U"\"\\/\b\f\n\r\t";
        if (const size_t i = kNames.find(ch); i != TextView::npos) {
            return kValues[i];
        }
        if (ch != U'u') {
            fail("Invalid \\escape", at_ - 2);
        }
        const auto high = parse_hex(at_);
        if (!high) {
            fail("Invalid \\uXXXX escape", at_ - 1);
        }
        at_ += 4;
        if (*high >= 0xD800 && *high <= 0xDBFF && TextView(text_).substr(at_, 2) == U"\\u") {
            const auto low = parse_hex(at_ + 2);
            if (low && *low >= 0xDC00 && *low <= 0xDFFF) {
                at_ += 6;
                return 0x10000 + ((*high - 0xD800) << 10U) + (*low - 0xDC00);
            }
        }
        return *high;
    }

    Text parse_string() {
        const size_t start = at_++;
        Text out;
        while (true) {
            if (at_ >= text_.size()) {
                fail("Unterminated string starting at", start);
            }
            const char32_t ch = text_[at_];
            if (ch < 0x20) {
                fail("Invalid control character at", at_);
            }
            ++at_;
            if (ch == U'"') {
                return out;
            }
            out += ch == U'\\' ? parse_escape(start) : ch;
        }
    }

    Json parse_array(int depth) {
        Json::Array out;
        ++at_;
        skip_spaces();
        if (peek() == U']') {
            ++at_;
            return out;
        }
        while (true) {
            out.push_back(parse_value(depth + 1));
            skip_spaces();
            if (peek() == U']') {
                ++at_;
                return out;
            }
            if (peek() != U',') {
                fail("Expecting ',' delimiter", at_);
            }
            ++at_;
            skip_spaces();
        }
    }

    Json parse_object(int depth) {
        Json::Object out;
        ++at_;
        skip_spaces();
        if (peek() == U'}') {
            ++at_;
            return out;
        }
        while (true) {
            if (peek() != U'"') {
                fail("Expecting property name enclosed in double quotes", at_);
            }
            Text key = parse_string();
            skip_spaces();
            if (peek() != U':') {
                fail("Expecting ':' delimiter", at_);
            }
            ++at_;
            skip_spaces();
            Json value = parse_value(depth + 1);
            out.emplace_back(std::move(key), std::move(value));
            skip_spaces();
            if (peek() == U'}') {
                ++at_;
                return without_repeats(std::move(out));
            }
            if (peek() != U',') {
                fail("Expecting ',' delimiter", at_);
            }
            ++at_;
            skip_spaces();
        }
    }

    // The last value of a key counts, in the place of the first.
    static Json::Object without_repeats(Json::Object all) {
        std::vector<size_t> order(all.size());
        for (size_t i = 0; i < order.size(); ++i) {
            order[i] = i;
        }
        std::stable_sort(order.begin(), order.end(),
                         [&](size_t a, size_t b) { return all[a].first < all[b].first; });
        std::vector<bool> repeated(all.size());
        bool any = false;
        for (size_t i = 0; i < order.size();) {
            size_t last = i;
            while (last + 1 < order.size() && all[order[last + 1]].first == all[order[i]].first) {
                repeated[order[++last]] = any = true;
            }
            if (last > i) {
                all[order[i]].second = std::move(all[order[last]].second);
            }
            i = last + 1;
        }
        if (any) {
            Json::Object left;
            for (size_t i = 0; i < all.size(); ++i) {
                if (!repeated[i]) {
                    left.push_back(std::move(all[i]));
                }
            }
            return left;
        }
        return all;
    }

    Text text_;
    size_t at_ = 0;
};

Json Json::parse(ByteView data) {
    if (data.starts_with("\xEF\xBB\xBF")) {  // Windows Notepad may add it
        data.remove_prefix(3);
    }
    if (!unicode::is_utf8(data)) {
        throw Error("the file is not in UTF-8");
    }
    return JsonParser(unicode::from_utf8(data)).parse();
}

std::optional<int64_t> Json::integer() const {
    const auto* number = std::get_if<Number>(&value_);
    if (number == nullptr || number->digits.find_first_not_of("-0123456789") != std::string::npos) {
        return std::nullopt;
    }
    int64_t value = 0;
    const char* end = number->digits.data() + number->digits.size();
    if (std::from_chars(number->digits.data(), end, value).ec == std::errc::result_out_of_range) {
        return number->digits[0] == '-' ? std::numeric_limits<int64_t>::min()
                                        : std::numeric_limits<int64_t>::max();
    }
    return value;
}

const Json* Json::find(TextView key) const {
    const Object* all = object();
    if (all == nullptr) {
        return nullptr;
    }
    const auto it =
        std::find_if(all->begin(), all->end(), [&](const auto& item) { return item.first == key; });
    return it == all->end() ? nullptr : &it->second;
}

bool Json::is_unicode() const {
    const auto fine = [](const Text& text) { return std::none_of(text.begin(), text.end(), is_surrogate); };
    if (const Text* text = string()) {
        return fine(*text);
    }
    if (const Array* all = array()) {
        return std::all_of(all->begin(), all->end(), [](const Json& value) { return value.is_unicode(); });
    }
    if (const Object* all = object()) {
        return std::all_of(all->begin(), all->end(),
                           [&](const auto& item) { return fine(item.first) && item.second.is_unicode(); });
    }
    return true;
}

Bytes Json::dump(Layout layout) const {
    Bytes out;
    write(out, layout, !is_unicode(), 0);
    return out;
}

void Json::write(Bytes& out, Layout layout, bool ascii, size_t depth) const {
    const auto new_line = [&](size_t indent) {
        if (layout == Layout::lines) {
            out += '\n';
            out.append(indent, ' ');
        }
    };
    const auto list = [&](const auto& all, char open, char close, const auto& write_one) {
        out += open;
        bool first = true;
        for (const auto& item : all) {
            if (!first) {
                out += layout == Layout::lines ? "," : ", ";
            }
            first = false;
            new_line(depth + 1);
            write_one(item);
        }
        if (!all.empty()) {
            new_line(depth);
        }
        out += close;
    };
    if (const bool* value = boolean()) {
        out += *value ? "true" : "false";
    } else if (const auto* number = std::get_if<Number>(&value_)) {
        out += number->digits;
    } else if (const Text* text = string()) {
        write_string(out, *text, ascii);
    } else if (const Array* items = array()) {
        list(*items, '[', ']', [&](const Json& item) { item.write(out, layout, ascii, depth + 1); });
    } else if (const Object* pairs = object()) {
        list(*pairs, '{', '}', [&](const auto& item) {
            write_string(out, item.first, ascii);
            out += ": ";
            item.second.write(out, layout, ascii, depth + 1);
        });
    } else {
        out += "null";
    }
}

}  // namespace ded
