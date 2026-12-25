#include "input.h"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

#include "layout.h"
#include "unicode.h"

namespace ded {
namespace {

using std::chrono::milliseconds;

constexpr char kEscape = '\x1b';
constexpr ByteView kPasteEnd = "\x1b[201~";
constexpr size_t kLongestSequence = 64;

// Modifiers as xterm numbers them, less one
enum Modifier : unsigned { shift = 1, alt = 2, ctrl = 4 };

std::string prefix(unsigned modifiers) {
    std::string out;
    out += (modifiers & ctrl) != 0 ? "C-" : "";
    out += (modifiers & alt) != 0 ? "M-" : "";
    out += (modifiers & shift) != 0 ? "S-" : "";
    return out;
}

Event named(std::string name) {
    Event event;
    event.key = std::move(name);
    return event;
}

Event named(unsigned modifiers, const char* base) {
    return named(prefix(modifiers) + base);
}

Event typed(char32_t ch) {
    Event event = named(character_name(ch));
    event.character = ch;
    return event;
}

// A key with a letter: with Ctrl or Alt the layout does not matter.
Event letter(char32_t ch, unsigned modifiers) {
    if ((modifiers & (ctrl | alt)) == 0) {
        return typed(ch);
    }
    ch = layout::to_latin(ch);
    if (ch < 0x80 && unicode::is_upper(ch)) {
        ch = unicode::to_lower(ch);
        modifiers |= shift;
    }
    return named(prefix(modifiers) + character_name(ch));
}

const char* named_character(char32_t ch) {
    switch (ch) {
        case U'\r':
        case U'\n':
            return "Enter";
        case U'\t':
            return "Tab";
        case 0x1B:
            return "Esc";
        case 0x7F:
        case 0x08:
            return "Backspace";
        default:
            return nullptr;
    }
}

const char* by_letter(char last) {
    switch (last) {
        case 'A':
            return "Up";
        case 'B':
            return "Down";
        case 'C':
            return "Right";
        case 'D':
            return "Left";
        case 'E':
            return "Center";
        case 'F':
            return "End";
        case 'H':
            return "Home";
        case 'P':
            return "F1";
        case 'Q':
            return "F2";
        case 'R':
            return "F3";
        case 'S':
            return "F4";
        default:
            return nullptr;
    }
}

struct Numbered {
    int number;
    const char* name;
    unsigned modifiers = 0;
};

constexpr Numbered kNumbered[] = {
    {1, "Home"},
    {2, "Ins"},
    {3, "Del"},
    {4, "End"},
    {5, "PgUp"},
    {6, "PgDn"},
    {7, "Home"},
    {8, "End"},
    {11, "F1"},
    {12, "F2"},
    {13, "F3"},
    {14, "F4"},
    {15, "F5"},
    {17, "F6"},
    {18, "F7"},
    {19, "F8"},
    {20, "F9"},
    {21, "F10"},
    {23, "F11"},
    {24, "F12"},
    // The Linux console: Shift with a function key
    {25, "F1", shift},
    {26, "F2", shift},
    {28, "F3", shift},
    {29, "F4", shift},
    {31, "F5", shift},
    {32, "F6", shift},
    {33, "F7", shift},
    {34, "F8", shift},
};

// "1;5" -> {1, 5}. An empty number is -1; after ":" there are details that are not needed.
std::vector<int> numbers(ByteView text) {
    std::vector<int> out{-1};
    bool detail = false;
    for (const char c : text) {
        if (c == ';') {
            out.push_back(-1);
            detail = false;
        } else if (c == ':') {
            detail = true;
        } else if (c >= '0' && c <= '9' && !detail) {
            out.back() = std::min(std::max(out.back(), 0) * 10 + (c - '0'), 0x110000);
        }
    }
    return out;
}

unsigned modifiers_of(const std::vector<int>& values, size_t at) {
    return values.size() > at && values[at] > 1 ? static_cast<unsigned>(values[at] - 1) & 7U : 0U;
}

// A key given by its code point: CSI 97;5u and CSI 27;5;97~
Event by_code(int code, unsigned modifiers) {
    const auto ch = static_cast<char32_t>(code);
    if (const char* name = named_character(ch)) {
        return named(modifiers, name);
    }
    if (code < 0x20 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF) ||
        (code >= 57344 && code <= 63743)) {
        return named("Unknown");
    }
    if (ch == U' ' && modifiers != 0) {
        return modifiers == shift ? typed(ch) : named(modifiers, "Space");
    }
    if (modifiers == shift && unicode::is_lower(ch)) {
        return typed(unicode::to_upper(ch));
    }
    return letter(ch, modifiers);
}

Event decide(ByteView parameters, char last) {
    const std::vector<int> values = numbers(parameters);
    const unsigned modifiers = modifiers_of(values, 1);
    if (last == '~' || last == '$' || last == '^' || last == '@') {
        if (last == '~' && values[0] == 27 && values.size() == 3) {
            return by_code(values[2], modifiers);
        }
        // rxvt shows the modifiers by the last character
        const unsigned extra = last == '$' ? shift : last == '^' ? ctrl : last == '@' ? ctrl | shift : 0U;
        for (const Numbered& key : kNumbered) {
            if (key.number == values[0]) {
                return named(modifiers | extra | key.modifiers, key.name);
            }
        }
        return named("Unknown");
    }
    if (last == 'u') {
        return by_code(values[0], modifiers);
    }
    if (last == 'Z') {
        return named(modifiers | shift, "Tab");
    }
    if (last >= 'a' && last <= 'd') {
        return named(shift, by_letter(static_cast<char>(last - 'a' + 'A')));  // rxvt
    }
    const char* name = by_letter(last);
    return name != nullptr ? named(modifiers, name) : named("Unknown");
}

// After ESC O. The numbers on the right side of the keyboard come this way in some terminals.
Event decide_o(ByteView parameters, char last) {
    const std::vector<int> values = numbers(parameters);
    const unsigned modifiers = modifiers_of(values, values.size() - 1);
    if (last >= 'a' && last <= 'd') {
        return named(modifiers | ctrl, by_letter(static_cast<char>(last - 'a' + 'A')));
    }
    if (last == 'M') {
        return named(modifiers, "Enter");
    }
    if (last >= 'j' && last <= 'y') {
        return typed(static_cast<char32_t>(last - 0x40));
    }
    if (last == 'X') {
        return typed(U'=');
    }
    const char* name = by_letter(last);
    return name != nullptr ? named(modifiers, name) : named("Unknown");
}

size_t character_size(char lead) {
    const auto byte = static_cast<unsigned char>(lead);
    return byte < 0xC2 ? 1 : byte < 0xE0 ? 2 : byte < 0xF0 ? 3 : byte < 0xF5 ? 4 : 1;
}

Text clean_paste(ByteView data) {
    Text text = unicode::from_utf8(data);
    Text out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == U'\r') {
            out.push_back(U'\n');
            i += i + 1 < text.size() && text[i + 1] == U'\n' ? 1 : 0;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

}  // namespace

std::string character_name(char32_t ch) {
    std::string out;
    unicode::append_utf8(out, ch);
    return out;
}

void InputParser::feed(ByteView data) {
    if (at_ != 0) {
        data_.erase(0, at_);
        at_ = 0;
    }
    data_ += data;
    final_ = false;
}

std::optional<milliseconds> InputParser::patience() const {
    if (pasting_) {
        return milliseconds(3000);  // over a slow connection a paste comes in pieces
    }
    if (left().empty()) {
        return std::nullopt;
    }
    return milliseconds(left()[0] == kEscape ? 30 : 500);
}

void InputParser::give_up() {
    final_ = true;
}

std::optional<Event> InputParser::next() {
    std::optional<Event> event = parse();
    if (left().empty()) {
        data_.clear();
        at_ = 0;
        final_ = final_ && pasting_;
    }
    return event;
}

std::optional<Event> InputParser::parse() {
    if (pasting_) {
        return parse_paste();
    }
    while (!left().empty()) {
        if (left()[0] == kEscape) {
            return parse_escape();
        }
        const size_t start = at_;
        std::optional<Event> event = parse_character();
        if (event || at_ == start) {
            return event;
        }
    }
    return std::nullopt;
}

// Nothing: the character has not arrived in full, or a byte that is not a part of one was skipped.
std::optional<Event> InputParser::parse_character() {
    const ByteView data = left();
    const char first = data[0];
    const auto byte = static_cast<unsigned char>(first);
    if (byte < 0x80) {
        ++at_;
        if (byte == 0x08 && ctrl_backspace_) {
            return named("C-Backspace");
        }
        if (const char* name = named_character(byte)) {
            return named(name);
        }
        if (byte == 0) {
            return named("C-Space");
        }
        if (byte < 0x20) {
            return named(std::string("C-") + static_cast<char>(byte < 0x1B ? byte + 0x60 : byte + 0x40));
        }
        return typed(byte);
    }
    const size_t size = character_size(first);
    if (data.size() < size && !final_ && size > 1) {
        return std::nullopt;
    }
    const Text text = unicode::from_utf8(data.substr(0, size));
    if (text.size() == 1 && size > 1 && data.size() >= size) {
        at_ += size;
        return typed(text[0]);
    }
    ++at_;  // not UTF-8: nothing that could be typed
    return std::nullopt;
}

std::optional<Event> InputParser::parse_escape() {
    const ByteView data = left();
    if (data.size() == 1) {
        if (!final_) {
            return std::nullopt;
        }
        ++at_;
        return named("Esc");
    }
    if (data[1] == kEscape) {
        ++at_;  // two presses, for example Esc and then Alt+X while the editor was busy
        return named("Esc");
    }
    if (data[1] == '[' || data[1] == 'O') {
        return parse_sequence();
    }
    // Alt with a key comes as ESC and the key
    const size_t start = at_;
    ++at_;
    std::optional<Event> event = parse_character();
    if (!event) {
        if (at_ > start + 1) {
            return named("Esc");  // what followed was not a character
        }
        at_ = start;
        return std::nullopt;
    }
    if (event->character != 0) {
        return letter(event->character, alt);
    }
    if (event->key.starts_with("C-")) {
        return named("C-M-" + event->key.substr(2));
    }
    return named("M-" + event->key);
}

std::optional<Event> InputParser::parse_sequence() {
    const ByteView data = left();
    const bool csi = data[1] == '[';
    if (data.size() == 2) {
        if (!final_) {
            return std::nullopt;
        }
        at_ += 2;
        return csi ? named("M-[") : letter(U'O', alt);
    }
    if (csi && data[2] == '[') {  // F1..F5 of the Linux console
        if (data.size() == 3 && !final_) {
            return std::nullopt;
        }
        at_ += std::min<size_t>(data.size(), 4);
        const char last = data.size() > 3 ? data[3] : '\0';
        return last >= 'A' && last <= 'E' ? named(std::string("F") + static_cast<char>(last - 'A' + '1'))
                                          : named("Unknown");
    }
    if (csi && data[2] == 'M') {  // the old way to report the mouse: three bytes
        if (data.size() < 6 && !final_) {
            return std::nullopt;
        }
        at_ += std::min<size_t>(data.size(), 6);
        if (data.size() < 6) {
            return named("Unknown");
        }
        std::string parameters;
        for (size_t i = 3; i < 6; ++i) {
            const int value = static_cast<unsigned char>(data[i]) - 32;
            parameters += (i == 3 ? "" : ";") + std::to_string(value);
        }
        return parse_mouse(parameters, 'M');
    }
    for (size_t i = 2; i < std::min(data.size(), kLongestSequence); ++i) {
        const char c = data[i];
        const bool rxvt_shift = c == '$' && csi && i > 2;
        if ((c >= '\x40' && c <= '\x7e') || rxvt_shift) {
            const Bytes parameters(data.substr(2, i - 2));
            at_ += i + 1;
            if (!csi) {
                return decide_o(parameters, c);
            }
            if (c == '~' && parameters == "200") {
                pasting_ = true;
                searched_ = 0;
                return parse_paste();
            }
            if (parameters.starts_with('<')) {
                return parse_mouse(ByteView(parameters).substr(1), c);
            }
            if (!parameters.empty() &&
                (parameters[0] == '?' || parameters[0] == '>' || parameters[0] == '=')) {
                return named("Unknown");  // an answer of the terminal
            }
            return decide(parameters, c);
        }
        if (c < '\x20' || c > '\x3f') {  // this cannot be inside: something else has started
            at_ += i;
            return named("Unknown");
        }
    }
    if (data.size() < kLongestSequence && !final_) {
        return std::nullopt;
    }
    at_ += std::min(data.size(), kLongestSequence);
    return named("Unknown");
}

std::optional<Event> InputParser::parse_mouse(ByteView parameters, char last) {
    const std::vector<int> values = numbers(parameters);
    if (values.size() < 3 || (last != 'M' && last != 'm')) {
        return named("Unknown");
    }
    const auto code = static_cast<unsigned>(std::max(values[0], 0));
    Event event;
    event.kind = Event::Kind::mouse;
    Mouse& mouse = event.mouse;
    mouse.col = std::max(values[1] - 1, 0);
    mouse.row = std::max(values[2] - 1, 0);
    mouse.shift = (code & 4U) != 0;
    const unsigned button = code & 3U;
    if ((code & 128U) != 0 || ((code & 64U) != 0 && button > 1)) {
        return named("Unknown");  // more buttons, the wheel to the side
    }
    if ((code & 64U) != 0) {
        mouse.button = 0;
        mouse.action = button == 0 ? Mouse::Action::wheel_up : Mouse::Action::wheel_down;
        return event;
    }
    mouse.button = button == 3 ? 0 : static_cast<int>(button) + 1;
    if ((code & 32U) != 0) {
        if (mouse.button == 0) {
            return named("Unknown");  // moved without a button
        }
        mouse.action = Mouse::Action::drag;
    } else {
        mouse.action = last == 'm' || button == 3 ? Mouse::Action::release : Mouse::Action::press;
    }
    return event;
}

std::optional<Event> InputParser::parse_paste() {
    const ByteView data = left();
    const size_t from = searched_ > kPasteEnd.size() ? searched_ - kPasteEnd.size() : 0;
    const size_t end = data.find(kPasteEnd, from);
    if (end == ByteView::npos && !final_) {
        searched_ = data.size();
        return std::nullopt;
    }
    Event event;
    event.kind = Event::Kind::paste;
    event.text = clean_paste(data.substr(0, end));
    at_ += end == ByteView::npos ? data.size() : end + kPasteEnd.size();
    pasting_ = false;
    final_ = false;
    return event;
}

}  // namespace ded
