// Shows what comes from the terminal. The tests in tests/interop run it in a real pseudo-terminal.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <exception>
#include <string>
#include <thread>

#include "terminal.h"
#include "themes.h"
#include "unicode.h"

using namespace ded;

namespace {

std::string describe(const Event& event) {
    if (event.kind == Event::Kind::paste) {
        return "paste:" + std::to_string(event.text.size()) + ":" +
               unicode::to_utf8(event.text.substr(0, 20));
    }
    if (event.kind == Event::Kind::mouse) {
        const Mouse& m = event.mouse;
        return "mouse:" + std::to_string(static_cast<int>(m.action)) + ":" + std::to_string(m.button) + ":" +
               std::to_string(m.row) + ":" + std::to_string(m.col);
    }
    return event.kind == Event::Kind::resize ? "resize" : "key:" + event.key;
}

int run() {
    int signal = 0;
    {
        const auto terminal = Terminal::open();
        Keyboard keys(*terminal);
        Screen screen(terminal->size());
        Palette palette;
        palette.apply("modern", terminal->kind().colors);
        terminal->write(mouse_sequence(true));
        terminal->write(cursor_sequence(terminal->kind(), CursorShape::bar));
        std::deque<std::string> lines;
        while (true) {
            const ScreenSize size = screen.size();
            screen.clear(palette[Role::text]);
            screen.fill(0, 0, size.cols, palette[Role::menu]);
            screen.put(0, 0,
                       U"ready Привет 日本 " +
                           unicode::from_utf8(std::to_string(size.rows) + "x" + std::to_string(size.cols)),
                       palette[Role::menu]);
            for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
                screen.put(i + 1, 0, unicode::from_utf8(lines[static_cast<size_t>(i)]), palette[Role::text]);
            }
            screen.set_cursor(Screen::Place{static_cast<int>(lines.size()), 3});
            terminal->write(screen.update());
            const auto event = keys.read();
            if (!event || event->kind == Event::Kind::stop) {
                signal = terminal->stop_signal();
                break;
            }
            if (event->key == "C-q") {
                break;
            }
            if (event->key == "C-x") {
                std::abort();
            }
            if (event->key == "C-w") {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
            if (event->kind == Event::Kind::resize) {
                screen.resize(terminal->size());
            }
            lines.push_back(describe(*event));
            while (static_cast<int>(lines.size()) > std::max(screen.size().rows - 2, 0)) {
                lines.pop_front();
            }
        }
        // Where the editor saves everything when the window is closed
        if (const char* path = std::getenv("TERMTOOL_SAVED")) {
            if (std::FILE* file = std::fopen(path, "wb")) {
                std::fputs("saved", file);
                std::fclose(file);
            }
        }
    }
    std::puts("bye");
    return signal != 0 ? 128 + signal : 0;
}

}  // namespace

int main() {
    try {
        return run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "termtool: %s\n", error.what());
        return 1;
    }
}
