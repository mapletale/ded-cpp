// Plain text, as people and Project Gutenberg write it, and Markdown.
#include <algorithm>

#include "book_parts.h"
#include "html_text.h"
#include "pattern.h"
#include "unicode.h"

namespace ded::books {
namespace {

Pattern regex(TextView expression, bool match_case = true) {
    return {expression, {.match_case = match_case, .whole_word = false, .regex = true}};
}

bool is_blank(TextView text) {
    return textutil::strip(text).empty();
}

// Without spaces at the end and with spaces instead of tabs
Text without_tabs(TextView line) {
    while (!line.empty() && unicode::is_space(line.back())) {
        line.remove_suffix(1);
    }
    Text out;
    for (const char32_t ch : line) {
        out.append(ch == U'\t' ? 4 - out.size() % 4 : 1, ch == U'\t' ? U' ' : ch);
    }
    return out;
}

bool is_chapter_title(TextView line) {
    line = textutil::strip(line);
    if (line.empty() || line.size() > 70) {
        return false;
    }
    static const Pattern title = regex(
        U"^(?:(?:глава|часть|книга|том|раздел|пролог|эпилог|предисловие|послесловие|введение|"
        U"заключение|chapter|part|book|volume|prologue|epilogue|preface|foreword|introduction|"
        U"afterword|chapitre|partie|livre|épilogue|préface)\\b.{0,60}"
        U"|[IVXLC]{1,7}\\.?|\\d{1,3}\\.?|[IVXLC]{1,7}\\.\\s.{1,50}|\\d{1,3}\\.\\s+[A-ZА-ЯЁ].{0,50})$",
        false);
    if (title.search(line)) {
        return true;
    }
    // A short line in capitals: "PART ONE"
    const auto letters = std::count_if(line.begin(), line.end(), unicode::is_letter);
    return letters >= 3 && line.size() <= 50 && line.back() != U',' && line.back() != U';' &&
           std::all_of(line.begin(), line.end(),
                       [](char32_t ch) { return !unicode::is_letter(ch) || unicode::is_upper(ch); });
}

// Without the license before and after a book of Project Gutenberg
void strip_gutenberg(std::vector<Text>& lines) {
    std::optional<size_t> start;
    size_t end = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!lines[i].starts_with(U"***")) {
            continue;
        }
        const Text line = unicode::upper(lines[i]);
        if (line.find(U"GUTENBERG") == Text::npos) {
            continue;
        }
        if (!start && line.starts_with(U"*** START OF")) {
            start = i + 1;
        } else if (line.starts_with(U"*** END OF")) {
            end = i;
            break;
        }
    }
    if (start) {
        lines.erase(lines.begin() + static_cast<Index>(end), lines.end());
        lines.erase(lines.begin(), lines.begin() + static_cast<Index>(*start));
    }
}

// A word that was broken at a hyphen is joined back without a space.
Text join_lines(const std::vector<Text>& lines) {
    Text out;
    for (const Text& whole : lines) {
        const TextView line = textutil::strip(whole);
        const bool broken = out.size() > 1 && out.back() == U'-' && unicode::is_letter(out[out.size() - 2]) &&
                            !line.empty() && unicode::is_letter(line[0]) && unicode::is_lower(line[0]);
        out += out.empty() || broken ? U"" : U" ";
        out += line;
    }
    return out;
}

class TextReader {
  public:
    std::vector<Chapter> read(const std::vector<Text>& lines);

  private:
    using Group = std::vector<Text>;  // lines without empty ones between them

    void measure(const std::vector<Text>& lines);
    void add_group(const Group& group);
    void flush() {
        add(blocks(), Kind::paragraph, join_lines(paragraph_));
        paragraph_.clear();
    }
    std::vector<Block>& blocks() { return chapters_.back().blocks; }
    void start_chapter(const Text& title, bool after_title) {
        Chapter& last = chapters_.back();
        if (!last.blocks.empty() || (after_title && !last.title.empty())) {
            chapters_.push_back({title, {}});
        } else if (!last.title.empty()) {
            add(last.blocks, Kind::heading, title);  // "STORY" and then "Chapter I"
        } else {
            last.title = title;
        }
    }

    std::vector<Chapter> chapters_{1};
    std::vector<Text> paragraph_;
    double width_ = 0;       // of most lines
    bool wrapped_ = false;   // lines are broken at the same width, paragraphs have empty lines between them
    bool indented_ = false;  // or a space at the start
};

void TextReader::measure(const std::vector<Text>& lines) {
    std::vector<size_t> lengths;
    size_t indented = 0;
    for (const Text& line : lines) {
        if (!is_blank(line)) {
            lengths.push_back(line.size());
            indented += line[0] == U' ' ? 1 : 0;
        }
    }
    if (lengths.empty()) {
        return;
    }
    std::sort(lengths.begin(), lengths.end());
    const auto count = static_cast<double>(lengths.size());
    width_ = static_cast<double>(lengths[static_cast<size_t>(count * 0.9)]);
    const auto long_ones = std::count_if(lengths.begin(), lengths.end(), [this](size_t length) {
        return static_cast<double>(length) >= 0.8 * width_;
    });
    wrapped_ = width_ <= 110 && static_cast<double>(long_ones) / count >= 0.3 && lengths.size() > 5;
    const double share = static_cast<double>(indented) / count;
    indented_ = wrapped_ && share >= 0.03 && share <= 0.6;
}

void TextReader::add_group(const Group& group) {
    if (group.size() == 1 && is_chapter_title(group[0])) {
        flush();
        start_chapter(clean(group[0]), false);
        return;
    }
    if (group.size() == 1 && is_separator(group[0])) {
        flush();
        add(blocks(), Kind::separator);
        return;
    }
    if (!wrapped_) {
        for (const Text& line : group) {
            if (is_separator(line)) {
                add(blocks(), Kind::separator);
            } else if (&line == &group.front() && group.size() > 1 && is_chapter_title(line)) {
                start_chapter(clean(line), true);
            } else {
                add(blocks(), Kind::paragraph, line);
            }
        }
        return;
    }
    const auto longest = std::max_element(group.begin(), group.end(),
                                          [](const Text& x, const Text& y) { return x.size() < y.size(); });
    if (group.size() >= 2 && !indented_ && static_cast<double>(longest->size()) < 0.7 * width_) {
        add(blocks(), Kind::gap);
        for (const Text& line : group) {
            add(blocks(), Kind::verse, U"    " + Text(textutil::strip(line)));
        }
        add(blocks(), Kind::gap);
        return;
    }
    for (const Text& line : group) {
        if (indented_ && line[0] == U' ') {
            flush();
        }
        paragraph_.push_back(line);
    }
    flush();
}

std::vector<Chapter> TextReader::read(const std::vector<Text>& lines) {
    measure(lines);
    Group group;
    for (const Text& line : lines) {
        if (!is_blank(line)) {
            group.push_back(line);
        } else if (!group.empty()) {
            add_group(group);
            group.clear();
        }
    }
    if (!group.empty()) {
        add_group(group);
    }
    return std::move(chapters_);
}

// ------------------------------------------------------------ Markdown
constexpr TextView kImage = U"!\\[[^\\]]*\\]\\([^)]*\\)|!\\[[^\\]]*\\]\\[[^\\]]*\\]";

Text without_marks(Text text) {
    struct Rule {
        Pattern pattern;
        std::vector<size_t> kept;  // groups that stay
    };
    static const std::vector<Rule> rules = {
        {regex(kImage), {}},
        {regex(U"\\[([^\\]]+)\\]\\([^)]*\\)|\\[([^\\]]+)\\]\\[[^\\]]*\\]"), {1, 2}},
        {regex(U"<[^>]+>"), {}},
        {regex(U"\\*\\*(.+?)\\*\\*"), {1}},
        {regex(U"__(.+?)__"), {1}},
        {regex(U"(?<![\\w*])\\*(?!\\s)(.+?)(?<!\\s)\\*(?![\\w*])"), {1}},
        {regex(U"(?<![\\w_])_(?!\\s)(.+?)(?<!\\s)_(?![\\w_])"), {1}},
        {regex(U"~~(.+?)~~"), {1}},
        {regex(U"`([^`]+)`"), {1}},
    };
    if (text.find_first_of(U"[<*_~`&") == Text::npos) {
        return text;
    }
    for (const Rule& rule : rules) {
        text = replace_all(text, rule.pattern, [&](const Pattern::Match& match) {
            Text out;
            for (const size_t group : rule.kept) {
                out += group < match.groups.size() ? part(text, match.groups[group]) : Text();
            }
            return out;
        });
    }
    return html::unescape(text);
}

class MarkdownReader {
  public:
    std::vector<Item> read(TextView text) {
        for (const Text& line : textutil::split_lines(text)) {
            add_line(line);
        }
        flush();
        return std::move(items_);
    }

  private:
    void add_line(const Text& line);
    void flush();
    bool add_fence(const Text& line, TextView words);
    bool add_heading(TextView words);
    void add_table_row(TextView words);

    std::vector<Item> items_;
    std::vector<Text> paragraph_, quote_;
    Text fence_;  // "```" inside of a program
};

void MarkdownReader::flush() {
    const auto joined = [](const std::vector<Text>& lines) {
        Text out;
        for (const Text& line : lines) {
            out += (&line == &lines.front() ? U"" : U" ") + Text(textutil::strip(line));
        }
        return out;
    };
    if (!paragraph_.empty()) {
        items_.push_back(block(Kind::paragraph, without_marks(joined(paragraph_))));
        paragraph_.clear();
    }
    if (!quote_.empty()) {
        items_.push_back(block(Kind::quote, without_marks(joined(quote_))));
        quote_.clear();
    }
}

bool MarkdownReader::add_fence(const Text& line, TextView words) {
    if (!fence_.empty()) {
        if (words.starts_with(fence_)) {
            fence_.clear();
            items_.push_back(block(Kind::gap));
        } else {
            items_.push_back(block(Kind::verse, U"    " + line));
        }
        return true;
    }
    if (words.starts_with(U"```") || words.starts_with(U"~~~")) {
        flush();
        fence_ = words.substr(0, 3);
        items_.push_back(block(Kind::gap));
        return true;
    }
    return false;
}

bool MarkdownReader::add_heading(TextView words) {
    static const Pattern with_sign = regex(U"^(#{1,6})\\s+(.*?)\\s*#*\\s*$");
    static const Pattern line = regex(U"^(=+|-+)\\s*$");
    if (words.starts_with(U'#')) {
        if (const auto match = with_sign.search(words)) {
            flush();
            items_.push_back(heading(without_marks(part(words, match->groups[2])),
                                     static_cast<int>(match->groups[1].end)));
            return true;
        }
    }
    if (paragraph_.size() == 1 && line.search(words)) {  // the line above is the heading
        Text title = std::move(paragraph_[0]);
        paragraph_.clear();
        flush();
        items_.push_back(heading(without_marks(std::move(title)), words[0] == U'=' ? 1 : 2));
        return true;
    }
    return false;
}

void MarkdownReader::add_table_row(TextView words) {
    words = textutil::strip(words, U"|");
    Text line;
    for (size_t at = 0; at <= words.size();) {
        const size_t end = std::min(words.find(U'|', at), words.size());
        if (const TextView cell = textutil::strip(words.substr(at, end - at)); !cell.empty()) {
            line += (line.empty() ? U"" : U" | ") + Text(cell);
        }
        at = end + 1;
    }
    items_.push_back(block(Kind::paragraph, without_marks(std::move(line))));
}

void MarkdownReader::add_line(const Text& line) {
    static const Pattern rule = regex(U"^([-*_])(\\s*\\1){2,}\\s*$");
    static const Pattern list_item = regex(U"^\\s*([-*+]|\\d{1,3}[.)])\\s+(.*)$");
    static const Pattern table = regex(U"^\\s*\\|.*\\|\\s*$");
    static const Pattern table_rule = regex(U"^\\s*\\|[\\s:|-]+\\|\\s*$");
    static const Pattern image = regex(Text(U"^(?:") + Text(kImage) + U")\\z");
    const TextView words = textutil::strip(line);
    if (add_fence(line, words) || add_heading(words)) {
        return;
    }
    if (words.empty()) {
        flush();
    } else if (rule.search(words)) {
        flush();
        items_.push_back(block(Kind::separator));
    } else if (words[0] == U'>') {
        if (!paragraph_.empty()) {
            flush();
        }
        const size_t start = std::min(words.find_first_not_of(U'>'), words.size());
        quote_.emplace_back(textutil::strip(words.substr(start)));
    } else if (const auto item = list_item.search(line)) {
        flush();
        const Text mark = part(line, item->groups[1]);
        paragraph_.push_back((mark.size() == 1 ? Text(U"\u2022") : mark) + U" " +
                             part(line, item->groups[2]));
    } else if (words[0] == U'|' && table.search(line)) {
        flush();
        if (!table_rule.search(line)) {
            add_table_row(words);
        }
    } else if (!image.search(words)) {
        paragraph_.push_back(line);
    }
}

}  // namespace

Book read_text(TextView text) {
    std::vector<Text> lines = textutil::split_lines(text);
    strip_gutenberg(lines);
    std::transform(lines.begin(), lines.end(), lines.begin(),
                   [](const Text& line) { return without_tabs(line); });
    Book book;
    book.chapters = TextReader().read(lines);
    return book;
}

Book read_markdown(TextView text) {
    std::vector<Item> items = MarkdownReader().read(text);
    Book book;
    const int first = lowest_level(items);
    const int level = chapter_level(items);
    if (first > 0 && level != first) {  // the only heading of its level is the title of the book
        const auto title = std::find_if(items.begin(), items.end(), [&](const Item& item) {
            return item.kind == Kind::heading && item.level == first;
        });
        book.title = title->text;
        items.erase(title);
    }
    book.chapters = split_into_chapters(items, level);
    return book;
}

}  // namespace ded::books
