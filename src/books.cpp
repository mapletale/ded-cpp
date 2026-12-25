#include "books.h"

#include <algorithm>

#include "book_parts.h"
#include "paths.h"
#include "unicode.h"

namespace ded::books {
namespace {

std::string lower_name(const std::filesystem::path& file) {
    return unicode::to_utf8(unicode::lower(paths::base_name(file)));
}

bool ends_with_any(const std::string& name, std::initializer_list<std::string_view> endings) {
    return std::any_of(endings.begin(), endings.end(),
                       [&](std::string_view end) { return name.ends_with(end); });
}

// The text without empty chapters and without breaks at their ends
void tidy(Book& book) {
    const auto is_break = [](const Block& block) {
        return block.kind == Kind::gap || block.kind == Kind::separator;
    };
    for (Chapter& chapter : book.chapters) {
        auto& blocks = chapter.blocks;
        while (!blocks.empty() && is_break(blocks.back())) {
            blocks.pop_back();
        }
        blocks.erase(blocks.begin(), std::find_if_not(blocks.begin(), blocks.end(), is_break));
    }
    std::erase_if(book.chapters,
                  [](const Chapter& chapter) { return chapter.blocks.empty() && chapter.title.empty(); });
    book.title = clean(book.title);
    book.author = clean(book.author);
}

Book read_archive(const std::string& name, ByteView data) {
    const zip::Reader archive(data);
    if (name.ends_with(".docx")) {
        return read_docx(archive);
    }
    if (name.ends_with(".odt")) {
        return read_odt(archive);
    }
    if (name.ends_with(".epub") || archive.contains("META-INF/container.xml")) {
        return read_epub(archive);
    }
    for (const std::string& file : archive.names()) {
        if (unicode::to_utf8(unicode::lower(unicode::from_utf8(file))).ends_with(".fb2")) {
            return read_fb2(*archive.read(file));
        }
    }
    throw Error("no book inside the archive");
}

Text with_simple_line_ends(Text text) {
    size_t size = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const bool pair = text[i] == U'\r' && i + 1 < text.size() && text[i + 1] == U'\n';
        text[size++] = text[i] == U'\r' ? U'\n' : text[i];
        i += pair ? 1 : 0;
    }
    text.resize(size);
    return text;
}

Book read_any(const std::string& name, ByteView data, std::optional<Encoding> encoding) {
    const bool is_archive = data.starts_with("PK");
    if (!is_archive && ends_with_any(name, {".epub", ".docx", ".odt", ".fb2.zip"})) {
        std::string kind = name.substr(name.rfind('.') + 1);
        std::transform(kind.begin(), kind.end(), kind.begin(),
                       [](char ch) { return static_cast<char>(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); });
        throw Error("the file is damaged or is not really " + kind);
    }
    if (is_archive) {
        return read_archive(name, data);
    }
    if (name.ends_with(".fb2") || data.substr(0, 2000).find("<FictionBook") != ByteView::npos) {
        return read_fb2(data);
    }
    const Text text =
        with_simple_line_ends(encodings::decode(data, encoding.value_or(encodings::detect(data))));
    if (ends_with_any(name, {".htm", ".html", ".xhtml"})) {
        return read_html(text);
    }
    return ends_with_any(name, {".md", ".markdown"}) ? read_markdown(text) : read_text(text);
}

Text title_from_name(const std::filesystem::path& file) {
    Text name = paths::base_name(file);
    const size_t ending = lower_name(file).ends_with(".fb2.zip") ? name.size() - 8 : name.rfind(U'.');
    if (ending != Text::npos && ending + 1 < name.size()) {
        name.erase(ending);
    }
    return name;
}

}  // namespace

bool is_book(const std::filesystem::path& file) {
    return ends_with_any(lower_name(file), {".fb2", ".fb2.zip", ".epub", ".docx", ".odt"});
}

Book read(const std::filesystem::path& file, ByteView data, std::optional<Encoding> encoding) {
    Book book;
    try {
        book = read_any(lower_name(file), data, encoding);
    } catch (const Error&) {
        throw;
    } catch (const std::exception& error) {
        throw Error(error.what());
    }
    if (book.title.empty()) {
        book.title = title_from_name(file);
    }
    tidy(book);
    if (std::all_of(book.chapters.begin(), book.chapters.end(),
                    [](const Chapter& chapter) { return chapter.blocks.empty(); })) {
        throw Error("no text found");
    }
    return book;
}

// ------------------------------------------------------------ cleaning
Text clean(TextView text) {
    constexpr TextView kInvisible = U"\u00AD\u200B\u200C\u200D\u2060\uFEFF";
    constexpr TextView kSpaces = U" \t\r\n\f\v\u2028\u2029";
    Text out;
    for (const char32_t ch : text) {
        if (kInvisible.find(ch) != TextView::npos) {
            continue;
        }
        if (kSpaces.find(ch) == TextView::npos) {
            out += ch;
        } else if (out.empty() || out.back() != U' ') {
            out += U' ';
        }
    }
    return Text(textutil::strip(out));
}

bool is_separator(TextView text) {
    const TextView line = textutil::strip(text);
    if (line.empty() || line.size() > 40 || textutil::strip(line, U".").empty()) {
        return false;
    }
    if (line.size() >= 2 && line.front() == U'*' && line.back() == U'*' &&
        textutil::strip(line.substr(1, line.size() - 2)).empty()) {
        return true;
    }
    return line.size() >= 3 && std::all_of(line.begin(), line.end(), [](char32_t ch) {
               return unicode::is_space(ch) ||
                      TextView(U"*-=_~#.\u2022\u00B7\u2013\u2014\u2042\u2234\u2235\u25CF\u25CB\u2731")
                              .find(ch) != TextView::npos;
           });
}

void add(std::vector<Block>& blocks, Kind kind, TextView text) {
    if (kind == Kind::gap || kind == Kind::separator) {
        if (blocks.empty()) {
            return;
        }
        Kind& last = blocks.back().kind;
        if (last != Kind::gap && last != Kind::separator) {
            blocks.push_back({kind, {}});
        } else if (kind == Kind::separator) {
            last = kind;
        }
        return;
    }
    Text words;
    if (kind == Kind::verse) {
        for (const char32_t ch : text) {
            if (ch == U'\t') {
                words += U"    ";
            } else if (TextView(U"\u00AD\u200B\u200C\u200D\u2060\uFEFF").find(ch) == TextView::npos) {
                words += ch;
            }
        }
        while (!words.empty() && unicode::is_space(words.back())) {
            words.pop_back();
        }
        if (words.empty()) {
            add(blocks, Kind::gap);
            return;
        }
    } else {
        words = clean(text);
    }
    if (words.empty()) {
        return;
    }
    if ((kind == Kind::paragraph || kind == Kind::quote) && is_separator(words)) {
        add(blocks, Kind::separator);
        return;
    }
    blocks.push_back({kind, std::move(words)});
}

// ------------------------------------------------------------ chapters
Item heading(Text text, int level) {
    return {Item::Type::block, Kind::heading, std::move(text), level, {}};
}

Item block(Kind kind, Text text) {
    return {Item::Type::block, kind, std::move(text), 0, {}};
}

namespace {

bool is_same_title(TextView a, TextView b) {
    const auto letters = [](TextView text) {
        Text out = unicode::fold_case(text);
        std::erase_if(out, [](char32_t ch) { return !unicode::is_word(ch); });
        return out;
    };
    return letters(a) == letters(b);
}

}  // namespace

std::vector<Chapter> split_into_chapters(const std::vector<Item>& items, int split_level,
                                         const Text& first_title, const std::map<Text, Text>* breaks) {
    std::vector<Chapter> chapters{{first_title, {}}};
    for (const Item& item : items) {
        const Text* title = nullptr;
        for (const Text& id : item.ids) {
            if (breaks == nullptr || title != nullptr) {
                break;
            }
            if (const auto found = breaks->find(id); found != breaks->end()) {
                title = &found->second;
            }
        }
        if (title != nullptr) {
            Chapter& last = chapters.back();
            if (!last.blocks.empty() || (!last.title.empty() && last.title != *title)) {
                chapters.push_back({*title, {}});
            } else {
                last.title = *title;
            }
        }
        if (item.type == Item::Type::mark) {
            continue;
        }
        Chapter& last = chapters.back();
        if (item.kind != Kind::heading) {
            add(last.blocks, item.kind, item.text);
            continue;
        }
        const bool started = !last.blocks.empty();
        const bool titled = !last.title.empty();
        if (!started && titled && is_same_title(item.text, last.title)) {
            continue;
        }
        if (item.level > 0 && item.level <= split_level && title == nullptr && (started || !titled)) {
            if (started) {
                chapters.push_back({item.text, {}});
            } else {
                last.title = item.text;
            }
            continue;
        }
        if (!started && !titled && breaks == nullptr) {
            last.title = item.text;
            continue;
        }
        add(last.blocks, Kind::heading, item.text);
    }
    return chapters;
}

int lowest_level(const std::vector<Item>& items) {
    int out = 0;
    for (const Item& item : items) {
        if (item.kind == Kind::heading && item.level > 0 && (out == 0 || item.level < out)) {
            out = item.level;
        }
    }
    return out;
}

int chapter_level(const std::vector<Item>& items) {
    std::map<int, int> counts;
    for (const Item& item : items) {
        if (item.kind == Kind::heading && item.level > 0) {
            ++counts[item.level];
        }
    }
    if (counts.empty()) {
        return 1;
    }
    const auto highest = counts.begin();
    return highest->second == 1 && counts.size() > 1 ? std::next(highest)->first : highest->first;
}

}  // namespace ded::books
