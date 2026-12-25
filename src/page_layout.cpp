#include "page_layout.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "unicode.h"

namespace ded::books {
namespace {

using Kind = Block::Kind;
using Style = Line::Style;

constexpr TextView kIndent = U"  ";  // the first line of a paragraph
constexpr Index kQuoteIndent = 4;

struct Words {
    TextView indent;
    std::vector<Text> words;
    Text joined() const { return Text(indent) + textutil::join(words, U" "); }
};

// Words between spaces of any kind; those that are wider than the page are cut.
std::vector<Text> split(TextView text, Index width) {
    std::vector<Text> out;
    Text word;
    Index used = 0;
    const auto flush = [&] {
        if (!word.empty()) {
            out.push_back(std::exchange(word, {}));
        }
        used = 0;
    };
    for (const char32_t ch : text) {
        if (unicode::is_space(ch)) {
            flush();
            continue;
        }
        const int cells = unicode::width(ch);
        if (!word.empty() && used + cells > width) {
            flush();
        }
        word += ch;
        used += cells;
    }
    flush();
    return out;
}

std::vector<Words> wrap(TextView text, Index width, TextView first = {}, TextView rest = {}) {
    std::vector<Words> out;
    Words line{first, {}};
    Index used = std::ssize(first);
    for (Text& word : split(text, std::max<Index>(1, width - std::ssize(std::max(first, rest))))) {
        const Index cells = textutil::display_width(word);
        if (!line.words.empty() && used + 1 + cells > width) {
            out.push_back(std::exchange(line, {rest, {}}));
            used = std::ssize(rest);
        }
        used += cells + (line.words.empty() ? 0 : 1);
        line.words.push_back(std::move(word));
    }
    if (!line.words.empty()) {
        out.push_back(std::move(line));
    }
    return out;
}

Text stretched(const Words& line, Index width) {
    const Index gaps = std::ssize(line.words) - 1;
    Index spaces = width - std::ssize(line.indent);
    for (const Text& word : line.words) {
        spaces -= textutil::display_width(word);
    }
    if (gaps < 1 || spaces < gaps || spaces > gaps * 4) {  // too loose is worse than ragged
        return line.joined();
    }
    Text out(line.indent);
    for (Index i = 0; i <= gaps; ++i) {
        out += line.words[static_cast<size_t>(i)];
        if (i < gaps) {
            out.append(static_cast<size_t>(spaces / gaps + (i < spaces % gaps ? 1 : 0)), U' ');
        }
    }
    return out;
}

class Layout {
  public:
    Layout(Index width, bool justify) : width_(std::max<Index>(10, width)), justify_(justify) {}

    std::vector<Line> lay_out(const Book& book) {
        if (!book.author.empty()) {
            add_centered(book.author, Style::quote, width_);
            add_blank();
        }
        add_centered(book.title, Style::title, width_);
        if (!lines_.empty()) {
            lines_[0].new_page = true;
        }
        for (const Chapter& chapter : book.chapters) {
            ++chapter_;
            add_chapter(chapter);
        }
        while (!lines_.empty() && lines_.back().style == Style::blank) {
            lines_.pop_back();
        }
        return std::move(lines_);
    }

  private:
    void add(Text text, Style style, Index col = 0) {
        lines_.push_back(
            {std::move(text), style, chapter_, block_, static_cast<int>(std::max<Index>(0, col))});
    }
    void add_blank() { add({}, Style::blank); }
    void separate() {
        if (!lines_.empty() && lines_.back().style != Style::blank) {
            add_blank();
        }
    }
    Index center(TextView text) const {
        return std::max<Index>(0, width_ - textutil::display_width(text)) / 2;
    }
    void add_centered(TextView text, Style style, Index width) {
        for (const Words& line : wrap(text, width)) {
            const Text words = line.joined();
            add(words, style, center(words));
        }
    }
    void add_chapter(const Chapter& chapter);
    void add_block(const Block& block);
    void add_paragraph(TextView text);

    Index width_;
    bool justify_;
    std::vector<Line> lines_;
    Index chapter_ = kTitlePage;
    Index block_ = 0;
    std::optional<Kind> before_;  // the kind of the last block of the chapter
};

void Layout::add_chapter(const Chapter& chapter) {
    const size_t start = lines_.size();
    block_ = -1;
    if (!chapter.title.empty()) {
        add_centered(chapter.title, Style::heading, width_);
        add_blank();
    } else if (chapter_ > 0) {
        separate();
    }
    before_.reset();
    for (const Block& block : chapter.blocks) {
        ++block_;
        add_block(block);
        before_ = block.kind;
    }
    // A part without a title goes on from the one before it
    if (start < lines_.size() && (!chapter.title.empty() || chapter_ == 0)) {
        lines_[start].new_page = true;
    }
}

void Layout::add_paragraph(TextView text) {
    const std::vector<Words> lines = wrap(text, width_, kIndent);
    for (const Words& line : lines) {
        add(justify_ && &line != &lines.back() ? stretched(line, width_) : line.joined(), Style::text);
    }
}

void Layout::add_block(const Block& block) {
    switch (block.kind) {
        case Kind::paragraph:
            add_paragraph(block.text);
            break;
        case Kind::quote:
            if (before_ != Kind::quote && before_ != Kind::author) {
                add_blank();
            }
            for (const Words& line : wrap(block.text, width_ - kQuoteIndent - 2)) {
                add(line.joined(), Style::quote, kQuoteIndent);
            }
            break;
        case Kind::author:
            for (const Words& line : wrap(block.text, width_ - kQuoteIndent)) {
                const Text words = line.joined();
                add(words, Style::author, width_ - textutil::display_width(words));
            }
            add_blank();
            break;
        case Kind::verse: {
            const Index spaces =
                std::ssize(block.text) - std::ssize(block.text.substr(std::min(
                                             block.text.find_first_not_of(U' '), block.text.size())));
            const Index lead = std::min(spaces, width_ / 3);
            for (const Words& line : wrap(block.text, width_ - lead, {}, U"  ")) {
                add(line.joined(), Style::text, lead);
            }
            break;
        }
        case Kind::heading:
            separate();
            add_centered(block.text, Style::heading, width_ - 4);
            add_blank();
            break;
        case Kind::gap:
            separate();
            break;
        case Kind::separator:
            separate();
            add(U"*  *  *", Style::separator, center(U"*  *  *"));
            add_blank();
            break;
    }
}

}  // namespace

std::vector<Line> lay_out(const Book& book, Index width, bool justify) {
    return Layout(width, justify).lay_out(book);
}

std::vector<textutil::Range> paginate(const std::vector<Line>& lines, Index height) {
    height = std::max<Index>(3, height);
    const Index count = std::ssize(lines);
    const auto style = [&](Index i) { return lines[static_cast<size_t>(i)].style; };
    std::vector<textutil::Range> pages;
    const auto end_page = [&](Index begin, Index end) {
        while (end > begin && style(end - 1) == Style::blank) {
            --end;
        }
        pages.push_back({begin, end});
    };
    Index begin = -1;  // of the current page; -1: it has no lines yet
    for (Index i = 0; i < count; ++i) {
        if (begin >= 0) {
            bool full = i - begin >= height || lines[static_cast<size_t>(i)].new_page;
            if (!full && style(i) == Style::heading) {
                Index end = i;
                while (end < count && style(end) == Style::heading) {
                    ++end;
                }
                // The heading, the empty line after it and two lines of text
                full = i - begin + (end - i) + 3 > height;
            }
            if (full) {
                end_page(begin, i);
                begin = -1;
            }
        }
        if (begin < 0 && style(i) != Style::blank) {
            begin = i;
        }
    }
    if (begin >= 0) {
        end_page(begin, count);
    }
    if (pages.empty()) {
        pages.push_back({0, 0});
    }
    return pages;
}

}  // namespace ded::books
