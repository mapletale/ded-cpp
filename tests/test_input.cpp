#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "helpers.h"
#include "input.h"
#include "layout.h"
#include "terminal.h"

using namespace ded;

namespace {

std::string shown(const Event& event) {
    switch (event.kind) {
        case Event::Kind::key:
            return event.key;
        case Event::Kind::paste:
            return "paste(" + u8(event.text) + ")";
        case Event::Kind::resize:
            return "resize";
        case Event::Kind::stop:
            return "stop";
        case Event::Kind::mouse:
            break;
    }
    static const char* const kNames[] = {"press", "release", "drag", "up", "down"};
    const Mouse& m = event.mouse;
    return std::string(kNames[static_cast<int>(m.action)]) + std::to_string(m.button) + "@" +
           std::to_string(m.row) + "," + std::to_string(m.col) + (m.shift ? "S" : "");
}

std::string all_of(InputParser& parser) {
    std::string out;
    while (const auto event = parser.next()) {
        out += (out.empty() ? "" : " ") + shown(*event);
    }
    return out;
}

// All events of the input when it comes in parts of this size.
std::string events(ByteView input, size_t part = 1 << 20) {
    InputParser parser;
    std::string out;
    const auto add = [&](const std::string& more) { out += (out.empty() || more.empty() ? "" : " ") + more; };
    for (size_t at = 0; at < input.size(); at += part) {
        parser.feed(input.substr(at, part));
        add(all_of(parser));
    }
    while (parser.patience()) {
        parser.give_up();
        add(all_of(parser));
    }
    return out;
}

struct Example {
    ByteView input;
    const char* names;
};

const Example kExamples[] = {
    {"a", "a"},
    {"Яё", "Я ё"},
    {"日\xF0\x9F\x98\x80", "日 😀"},
    {"\r\n\t\x7F\x08", "Enter Enter Tab Backspace Backspace"},
    {"\x01\x13\x1A", "C-a C-s C-z"},
    {ByteView("\0\x1C\x1D\x1E\x1F", 5), "C-Space C-\\ C-] C-^ C-_"},
    {"\x1b", "Esc"},
    {"\x1b\x1b", "Esc Esc"},
    {"\x1b\x1bx", "Esc M-x"},
    {"\x87\x1b[A", "Up"},  // a byte that is not UTF-8 must not take the start of the next key with it
    {"\xD0\x1b[20~a", "F9 a"},
    {"\x1b\x87\x1b[B", "Esc Down"},
    {"\x1bx\x1bX", "M-x M-S-x"},
    {"\x1bч\x1bЧ", "M-x M-S-x"},  // the same key in the Russian layout
    {"\x1b.\x1bю\x1b-", "M-/ M-. M--"},
    {"\x1b\r\x1b\x7F\x1b\t", "M-Enter M-Backspace M-Tab"},
    {"\x1b\x13", "C-M-s"},
    {"\x1b[", "M-["},
    {"\x1bO", "M-S-o"},
    {"\x1b[A\x1b[B\x1b[C\x1b[D\x1b[H\x1b[F\x1b[E", "Up Down Right Left Home End Center"},
    {"\x1bOA\x1bOH\x1bOF", "Up Home End"},
    {"\x1bOP\x1bOQ\x1bOR\x1bOS", "F1 F2 F3 F4"},
    {"\x1bOM\x1bOk\x1bOp\x1bOX", "Enter + 0 ="},
    {"\x1b[1~\x1b[2~\x1b[3~\x1b[4~\x1b[5~\x1b[6~\x1b[7~\x1b[8~", "Home Ins Del End PgUp PgDn Home End"},
    {"\x1b[15~\x1b[17~\x1b[21~\x1b[23~\x1b[24~", "F5 F6 F10 F11 F12"},
    {"\x1b[1;2A\x1b[1;3B\x1b[1;4C\x1b[1;5D\x1b[1;6H\x1b[1;7F\x1b[1;8P",
     "S-Up M-Down M-S-Right C-Left C-S-Home C-M-End C-M-S-F1"},
    {"\x1b[3;5~\x1b[20;5~\x1b[18;2~", "C-Del C-F9 S-F7"},
    {"\x1b[1;65A", "Up"},  // Caps Lock
    {"\x1b[Z", "S-Tab"},
    {"\x1b[[A\x1b[[E\x1b[25~\x1b[34~", "F1 F5 S-F1 S-F8"},                      // the Linux console
    {"\x1b[a\x1b[3$\x1b[3^\x1b[3@\x1bOc", "S-Up S-Del C-Del C-S-Del C-Right"},  // rxvt
    {"\x1b[97;5u\x1b[13;2u\x1b[105;6u\x1b[32;5u\x1b[27u\x1b[1089;5u", "C-a S-Enter C-S-i C-Space Esc C-c"},
    {"\x1b[97;2u\x1b[1103u\x1b[57441u\x1b[97:65;5:1u", "A я Unknown C-a"},
    {"\x1b[27;5;9~\x1b[27;2;13~", "C-Tab S-Enter"},
    {"\x1b[<0;5;3M\x1b[<0;5;3m\x1b[<32;6;3M", "press1@2,4 release1@2,4 drag1@2,5"},
    {"\x1b[<4;1;1M\x1b[<2;300;200M\x1b[<64;1;1M\x1b[<65;1;1M",
     "press1@0,0S press3@199,299 up0@0,0 down0@0,0"},
    {"\x1b[<35;1;1M\x1b[<66;1;1M", "Unknown Unknown"},
    {"\x1b[M !!\x1b[M#!!", "press1@0,0 release0@0,0"},
    {"\x1b[I\x1b[O\x1b[?1;2c\x1b[9999~", "Unknown Unknown Unknown Unknown"},
    {"\x1b[200~один\r\nдва\rтри\nx\x1b[201~z", "paste(один\nдва\nтри\nx) z"},
    {"\x1b[200~\x1b[A\x1b[20\x1b[201~", "paste(\x1b[A\x1b[20)"},
    {"\x1b[200~\x1b[201~", "paste()"},
    {"\x1b[200~cut", "paste(cut)"},
    {"\x1b[1;5\x1b[A", "Unknown Up"},  // a sequence that was cut
    {"a\xFF\xD0z\xE0\x80", "a z"},     // not UTF-8
};

// A terminal that gives what a test has prepared.
class FakeTerminal final : public Terminal {
  public:
    Input read(std::chrono::milliseconds timeout) override {
        waits.push_back(timeout.count());
        if (inputs.empty()) {
            return {};
        }
        Input input = std::move(inputs.front());
        inputs.pop_front();
        return input;
    }
    void write(ByteView data) override { written += data; }
    ScreenSize size() const override { return {}; }
    std::deque<Input> inputs;
    std::vector<long long> waits;
    Bytes written;
};

constexpr std::chrono::milliseconds kNow{0};

}  // namespace

TEST_CASE("keys, the mouse and pastes") {
    for (const Example& example : kExamples) {
        CHECK(events(example.input) == example.names);
    }
}

TEST_CASE("input that comes in small parts") {
    for (const Example& example : kExamples) {
        for (const size_t part : {1, 2, 3, 5}) {
            CHECK(events(example.input, part) == example.names);
        }
    }
}

TEST_CASE("Windows tells Backspace from Ctrl+Backspace") {
    InputParser parser(true);
    parser.feed("\x7F\x08");
    CHECK(all_of(parser) == "Backspace C-Backspace");
}

TEST_CASE("only keys that type have a character") {
    InputParser parser;
    parser.feed("я\x01\x1bx ");
    CHECK(parser.next()->character == U'я');
    CHECK(parser.next()->character == 0);
    CHECK(parser.next()->character == 0);
    CHECK(parser.next()->character == U' ');
}

TEST_CASE("any input is taken apart to its end") {
    std::mt19937 random(5);
    static constexpr ByteView kHard = "\x1b\x1b\x1b[[O0127;<~MmuABCPRZ$^@:?x \xD0\x96\xFF\r\x7F";
    for (int i = 0; i < 20000; ++i) {
        Bytes input;
        for (auto count = random() % 12; count > 0; --count) {
            input += random() % 40 == 0 ? ByteView("\x1b[200~") : kHard.substr(random() % kHard.size(), 1);
        }
        InputParser parser;
        parser.feed(input);
        size_t count = 0;
        while (parser.next()) {
            ++count;
        }
        for (int tries = 0; parser.patience(); ++tries) {
            REQUIRE(tries < 20);
            parser.give_up();
            while (parser.next()) {
                ++count;
            }
        }
        REQUIRE(count <= input.size());
        parser.feed("z");
        const auto next = parser.next();
        REQUIRE(next.has_value());
        CHECK(next->key == "z");
    }
}

TEST_CASE("a very long paste is read quickly") {
    InputParser parser;
    parser.feed("\x1b[200~");
    const Bytes part(1000, 'x');
    for (int i = 0; i < 5000; ++i) {
        parser.feed(part);
        CHECK_FALSE(parser.next().has_value());
    }
    parser.feed("\x1b[201~");
    CHECK(parser.next()->text.size() == 5'000'000);
}

TEST_CASE("the keyboard waits only for what has started") {
    FakeTerminal terminal;
    Keyboard keys(terminal);
    CHECK_FALSE(keys.read(kNow).has_value());
    terminal.inputs = {
        {.data = "\x1b"},          {.data = "[A"}, {.data = "\x1b"}, {}, {.data = {}, .resized = true},
        {.data = {}, .stop = true}};
    CHECK(shown(*keys.read(kNow)) == "Up");
    CHECK(shown(*keys.read(kNow)) == "Esc");
    CHECK(terminal.waits == std::vector<long long>{0, 0, 30, 0, 30});
    CHECK(shown(*keys.read()) == "resize");
    CHECK(shown(*keys.read()) == "stop");
}

TEST_CASE("keys that come together with a change of the size are not lost") {
    FakeTerminal terminal;
    Keyboard keys(terminal);
    terminal.inputs = {{.data = "ab", .resized = true}};
    CHECK(shown(*keys.read(kNow)) == "resize");
    CHECK(shown(*keys.read(kNow)) == "a");
    CHECK(shown(*keys.read(kNow)) == "b");
}

TEST_CASE("macros") {
    FakeTerminal terminal;
    Keyboard keys(terminal);
    std::string recorded;
    keys.on_event = [&](const Event& event) { recorded += shown(event) + " "; };
    std::vector<Event> macro(3);
    macro[0].key = "1";
    macro[1].key = "2";
    macro[2].key = "3";
    keys.play(macro);
    terminal.inputs = {{.data = "x"}};
    CHECK(shown(*keys.read(kNow)) == "1");
    CHECK_FALSE(keys.interrupted());  // "x" waits for the end of the macro
    CHECK(shown(*keys.read(kNow)) == "2");
    terminal.inputs = {{.data = "\x1b"}};
    CHECK(keys.interrupted());
    keys.stop_macro();
    CHECK(shown(*keys.read(kNow)) == "x");
    CHECK(recorded == "x ");
}

TEST_CASE("the kind of a terminal") {
    const auto kind = [](const char* term, const char* color = nullptr) {
        return TerminalKind::from_environment([&](const char* name) {
            return ByteView(name) == "TERM" ? term : ByteView(name) == "COLORTERM" ? color : nullptr;
        });
    };
    CHECK(kind("xterm-256color").colors == ColorDepth::full);
    CHECK(kind("xterm-kitty").colors == ColorDepth::full);
    CHECK(kind("xterm", "truecolor").colors == ColorDepth::full);
    CHECK(kind("xterm").colors == ColorDepth::basic);
    CHECK(kind("vt220").colors == ColorDepth::mono);
    CHECK(kind("linux").linux_console);
    CHECK_FALSE(kind("linux").dumb);
    CHECK(kind("dumb").dumb);
    CHECK(kind(nullptr).dumb);
}

TEST_CASE("keyboard layouts") {
    CHECK(layout::to_latin(U'ф') == U'a');
    CHECK(layout::to_latin(U'Ж') == U':');
    CHECK(layout::to_latin(U'q') == U'q');
    CHECK(layout::to_cyrillic(U'q') == U'й');
}
