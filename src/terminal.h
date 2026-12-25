// The terminal of the system: raw input, size, and putting everything back at the end.
#pragma once

#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "input.h"
#include "screen.h"

namespace ded {

enum class ColorDepth { mono = 0, basic = 8, full = 256 };
enum class CursorShape { terminal, block, blink_block, underline, bar };

// What a terminal can do is told by its name; no database of terminals is needed.
struct TerminalKind {
    ColorDepth colors = ColorDepth::basic;
    bool linux_console = false;  // no second screen, other commands for the cursor
    bool dumb = false;           // cannot move the cursor

    static TerminalKind from_environment(const std::function<const char*(const char*)>& get);
};

Bytes enter_sequence(const TerminalKind& kind);
Bytes leave_sequence(const TerminalKind& kind);
Bytes mouse_sequence(bool on);
Bytes cursor_sequence(const TerminalKind& kind, CursorShape shape);

class Terminal {
  public:
    // Throws std::runtime_error if there is no terminal, or it can do too little.
    static std::unique_ptr<Terminal> open();
    Terminal() = default;
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;
    // Leaves the terminal as it was.
    virtual ~Terminal() = default;

    struct Input {
        Bytes data;
        bool resized = false;  // or the program was stopped and continued: draw everything
        bool stop = false;
    };
    // Wait for input. A negative timeout is endless.
    virtual Input read(std::chrono::milliseconds timeout) = 0;
    virtual void write(ByteView data) = 0;
    virtual ScreenSize size() const = 0;
    // The signal that has asked to stop, or 0.
    virtual int stop_signal() const { return 0; }

    const TerminalKind& kind() const { return kind_; }
    bool sends_ctrl_backspace() const { return sends_ctrl_backspace_; }

  protected:
    TerminalKind kind_;
    bool sends_ctrl_backspace_ = false;
};

// Reads events from a terminal, and plays keys of a macro in between.
class Keyboard {
  public:
    explicit Keyboard(Terminal& terminal) : terminal_(terminal), parser_(terminal.sends_ctrl_backspace()) {}

    // Nothing: the time is over. A negative timeout is endless.
    std::optional<Event> read(std::chrono::milliseconds timeout = std::chrono::milliseconds(-1));

    // Keys pressed while a macro plays wait for its end.
    void play(const std::vector<Event>& events, int times = 1);
    bool playing() const { return !macro_.empty() && left_ > 0; }
    // Was Esc pressed while a macro plays?
    bool interrupted();
    void stop_macro() { left_ = 0; }

    // Gets every key and paste that was read; for recording a macro.
    std::function<void(const Event&)> on_event;

  private:
    std::optional<Event> read_terminal(std::chrono::milliseconds timeout);

    Terminal& terminal_;
    InputParser parser_;
    std::vector<Event> macro_;
    size_t next_ = 0;  // in the macro
    int left_ = 0;     // how many times it still plays, with this one
    std::deque<Event> waiting_;
};

}  // namespace ded
