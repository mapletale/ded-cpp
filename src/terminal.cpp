#include "terminal.h"

#include <algorithm>
#include <string_view>

namespace ded {
namespace {
using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;
}  // namespace

TerminalKind TerminalKind::from_environment(const std::function<const char*(const char*)>& get) {
    const auto value = [&](const char* name) {
        const char* text = get(name);
        return std::string_view(text != nullptr ? text : "");
    };
    const std::string_view name = value("TERM");
    const auto starts = [&](std::initializer_list<std::string_view> starts_with) {
        return std::any_of(starts_with.begin(), starts_with.end(),
                           [&](std::string_view start) { return name.starts_with(start); });
    };
    TerminalKind kind;
    kind.linux_console = name.starts_with("linux");
    kind.dumb = name.empty() || name == "dumb" || name == "unknown";
    if (name.find("256") != std::string_view::npos || name.find("direct") != std::string_view::npos ||
        value("COLORTERM") == "truecolor" || value("COLORTERM") == "24bit" ||
        starts({"alacritty", "foot", "xterm-kitty", "xterm-ghostty", "wezterm", "contour"})) {
        kind.colors = ColorDepth::full;
    } else if (starts({"vt", "xterm-mono"}) || name.ends_with("-m") || name.ends_with("-mono")) {
        kind.colors = ColorDepth::mono;
    }
    return kind;
}

Bytes enter_sequence(const TerminalKind& kind) {
    // The second screen, no wrapping at the edge, pastes marked as such
    return Bytes(kind.linux_console ? "" : "\x1b[?1049h") + "\x1b[?7l\x1b[?2004h\x1b[?1l\x1b>";
}

Bytes leave_sequence(const TerminalKind& kind) {
    Bytes out = mouse_sequence(false) + "\x1b[?2004l" + cursor_sequence(kind, CursorShape::terminal) +
                "\x1b[?2026l\x1b[0m\x1b[?7h\x1b[?25h";
    // Without a second screen do not leave the windows behind
    return out + (kind.linux_console ? "\x1b[H\x1b[2J" : "\x1b[?1049l");
}

Bytes mouse_sequence(bool on) {
    return on ? "\x1b[?1000h\x1b[?1002h\x1b[?1006h" : "\x1b[?1006l\x1b[?1002l\x1b[?1000l";
}

Bytes cursor_sequence(const TerminalKind& kind, CursorShape shape) {
    if (kind.linux_console) {
        switch (shape) {
            case CursorShape::terminal:
                return "\x1b[?0c";
            case CursorShape::block:
            case CursorShape::blink_block:
                return "\x1b[?8c";
            case CursorShape::underline:
            case CursorShape::bar:
                return "\x1b[?2c";
        }
    }
    switch (shape) {
        case CursorShape::terminal:
            return "\x1b[0 q";
        case CursorShape::blink_block:
            return "\x1b[1 q";
        case CursorShape::block:
            return "\x1b[2 q";
        case CursorShape::underline:
            return "\x1b[4 q";
        case CursorShape::bar:
            return "\x1b[6 q";
    }
    return {};
}

std::optional<Event> Keyboard::read(milliseconds timeout) {
    std::optional<Event> event;
    if (playing()) {
        event = macro_[next_++];
        if (next_ == macro_.size()) {
            next_ = 0;
            --left_;
        }
        return event;
    }
    if (!waiting_.empty()) {
        event = std::move(waiting_.front());
        waiting_.pop_front();
    } else {
        event = read_terminal(timeout);
    }
    if (event && on_event && (event->kind == Event::Kind::key || event->kind == Event::Kind::paste)) {
        on_event(*event);
    }
    return event;
}

std::optional<Event> Keyboard::read_terminal(milliseconds timeout) {
    const auto end = Clock::now() + timeout;
    while (true) {
        if (auto event = parser_.next()) {
            return event;
        }
        // The rest of a sequence is waited for even when the caller has no time
        const auto patience = parser_.patience();
        milliseconds wait = timeout;
        if (patience) {
            wait = *patience;
        } else if (timeout.count() > 0) {
            wait = std::max(milliseconds(0), std::chrono::ceil<milliseconds>(end - Clock::now()));
        }
        Terminal::Input input = terminal_.read(wait);
        parser_.feed(input.data);
        if (input.stop || input.resized) {
            Event event;
            event.kind = input.stop ? Event::Kind::stop : Event::Kind::resize;
            return event;
        }
        if (!input.data.empty()) {
            continue;
        }
        if (patience) {
            parser_.give_up();
        } else if (timeout.count() >= 0 && Clock::now() >= end) {
            return std::nullopt;
        }
    }
}

void Keyboard::play(const std::vector<Event>& events, int times) {
    macro_ = events;
    next_ = 0;
    left_ = times;
}

bool Keyboard::interrupted() {
    auto event = read_terminal(milliseconds(0));
    if (!event) {
        return false;
    }
    if (event->kind == Event::Kind::key && event->key == "Esc") {
        return true;
    }
    const bool stop = event->kind == Event::Kind::stop;
    waiting_.push_back(std::move(*event));
    return stop;
}

}  // namespace ded
