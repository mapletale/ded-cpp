// What a terminal sends when keys are pressed, taken apart into keys with readable names.
#pragma once

#include <chrono>
#include <deque>
#include <optional>
#include <string>

#include "bytes.h"

namespace ded {

struct Mouse {
    enum class Action { press, release, drag, wheel_up, wheel_down };
    Action action = Action::press;
    int button = 1;  // 1 left, 2 middle, 3 right; 0 for the wheel or if it is not known
    int row = 0;     // from 0
    int col = 0;
    bool shift = false;
    bool operator==(const Mouse&) const = default;
};

struct Event {
    enum class Kind {
        key,
        paste,
        mouse,
        resize,
        stop,  // the terminal is gone or the system asks the program to end: save everything now
    };
    Kind kind = Kind::key;
    // "a", "Я", "Enter", "Tab", "Backspace", "Esc", "C-s", "M-x", "F1", "S-F7", "C-Left", "M-S-Up".
    // The names are the same as in keys.json and in macros of the original ded. The order of the
    // prefixes is C-, M-, S-. "Unknown": a key that has no name.
    std::string key;
    char32_t character = 0;  // of a key that types one
    Text text;               // of a paste, with \n at the ends of lines
    Mouse mouse;
};

class InputParser {
  public:
    // ctrl_backspace: this terminal sends 0x08 for Ctrl+Backspace, not for Backspace.
    explicit InputParser(bool ctrl_backspace = false) : ctrl_backspace_(ctrl_backspace) {}

    void feed(ByteView data);
    // The next event, if it has arrived in full.
    std::optional<Event> next();
    // There is the start of something. If no more input comes for this long, call give_up().
    std::optional<std::chrono::milliseconds> patience() const;
    // Take the start for what it looks like now: a lone ESC is the Esc key.
    void give_up();

  private:
    std::optional<Event> parse();
    std::optional<Event> parse_escape();
    std::optional<Event> parse_sequence();
    std::optional<Event> parse_paste();
    std::optional<Event> parse_mouse(ByteView parameters, char last);
    std::optional<Event> parse_character();
    ByteView left() const { return ByteView(data_).substr(at_); }

    Bytes data_;
    size_t at_ = 0;
    bool pasting_ = false;
    size_t searched_ = 0;  // this part of a paste was searched for the end already
    bool final_ = false;   // no more input will come
    bool ctrl_backspace_;
};

// The name of a key with a letter or a sign: 'x' with Alt is "M-x".
std::string character_name(char32_t ch);

}  // namespace ded
