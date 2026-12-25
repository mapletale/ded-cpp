#include "reader.h"

#include <algorithm>
#include <chrono>

#include "i18n.h"
#include "layout.h"
#include "page_layout.h"
#include "unicode.h"

namespace ded {
namespace {

using books::Line;
using Clock = std::chrono::steady_clock;

constexpr int kNarrowPage = 36;  // of two on the screen
constexpr int kGap = 6;          // between two pages
constexpr int kTop = 2;          // the first row of a page
constexpr std::chrono::seconds kMessageTime{3};

// "12", or "50%" of the pages; counted from 0
std::optional<Index> page_number(TextView typed, Index pages) {
    typed = textutil::strip(typed);
    const bool percent = typed.ends_with(U'%');
    if (percent) {
        typed = textutil::strip(typed.substr(0, typed.size() - 1));
    }
    const bool negative = typed.starts_with(U'-');
    if (negative || typed.starts_with(U'+')) {
        typed.remove_prefix(1);
    }
    double number = 0;
    double digit = 0;  // the value of the last one, after the point
    size_t digits = 0;
    for (const char32_t ch : typed) {
        if (ch >= U'0' && ch <= U'9') {
            ++digits;
            digit /= 10;
            number = digit > 0 ? number + digit * (ch - U'0') : number * 10 + (ch - U'0');
        } else if (percent && digit == 0 && (ch == U'.' || ch == U',')) {
            digit = 1;
        } else {
            return std::nullopt;
        }
    }
    if (digits == 0) {
        return std::nullopt;
    }
    number = percent ? number * static_cast<double>(pages - 1) / 100 : number - 1;
    return negative ? 0 : static_cast<Index>(std::clamp(number, 0.0, static_cast<double>(pages - 1)));
}

class Reader {
  public:
    Reader(Ui& ui, const books::Book& book, std::optional<Position> place, Config& config)
        : ui_(ui), book_(book), config_(config), place_(place.value_or(Position{books::kTitlePage, 0})) {}
    Position run();

  private:
    void lay_out();
    Index page_with(Position place) const;
    Position place() const;
    Index step() const { return two_ ? 2 : 1; }
    Index last() const { return std::ssize(pages_) - 1; }
    void turn(Index pages) {
        if (page_ + pages <= last()) {
            page_ = std::max<Index>(0, page_ + pages);
        }
    }
    void show_page(Index page) { page_ = two_ ? page - page % 2 : page; }

    bool handle(const Event& event);
    void handle_mouse(const Mouse& mouse);
    void ask_chapter();
    void ask_page();
    void ask_search();
    void find(Index from);
    std::vector<Index> pages_with(const Text& words) const;
    void show_help();

    void draw();
    Text title_of_page() const;
    void draw_page(Index page, int col);
    const Style& style_of(Line::Style style) const;
    void draw_status();

    Ui& ui_;
    const books::Book& book_;
    Config& config_;
    Position place_;
    std::vector<Line> lines_;
    std::vector<textutil::Range> pages_;
    std::vector<Index> page_of_;  // for each line
    Index page_ = 0;
    bool two_ = false;
    int width_ = 0;  // of a page
    int height_ = 0;
    bool justified_ = false;
    Text wanted_;
    struct Message {
        Text text;
        Clock::time_point time;
    };
    std::optional<Message> message_;
};

// ------------------------------------------------------------ pages
void Reader::lay_out() {
    const auto [rows, cols] = ui_.screen().size();
    two_ = config_.reader_pages == "2" || (config_.reader_pages != "1" && cols >= 2 * kNarrowPage + 14);
    two_ = two_ && cols >= 46;
    const int width = std::max(10, two_ ? std::min(config_.reader_width, (cols - 14) / 2)
                                        : std::min(config_.reader_width + 6, cols - 6));
    const int height = std::max(3, rows - 4);
    if (lines_.empty() || width != width_ || height != height_ || justified_ != config_.reader_justify) {
        const Position here = place();
        width_ = width;
        height_ = height;
        justified_ = config_.reader_justify;
        lines_ = books::lay_out(book_, width, justified_);
        pages_ = books::paginate(lines_, height);
        page_of_.assign(lines_.size(), last());
        Index line = 0;
        for (Index page = 0; page <= last(); ++page) {
            for (; line < pages_[static_cast<size_t>(page)].end; ++line) {
                page_of_[static_cast<size_t>(line)] = page;
            }
        }
        page_ = page_with(here);
    }
    show_page(std::clamp<Index>(page_, 0, last()));
}

Position place_of(const Line& line) {
    return {line.chapter, line.block};
}

Index Reader::page_with(Position place) const {
    if (lines_.empty()) {
        return 0;
    }
    const auto line = std::lower_bound(lines_.begin(), lines_.end(), place,
                                       [](const Line& one, Position at) { return place_of(one) < at; });
    return page_of_[static_cast<size_t>(std::min(line - lines_.begin(), std::ssize(lines_) - 1))];
}

// The first block that starts on the screen: one that is carried over from an earlier page would lead
// back to it.
Position Reader::place() const {
    if (lines_.empty()) {
        return place_;
    }
    const Index end = pages_[static_cast<size_t>(std::min(page_ + step() - 1, last()))].end;
    std::optional<Position> first;
    for (Index i = pages_[static_cast<size_t>(page_)].begin; i < end; ++i) {
        const Line& line = lines_[static_cast<size_t>(i)];
        if (line.style == Line::Style::blank) {
            continue;
        }
        Position here = place_of(line);
        const bool starts = i == 0 || place_of(lines_[static_cast<size_t>(i - 1)]) != here;
        here.col = std::max<Index>(here.col, 0);
        if (starts) {
            return here;
        }
        first = first.value_or(here);
    }
    return first.value_or(place_);
}

// ------------------------------------------------------------ keys
Position Reader::run() {
    struct Background {  // of the dialogs
        Ui& ui;
        ~Background() { ui.set_background(nullptr); }
    };
    const Background background{ui_};
    ui_.set_background([this] { draw(); });
    while (true) {
        lay_out();
        place_ = place();
        draw();
        ui_.show();
        if (!handle(ui_.read())) {
            return place_;
        }
    }
}

bool Reader::handle(const Event& event) {
    if (event.kind == Event::Kind::mouse) {
        handle_mouse(event.mouse);
        return true;
    }
    // The letters work in the Russian layout too, where "." is on the key of "/"
    const char32_t typed = event.character;
    const std::string key = event.kind != Event::Kind::key ? std::string()
                            : typed == U'.' || typed > 127
                                ? unicode::to_utf8(Text(1, layout::to_latin(typed)))
                                : event.key;
    const auto is = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* name) { return key == name; });
    };
    if (is({"Esc", "q", "Q", "F10", "S-F3", "F3", "C-q", "M-x"})) {
        return false;
    }
    if (is({"Right", "PgDn", "Down", " ", "Enter", "n", "C-Right"})) {
        turn(step());
    } else if (is({"Left", "PgUp", "Up", "Backspace", "p", "b", "C-Left"})) {
        turn(-step());
    } else if (is({"Home", "C-Home"})) {
        page_ = 0;
    } else if (is({"End", "C-End"})) {
        page_ = last();
    } else if (is({"Tab", "c", "C", "t", "F9"})) {
        ask_chapter();
    } else if (is({"g", "G", "C-g", "F5"})) {
        ask_page();
    } else if (is({"/", "F7", "C-f", "f"})) {
        ask_search();
    } else if (is({"S-F7", "N", "C-l"}) && !wanted_.empty()) {
        find(page_ + step());
    } else if (is({"j", "J"})) {
        config_.reader_justify = !config_.reader_justify;
    } else if (is({"+", "="})) {
        config_.reader_width = std::min(120, config_.reader_width + 4);
    } else if (is({"-", "_"})) {
        config_.reader_width = std::max(24, config_.reader_width - 4);
    } else if (is({"1", "2"})) {
        config_.reader_pages = key;
    } else if (is({"0"})) {
        config_.reader_pages = "auto";
    } else if (is({"F1", "h", "H", "?"})) {
        show_help();
    }
    return true;
}

void Reader::handle_mouse(const Mouse& mouse) {
    const int cols = ui_.screen().size().cols;
    if (mouse.action == Mouse::Action::wheel_up) {
        turn(-step());
    } else if (mouse.action == Mouse::Action::wheel_down) {
        turn(step());
    } else if (mouse.action == Mouse::Action::press && mouse.button == 1) {
        if (mouse.col < cols / 3) {
            turn(-step());
        } else if (mouse.col > cols * 2 / 3) {
            turn(step());
        }
    }
}

void Reader::ask_chapter() {
    Ui::List list{say("Contents"), {}};
    std::vector<Index> pages;
    const int width = std::clamp(ui_.screen().size().cols - 16, 1, 70);
    for (Index i = 0; i < std::ssize(book_.chapters); ++i) {
        const Text& name = book_.chapters[static_cast<size_t>(i)].title;
        if (name.empty()) {
            continue;
        }
        const Index page = page_with({i, -1});
        if (page <= page_) {
            list.selected = std::ssize(pages);
        }
        const Text shown = textutil::display_width(name) <= width ? name : clip_end(name, width - 1) + U"…";
        const Index spaces = std::max<Index>(1, width - textutil::display_width(shown) + 2);
        list.items.push_back(shown + Text(static_cast<size_t>(spaces), U' ') +
                             unicode::from_utf8(std::to_string(page + 1)));
        list.full.push_back(name);
        pages.push_back(page);
    }
    if (pages.empty()) {
        ui_.message(say("Contents"), say("This book has no chapters."));
        return;
    }
    list.hint = say("Enter - go to chapter, Esc - back");
    list.filter = true;
    if (const auto i = ui_.choose(list)) {
        page_ = pages[static_cast<size_t>(*i)];
    }
}

void Reader::ask_page() {
    const auto typed =
        ui_.prompt(say("Go to page"), say("&Page (1-%d) or percent (50%%):", pages_.size()), {}, {}, 50);
    if (!typed || typed->empty()) {
        return;
    }
    if (const auto page = page_number(*typed, std::ssize(pages_))) {
        page_ = *page;
    } else {
        ui_.message(say("Go to page"), say("There is no such page: %s", textutil::strip(*typed)), true);
    }
}

void Reader::ask_search() {
    const auto typed = ui_.prompt(say("Find"), say("&Text:"), wanted_, {}, 56);
    if (typed && !typed->empty()) {
        wanted_ = *typed;
        find(page_);  // also on the screen, "next" goes past it
    }
}

void Reader::find(Index from) {
    const std::vector<Index> found = pages_with(unicode::fold_case(wanted_));
    const auto next = std::find_if(found.begin(), found.end(), [&](Index page) { return page >= from; });
    if (next != found.end()) {
        show_page(*next);
    } else if (!found.empty()) {
        show_page(found.front());
        message_ = Message{say("Search wrapped to the start of the book"), Clock::now()};
    } else {
        ui_.message(say("Find"), say("Not found: %s", wanted_));
    }
}

// In the order of reading
std::vector<Index> Reader::pages_with(const Text& words) const {
    std::vector<Index> out;
    auto line = lines_.begin();
    for (Index chapter = 0; chapter < std::ssize(book_.chapters); ++chapter) {
        const auto& blocks = book_.chapters[static_cast<size_t>(chapter)].blocks;
        for (Index i = 0; i < std::ssize(blocks); ++i) {
            if (unicode::fold_case(blocks[static_cast<size_t>(i)].text).find(words) == Text::npos) {
                continue;
            }
            const Position here{chapter, i};
            line = std::find_if(line, lines_.end(), [&](const Line& one) { return place_of(one) >= here; });
            const size_t before = out.size();
            for (; line != lines_.end() && place_of(*line) == here; ++line) {
                const Index page = page_of_[static_cast<size_t>(line - lines_.begin())];
                if (unicode::fold_case(line->text).find(words) != Text::npos &&
                    (out.size() == before || out.back() != page)) {
                    out.push_back(page);
                }
            }
            if (out.size() == before) {  // broken between two lines
                out.push_back(page_with(here));
            }
        }
    }
    return out;
}

void Reader::show_help() {
    ui_.message(say("Reading mode"),
                say("Right, PgDn, Space - next page\n"
                    "Left, PgUp, Backspace - previous page\n"
                    "Home / End - start / end of the book\n"
                    "Tab - contents, G - go to page, / - find, N - find next\n"
                    "J - justify lines, + / - page width, 1 / 2 / 0 - one page, two pages, auto\n"
                    "Esc or Q - close the book (the place is remembered)"));
}

// ------------------------------------------------------------ drawing
void Reader::draw() {
    Screen& screen = ui_.screen();
    const auto [rows, cols] = screen.size();
    for (int row = 0; row < rows; ++row) {
        screen.fill(row, 0, cols, ui_.style(row == 0 ? Role::status : Role::text));
    }
    screen.put(0, 1, title_of_page(), ui_.style(Role::status_hi), cols - 2);
    int col = std::max(1, (cols - width_) / 2);
    if (two_) {
        col = std::max(1, (cols - 2 * width_ - kGap) / 2);
        for (int row = kTop; row < std::min(kTop + height_, rows); ++row) {
            screen.put(row, col + width_ + kGap / 2, U"│", ui_.style(Role::margin));
        }
    }
    for (Index page = page_; page < page_ + step() && page <= last(); ++page) {
        draw_page(page, col);
        const Text number = unicode::from_utf8(std::to_string(page + 1));
        screen.put(rows - 2, col + (width_ - static_cast<int>(number.size())) / 2, number,
                   ui_.style(Role::linenum));
        col += width_ + kGap;
    }
    draw_status();
}

// "Author - Book  |  Chapter"
Text Reader::title_of_page() const {
    Text out = book_.author.empty() ? book_.title : book_.author + U" - " + book_.title;
    const auto [begin, end] = pages_[static_cast<size_t>(page_)];
    Index chapter = -1;
    for (Index i = begin; i < end && chapter < 0; ++i) {
        chapter = lines_[static_cast<size_t>(i)].chapter;
    }
    while (chapter > 0 && book_.chapters[static_cast<size_t>(chapter)].title.empty()) {
        --chapter;
    }
    if (chapter >= 0) {
        const Text& name = book_.chapters[static_cast<size_t>(chapter)].title;
        out += name.empty() || name == book_.title ? Text() : U"  |  " + name;
    }
    return out;
}

const Style& Reader::style_of(Line::Style style) const {
    switch (style) {
        case Line::Style::heading:
        case Line::Style::title:
            return ui_.palette().syntax(Syntax::tag, false);
        case Line::Style::author:
        case Line::Style::separator:
            return ui_.palette().syntax(Syntax::comment, false);
        default:
            return ui_.style(Role::text);
    }
}

void Reader::draw_page(Index page, int col) {
    Screen& screen = ui_.screen();
    const auto [begin, end] = pages_[static_cast<size_t>(page)];
    int row = kTop;
    if (begin < end && lines_[static_cast<size_t>(begin)].chapter == books::kTitlePage) {
        row += std::max(0, (height_ - static_cast<int>(end - begin)) / 3);
    }
    const Text wanted = unicode::fold_case(wanted_);
    for (Index i = begin; i < end && row < kTop + height_; ++i, ++row) {
        const Line& line = lines_[static_cast<size_t>(i)];
        screen.put(row, col + line.col, line.text, style_of(line.style), width_ - line.col);
        const Text folded = wanted.empty() ? Text() : unicode::fold_case(line.text);
        if (folded.size() != line.text.size()) {
            continue;  // places in it are not places in the line
        }
        for (size_t at = folded.find(wanted); at < folded.size(); at = folded.find(wanted, at + 1)) {
            const auto before = static_cast<int>(textutil::display_width(TextView(line.text).substr(0, at)));
            screen.put(row, col + line.col + before, TextView(line.text).substr(at, wanted.size()),
                       ui_.style(Role::match), width_ - line.col - before);
        }
    }
}

void Reader::draw_status() {
    Screen& screen = ui_.screen();
    const auto [rows, cols] = screen.size();
    const Index count = std::ssize(pages_);
    const Index percent = count <= 1 ? 100 : page_ * 100 / (count - 1);
    Text shown = unicode::from_utf8(std::to_string(page_ + 1));
    if (two_ && page_ + 1 < count) {
        shown += U"-" + unicode::from_utf8(std::to_string(page_ + 2));
    }
    screen.fill(rows - 1, 0, cols, ui_.style(Role::status));
    const Text info = say(" Page %s of %d  %d%% ", shown, count, percent);
    screen.put(rows - 1, 0, info, ui_.style(Role::status_hi), cols);
    const Text hint = say("<- -> turn  Tab contents  / find  G page  J justify  Esc close ");
    const int start = static_cast<int>(textutil::display_width(info)) + 2;
    if (cols - start > 10) {
        const int right = cols - static_cast<int>(textutil::display_width(hint));
        screen.put(rows - 1, std::max(start, right), hint, ui_.style(Role::status), cols - start);
    }
    if (message_ && Clock::now() - message_->time < kMessageTime) {
        screen.put(rows - 1, 0, U" " + message_->text + U" ", ui_.style(Role::status_acc), cols);
    }
}

}  // namespace

Position read_book(Ui& ui, const books::Book& book, std::optional<Position> place, Config& config) {
    return Reader(ui, book, place, config).run();
}

}  // namespace ded
