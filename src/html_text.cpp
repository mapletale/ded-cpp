#include "html_text.h"

#include <algorithm>
#include <cstdint>
#include <optional>

#include "textutil.h"
#include "unicode.h"

namespace ded::html {
namespace {

struct NamedCharacter {
    std::string_view name;  // with ";" where it is required
    char32_t first;
    char32_t second = 0;
};
#include "html_entities.inc"

// What browsers show for the numbers 0x80-0x9F
constexpr char32_t kWindows1252[] = {0x20AC, 0x81,   0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
                                     0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D,   0x017D, 0x8F,
                                     0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                                     0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D,   0x017E, 0x0178};

constexpr size_t kLongestName = 32;

bool is_ascii_letter(char32_t ch) {
    return (ch >= U'a' && ch <= U'z') || (ch >= U'A' && ch <= U'Z');
}
bool is_ascii_digit(char32_t ch) {
    return ch >= U'0' && ch <= U'9';
}
int hex_value(char32_t ch) {
    return is_ascii_digit(ch)           ? static_cast<int>(ch - U'0')
           : (ch >= U'a' && ch <= U'f') ? static_cast<int>(ch - U'a') + 10
           : (ch >= U'A' && ch <= U'F') ? static_cast<int>(ch - U'A') + 10
                                        : -1;
}
bool is_space(char32_t ch) {
    return ch == U' ' || ch == U'\t' || ch == U'\n' || ch == U'\r' || ch == U'\f';
}
bool is_quote(char32_t ch) {
    return ch == U'"' || ch == U'\'';
}

std::optional<Text> named(TextView name) {
    if (name.size() > kLongestName + 1) {
        return std::nullopt;
    }
    const Bytes key = unicode::to_utf8(name);
    const auto* const found =
        std::lower_bound(std::begin(kNamedCharacters), std::end(kNamedCharacters), key,
                         [](const NamedCharacter& one, const Bytes& wanted) { return one.name < wanted; });
    if (found == std::end(kNamedCharacters) || found->name != key) {
        return std::nullopt;
    }
    return found->second != 0 ? Text{found->first, found->second} : Text{found->first};
}

void add_numbered(Text& out, uint32_t number) {
    if (number == 0 || number > 0x10FFFF || (number >= 0xD800 && number <= 0xDFFF)) {
        out += U'\uFFFD';
    } else if (number >= 0x80 && number <= 0x9F) {
        out += kWindows1252[number - 0x80];
    } else if (number == U'\r' || number == U'\t' || number == U'\n' || number == U'\f' ||
               (number >= 0x20 && number != 0x7F && (number < 0xFDD0 || number > 0xFDEF) &&
                (number & 0xFFFE) != 0xFFFE)) {
        out += static_cast<char32_t>(number);
    }
}

// The reference at "&", or "&" itself. Returns the place after it.
size_t add_reference(Text& out, TextView text, size_t at) {
    size_t i = at + 1;
    if (i < text.size() && text[i] == U'#') {
        const bool hex = i + 1 < text.size() && (text[i + 1] == U'x' || text[i + 1] == U'X');
        i += hex ? 2 : 1;
        const size_t digits = i;
        uint32_t number = 0;
        for (; i < text.size() && (hex ? hex_value(text[i]) >= 0 : is_ascii_digit(text[i])); ++i) {
            number = std::min<uint32_t>(number * (hex ? 16 : 10) + static_cast<uint32_t>(hex_value(text[i])),
                                        0x110000);
        }
        if (i > digits) {
            add_numbered(out, number);
            return i < text.size() && text[i] == U';' ? i + 1 : i;
        }
        out += U'&';
        return at + 1;
    }
    while (i < text.size() && i - at <= kLongestName &&
           TextView(U"\t\n\f <&#;").find(text[i]) == TextView::npos) {
        ++i;
    }
    if (i == at + 1) {
        out += U'&';
        return i;
    }
    if (i < text.size() && text[i] == U';') {
        ++i;
    }
    const TextView name = text.substr(at + 1, i - at - 1);
    // The longest name that is known: "&notit;" is "¬it;"
    for (size_t length = name.size(); length > 1 || length == name.size(); --length) {
        if (const auto found = named(name.substr(0, length))) {
            out += *found;
            out += name.substr(length);
            return i;
        }
        if (length <= 1) {
            break;
        }
    }
    out += U'&';
    out += name;
    return i;
}

// In a link "&copy=1" is not a sign
Text unescape_attribute(TextView value) {
    Text out;
    for (size_t i = 0; i < value.size();) {
        if (value[i] != U'&') {
            out += value[i++];
            continue;
        }
        size_t end = i + 1;
        if (end < value.size() && value[end] == U'#') {
            const size_t next = add_reference(out, value, i);
            i = next;
            continue;
        }
        while (end < value.size() &&
               (is_ascii_letter(value[end]) || (end > i + 1 && is_ascii_digit(value[end])))) {
            ++end;
        }
        if (end > i + 1 && end < value.size() && value[end] == U';') {
            ++end;
        }
        const bool is_parameter = end < value.size() && value[end] == U'=' && value[end - 1] != U';';
        const auto found = is_parameter ? std::nullopt : named(value.substr(i + 1, end - i - 1));
        out += found ? *found : Text(value.substr(i, end - i));
        i = end;
    }
    return out;
}

class Parser {
  public:
    Parser(TextView page, const Handler& handler) : page_(page), handler_(handler) {}
    void run();

  private:
    char32_t at(size_t i) const { return i < page_.size() ? page_[i] : 0; }
    bool starts(size_t i, TextView what) const {
        return page_.substr(std::min(i, page_.size())).starts_with(what);
    }
    // After ">" of the tag whose name starts at i, or npos
    size_t tag_end(size_t i) const;
    size_t name_end(size_t i) const;
    size_t skip_between(size_t i) const;
    size_t start_tag(size_t i);
    size_t markup(size_t i);
    size_t raw_text(size_t i);
    size_t after(size_t i, TextView what) const {
        const size_t found = page_.find(what, i);
        return found == TextView::npos ? TextView::npos : found + what.size();
    }
    size_t comment_end(size_t i) const;

    TextView page_;
    const Handler& handler_;
    Text raw_;  // the element whose content has no tags: "script"
};

size_t Parser::name_end(size_t i) const {
    while (i < page_.size() && !is_space(page_[i]) && page_[i] != U'/' && page_[i] != U'>') {
        ++i;
    }
    return i;
}

struct Parts {
    size_t name_end = 0;
    size_t value_begin = 0;
    size_t value_end = 0;
    size_t end = 0;
    bool has_value = false;
};

// An attribute; there must be one at i.
Parts attribute_at(TextView page, size_t i) {
    Parts out;
    ++i;
    while (i < page.size() && !is_space(page[i]) && page[i] != U'/' && page[i] != U'=' && page[i] != U'>') {
        ++i;
    }
    out.name_end = out.end = i;
    while (i < page.size() && is_space(page[i])) {
        ++i;
    }
    if (i >= page.size() || page[i] != U'=') {
        return out;
    }
    ++i;
    while (i < page.size() && is_space(page[i])) {
        ++i;
    }
    if (i < page.size() && is_quote(page[i])) {
        const size_t close = page.find(page[i], i + 1);
        if (close == TextView::npos) {
            return out;
        }
        out.value_begin = i + 1;
        out.value_end = close;
        out.end = close + 1;
    } else {
        out.value_begin = i;
        while (i < page.size() && !is_space(page[i]) && page[i] != U'>') {
            ++i;
        }
        out.value_end = out.end = i;
    }
    out.has_value = true;
    return out;
}

bool is_attribute_start(TextView page, size_t i) {
    if (i >= page.size() || i == 0) {
        return false;
    }
    const char32_t before = page[i - 1];
    return (is_quote(before) || is_space(before) || before == U'/') && !is_space(page[i]) &&
           page[i] != U'/' && page[i] != U'>';
}

size_t Parser::tag_end(size_t i) const {
    const auto skip = [&](size_t from) {
        while (from < page_.size() && (is_space(page_[from]) || page_[from] == U'/')) {
            ++from;
        }
        return from;
    };
    i = skip(name_end(i));
    while (is_attribute_start(page_, i)) {
        i = skip(attribute_at(page_, i).end);
    }
    return at(i) == U'>' && i < page_.size() ? i + 1 : TextView::npos;
}

// Spaces, and "/" that is not a part of "/>"
size_t Parser::skip_between(size_t i) const {
    while (i < page_.size() && (is_space(page_[i]) || (page_[i] == U'/' && at(i + 1) != U'>'))) {
        ++i;
    }
    return i;
}

size_t Parser::start_tag(size_t i) {
    const size_t end = tag_end(i + 1);
    if (end == TextView::npos) {
        return end;
    }
    const size_t name = name_end(i + 1);
    const Text tag = unicode::lower(page_.substr(i + 1, name - i - 1));
    std::vector<Attribute> attributes;
    size_t k = skip_between(name);
    while (k < end && is_attribute_start(page_, k)) {
        const Parts parts = attribute_at(page_, k);
        attributes.push_back({unicode::lower(page_.substr(k, parts.name_end - k)),
                              parts.has_value ? unescape_attribute(page_.substr(
                                                    parts.value_begin, parts.value_end - parts.value_begin))
                                              : Text()});
        k = skip_between(parts.end);
    }
    const TextView rest = textutil::strip(page_.substr(k, end - k));
    if (rest != U">" && rest != U"/>") {
        handler_.text(Text(page_.substr(i, end - i)));
        return end;
    }
    const bool is_complete = rest == U"/>";
    handler_.start(tag, attributes, is_complete);
    if (!is_complete) {
        for (const TextView raw : {U"script", U"style", U"xmp", U"iframe", U"noembed", U"noframes",
                                   U"plaintext", U"textarea", U"title"}) {
            if (tag == raw) {
                raw_ = tag;
            }
        }
    }
    return end;
}

size_t Parser::comment_end(size_t i) const {
    if (at(i) == U'>') {
        return i + 1;
    }
    if (starts(i, U"->")) {
        return i + 2;
    }
    return std::min(after(i, U"-->"), after(i, U"--!>"));
}

// At "<". Returns the place after the markup, or npos if it has no end.
size_t Parser::markup(size_t i) {
    if (is_ascii_letter(at(i + 1))) {
        return start_tag(i);
    }
    if (starts(i, U"</")) {
        if (!is_ascii_letter(at(i + 2))) {
            if (i + 2 == page_.size()) {
                handler_.text(U"</");
            }
            return after(i + 2, U">");
        }
        const size_t end = tag_end(i + 2);
        if (end != TextView::npos) {
            handler_.end(unicode::lower(page_.substr(i + 2, name_end(i + 2) - i - 2)));
        }
        return end;
    }
    if (starts(i, U"<!--")) {
        return comment_end(i + 4);
    }
    if (starts(i, U"<![CDATA[")) {
        return after(i + 9, U"]]>");
    }
    if (starts(i, U"<?") || starts(i, U"<!")) {
        return after(i + 2, U">");
    }
    handler_.text(U"<");
    return i + 1;
}

// Up to "</script"
size_t Parser::raw_text(size_t i) {
    size_t end = i;
    while (raw_ != U"plaintext" && end < page_.size()) {
        end = page_.find(U"</", end);
        if (end == TextView::npos) {
            break;
        }
        const size_t close = end + 2 + raw_.size();
        const TextView name = page_.substr(end + 2, raw_.size());
        const bool same = std::equal(
            name.begin(), name.end(), raw_.begin(), raw_.end(),
            [](char32_t x, char32_t y) { return x == y || (x >= U'A' && x <= U'Z' && x + 32 == y); });
        if (same && close < page_.size() &&
            (is_space(page_[close]) || page_[close] == U'/' || page_[close] == U'>')) {
            break;
        }
        ++end;
    }
    end = raw_ == U"plaintext" ? page_.size() : std::min(end, page_.size());
    if (end > i) {
        const TextView text = page_.substr(i, end - i);
        handler_.text(raw_ == U"textarea" || raw_ == U"title" ? unescape(text) : Text(text));
    }
    if (end < page_.size()) {
        const size_t next = markup(end);  // the end tag
        if (next != TextView::npos) {
            raw_.clear();
        }
        return next;
    }
    return end;
}

void Parser::run() {
    size_t i = 0;
    while (i < page_.size()) {
        if (!raw_.empty()) {
            i = raw_text(i);
            continue;
        }
        const size_t next = std::min(page_.find(U'<', i), page_.size());
        if (next > i) {
            handler_.text(unescape(page_.substr(i, next - i)));
        }
        i = next < page_.size() ? markup(next) : next;
    }
}

}  // namespace

Text unescape(TextView text) {
    Text out;
    for (size_t i = 0; i < text.size();) {
        const size_t next = std::min(text.find(U'&', i), text.size());
        out += text.substr(i, next - i);
        i = next < text.size() ? add_reference(out, text, next) : next;
    }
    return out;
}

Text escape(TextView text, bool quotes) {
    Text out;
    for (const char32_t ch : text) {
        switch (ch) {
            case U'&':
                out += U"&amp;";
                break;
            case U'<':
                out += U"&lt;";
                break;
            case U'>':
                out += U"&gt;";
                break;
            case U'"':
                out += quotes ? TextView(U"&quot;") : TextView(U"\"");
                break;
            case U'\'':
                out += quotes ? TextView(U"&#x27;") : TextView(U"'");
                break;
            default:
                out += ch;
        }
    }
    return out;
}

void parse(TextView page, const Handler& handler) {
    Parser(page, handler).run();
}

}  // namespace ded::html
