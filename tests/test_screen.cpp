#include <doctest/doctest.h>

#include <vector>

#include "helpers.h"
#include "screen.h"

using namespace ded;

namespace {

// A terminal that knows only the commands that Screen uses, and fails on any other.
class Emulator {
  public:
    // narrow: gives one cell to characters that this program takes for wide ones.
    explicit Emulator(ScreenSize size, bool narrow = false) : size_(size), narrow_(narrow) { clear(); }

    void write(ByteView data) {
        while (!data.empty()) {
            if (data[0] == '\x1b') {
                size_t end = 2;
                REQUIRE(data.size() > 2);
                REQUIRE(data[1] == '[');
                while (data[end] < '@' || data[end] > '~') {
                    ++end;
                }
                command(data.substr(2, end - 2), data[end]);
                data.remove_prefix(end + 1);
            } else {
                size_t end = 1;
                while (end < data.size() && (static_cast<unsigned char>(data[end]) & 0xC0U) == 0x80U) {
                    ++end;
                }
                print(unicode::from_utf8(data.substr(0, end))[0]);
                data.remove_prefix(end);
            }
        }
    }

    Text row_text(int number) const {
        Text out;
        for (int i = 0; i < size_.cols; ++i) {
            out += cells[index(number, i)].text;
        }
        return out;
    }

    struct Cell {
        Text text = U" ";
        Style style;
    };
    std::vector<Cell> cells;
    int row = 0;
    int col = 0;
    bool cursor = true;
    size_t index(int r, int c) const { return static_cast<size_t>(r * size_.cols + c); }

  private:
    void clear() { cells.assign(index(size_.rows, 0), Cell{U" ", style_}); }

    void print(char32_t ch) {
        REQUIRE(ch >= 0x20);
        int width = unicode::width(ch);
        if (width == 0) {
            REQUIRE(last_ < cells.size());
            cells[last_].text += ch;
            return;
        }
        width = narrow_ ? 1 : width;
        REQUIRE(col + width <= size_.cols);  // nothing may depend on what happens at the edge
        last_ = index(row, col);
        cells[last_] = {Text(1, ch), style_};
        if (width == 2) {
            cells[last_ + 1] = {Text(), style_};
        }
        col += width;
    }

    void command(ByteView text, char last) {
        std::vector<int> numbers(1);
        for (const char c : text) {
            if (c == ';') {
                numbers.push_back(0);
            } else if (c >= '0' && c <= '9') {
                numbers.back() = numbers.back() * 10 + (c - '0');
            }
        }
        if (last == 'H') {
            REQUIRE(numbers.size() == 2);
            row = numbers[0] - 1;
            col = numbers[1] - 1;
            REQUIRE(row < size_.rows);
            REQUIRE(col < size_.cols);
        } else if (last == 'J') {
            clear();
        } else if (last == 'm') {
            set_style(numbers);
        } else if (text == "?25") {
            cursor = last == 'h';
        } else {
            REQUIRE(text == "?2026");
        }
    }

    void set_style(const std::vector<int>& numbers) {
        for (size_t i = 0; i < numbers.size(); ++i) {
            const int n = numbers[i];
            if (n == 0) {
                style_ = {};
            } else if (n == 1) {
                style_.bold = true;
            } else if (n == 4) {
                style_.underline = true;
            } else if (n == 7) {
                style_.reverse = true;
            } else {
                int16_t& color = (n % 100 / 10 == 3 || n / 10 == 9) ? style_.foreground : style_.background;
                if (n == 38 || n == 48) {
                    color = static_cast<int16_t>(numbers.at(i + 2));
                    i += 2;
                } else {
                    color = static_cast<int16_t>(n % 10 + (n >= 90 ? 8 : 0));
                }
            }
        }
    }

    ScreenSize size_;
    bool narrow_;
    Style style_;
    size_t last_ = SIZE_MAX;
};

Style random_style(std::mt19937& random) {
    Style style;
    style.foreground = static_cast<int16_t>(static_cast<int>(random() % 257) - 1);
    style.background = static_cast<int16_t>(static_cast<int>(random() % 257) - 1);
    style.bold = random() % 4 == 0;
    style.underline = random() % 4 == 0;
    style.reverse = random() % 4 == 0;
    return style;
}

void draw_something(Screen& screen, std::mt19937& random) {
    static const Text kPieces[] = {U"a",  U"слово", U"日本",   U"e\u0301", U"─┼",
                                   U"😀", U" ",     U"\u200B", U"♦",       U"wide 字 x"};
    const int row = static_cast<int>(random() % 10) - 1;
    const int col = static_cast<int>(random() % 32) - 1;
    const Style style = random_style(random);
    switch (random() % 6) {
        case 0:
            screen.fill(row, col, static_cast<int>(random() % 40), style);
            break;
        case 1:
            screen.restyle(row, col, static_cast<int>(random() % 10), style);
            break;
        case 2:
            screen.set_cursor(
                Screen::Place{static_cast<int>(random() % 12), static_cast<int>(random() % 40)});
            break;
        case 3:
            screen.set_cursor(std::nullopt);
            break;
        default: {
            Text text;
            for (auto i = random() % 6; i > 0; --i) {
                text += kPieces[random() % std::size(kPieces)];
            }
            screen.put(row, col, text, style, static_cast<int>(random() % 40));
        }
    }
}

}  // namespace

TEST_CASE("the terminal shows what was drawn") {
    std::mt19937 random(11);
    const ScreenSize size{8, 30};
    for (int run = 0; run < 100; ++run) {
        Screen screen(size);
        Emulator terminal(size);
        for (int step = 0; step < 40; ++step) {
            for (auto i = random() % 6; i > 0; --i) {
                draw_something(screen, random);
            }
            if (random() % 20 == 0) {
                screen.invalidate();
            }
            terminal.write(screen.update());
            for (int row = 0; row < size.rows; ++row) {
                REQUIRE(terminal.row_text(row) == screen.row_text(row));
                for (int col = 0; col < size.cols; ++col) {
                    REQUIRE(terminal.cells[terminal.index(row, col)].style == screen.style_at(row, col));
                }
            }
            CHECK(screen.update().empty());
        }
    }
}

TEST_CASE("a terminal that draws wide characters narrow keeps the rest in place") {
    const ScreenSize size{1, 20};
    Screen screen(size);
    Emulator terminal(size, true);
    screen.fill(0, 0, 20, {}, U'x');
    terminal.write(screen.update());
    screen.put(0, 0, U"日本|a", {});
    terminal.write(screen.update());
    CHECK(u8(terminal.row_text(0)) == "日 本 |axxxxxxxxxxxxxx");
}

TEST_CASE("drawing over half of a wide character") {
    Screen screen({1, 8});
    CHECK(screen.put(0, 0, U"日本語", {}) == 6);
    screen.put(0, 1, U"a", {});
    CHECK(u8(screen.row_text(0)) == " a本語  ");
    screen.put(0, 4, U"b", {});
    CHECK(u8(screen.row_text(0)) == " a本b   ");
}

TEST_CASE("text is cut at the width") {
    Screen screen({1, 6});
    CHECK(screen.put(0, 0, U"ab日", {}, 3) == 2);
    CHECK(screen.put(0, 4, U"xyz", {}) == 2);
    CHECK(u8(screen.row_text(0)) == "ab  xy");
    CHECK(screen.put(5, 0, U"x", {}) == 0);
    CHECK(screen.put(0, 9, U"x", {}) == 0);
}

TEST_CASE("commands for the terminal cannot be hidden in a text") {
    Screen screen({1, 10});
    screen.put(0, 0, Text(U"a\x1b[2J\x9B") + Text(1, char32_t{0xDC9B}), {});
    CHECK(u8(screen.row_text(0)) == "a?[2J??   ");
}

TEST_CASE("hundreds of marks over a letter do not reach the terminal") {
    Screen screen({1, 3});
    screen.put(0, 0, U"e" + Text(500, U'\u0301') + U"z", {});
    CHECK(screen.row_text(0).size() < 15);
    CHECK(screen.row_text(0).ends_with(U"z "));
}

TEST_CASE("only what has changed is sent") {
    Screen screen({50, 200});
    for (int row = 0; row < 50; ++row) {
        screen.fill(row, 0, 200, {}, U'x');
    }
    CHECK(screen.update().size() > 10000);
    screen.put(10, 100, U"y", {});
    CHECK(screen.update().size() < 60);
    screen.put(10, 100, U"y", {});
    CHECK(screen.update().empty());
}

TEST_CASE("a new size starts with an empty picture") {
    Screen screen({2, 4});
    screen.put(0, 0, U"abcd", {});
    screen.resize({3, 2});
    CHECK(screen.row_text(0) == U"  ");
    screen.resize({0, 0});
    CHECK(screen.size() == ScreenSize{1, 1});
    screen.put(0, 0, U"日", {});
    CHECK(screen.row_text(0) == U" ");
}
