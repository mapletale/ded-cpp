// XML and HTML inside books, EPUB and web pages.
#include <algorithm>
#include <array>
#include <set>
#include <utility>

#include "book_parts.h"
#include "html_text.h"
#include "pattern.h"
#include "unicode.h"

namespace ded::books {
namespace {

Pattern regex(TextView expression, bool match_case = true) {
    return {expression, {.match_case = match_case, .whole_word = false, .regex = true}};
}

bool one_of(TextView tag, std::initializer_list<TextView> tags) {
    return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

bool is_block(TextView tag) {
    return one_of(tag, {U"p",       U"div",   U"li",     U"dd",      U"dt",      U"blockquote", U"section",
                        U"article", U"aside", U"header", U"footer",  U"figure",  U"figcaption", U"table",
                        U"tr",      U"td",    U"th",     U"ul",      U"ol",      U"dl",         U"body",
                        U"nav",     U"main",  U"center", U"address", U"caption", U"hgroup",     U"h1",
                        U"h2",      U"h3",    U"h4",     U"h5",      U"h6",      U"pre",        U"hr",
                        U"tbody",   U"thead", U"tfoot"});
}
bool is_skipped(TextView tag) {
    return one_of(tag,
                  {U"script", U"style", U"head", U"title", U"svg", U"math", U"object", U"video", U"audio",
                   U"iframe", U"noscript", U"template", U"button", U"select", U"map", U"canvas"});
}
bool is_void(TextView tag) {
    return one_of(tag, {U"br", U"hr", U"img", U"image", U"meta", U"link", U"input", U"col", U"area", U"base",
                        U"wbr", U"source"});
}
int heading_level(TextView tag) {
    return tag.size() == 2 && tag[0] == U'h' && tag[1] >= U'1' && tag[1] <= U'6'
               ? static_cast<int>(tag[1] - U'0')
               : 0;
}

// Marks around superscripts while the text is collected
constexpr char32_t kRaised = 0;
constexpr char32_t kLowered = 1;

class PageReader {
  public:
    std::vector<Item> read(TextView page);

  private:
    void start(const Text& tag, const std::vector<html::Attribute>& attributes);
    void end(const Text& tag);
    void flush();
    void add(Item item) {
        item.ids = std::exchange(ids_, {});
        items_.push_back(std::move(item));
    }

    std::vector<Item> items_;
    Text text_;
    std::vector<Text> ids_;
    int skipped_ = 0;  // how deep in tags that are not shown
    int quote_ = 0;
    int preformatted_ = 0;
    int heading_ = 0;  // the level, inside of a heading
    int raised_ = 0;
    struct ListOfItems {
        bool numbered;
        int count = 0;
    };
    std::vector<ListOfItems> lists_;
};

void PageReader::flush() {
    const Text text = std::exchange(text_, {});
    const std::vector<Text> lines = textutil::split_lines(text);
    if (preformatted_ > 0) {
        for (const Text& line : lines) {
            add(block(Kind::verse, line));
        }
        return;
    }
    const auto mark = [&] {
        if (!ids_.empty()) {
            add({.type = Item::Type::mark});
        }
    };
    if (heading_ > 0) {
        Text title = clean(text);
        if (title.empty()) {
            mark();
        } else {
            add(books::heading(std::move(title), heading_));
        }
        return;
    }
    std::vector<Text> full;
    for (const Text& line : lines) {
        if (Text words = clean(line); !words.empty()) {
            full.push_back(std::move(words));
        }
    }
    if (full.empty()) {
        mark();
    } else if (full.size() == 1) {
        add(block(quote_ > 0 ? Kind::quote : Kind::paragraph, full[0]));
    } else {
        if (!items_.empty() && items_.back().type == Item::Type::block && items_.back().kind == Kind::verse) {
            items_.push_back(block(Kind::gap));
        }
        for (const Text& line : full) {
            add(block(Kind::verse, (quote_ > 0 ? U"    " : U"  ") + line));
        }
        items_.push_back(block(Kind::gap));
    }
}

void PageReader::start(const Text& tag, const std::vector<html::Attribute>& attributes) {
    if (tag == U"body") {
        skipped_ = 0;  // <head> was never closed, which HTML allows
    }
    if (skipped_ > 0) {
        skipped_ += is_skipped(tag) ? 1 : 0;
        return;
    }
    if (is_skipped(tag)) {
        skipped_ = 1;
        return;
    }
    const auto value = [&](TextView name) {
        const auto found =
            std::find_if(attributes.rbegin(), attributes.rend(),
                         [&](const html::Attribute& attribute) { return attribute.name == name; });
        return found == attributes.rend() ? Text() : found->value;
    };
    if (Text id = value(U"id"); !id.empty()) {
        ids_.push_back(std::move(id));
    }
    if (Text name = value(U"name"); tag == U"a" && !name.empty()) {
        ids_.push_back(std::move(name));
    }
    if (tag == U"br") {
        text_ += U'\n';
    } else if (tag == U"hr") {
        flush();
        items_.push_back(block(Kind::separator));
    } else if (tag == U"sup") {
        ++raised_;
        text_ += kRaised;
    } else if (is_block(tag)) {
        flush();
        if (const int level = heading_level(tag); level > 0) {
            heading_ = level;
        } else if (tag == U"blockquote") {
            ++quote_;
        } else if (tag == U"pre") {
            ++preformatted_;
        } else if (tag == U"ul" || tag == U"ol") {
            lists_.push_back({tag == U"ol"});
        } else if (tag == U"li") {
            const int number = lists_.empty() ? 0 : ++lists_.back().count;
            text_ += number > 0 && lists_.back().numbered ? unicode::from_utf8(std::to_string(number)) + U". "
                                                          : Text(U"\u2022 ");
        }
    }
}

void PageReader::end(const Text& tag) {
    if (skipped_ > 0) {
        skipped_ -= is_skipped(tag) ? 1 : 0;
        return;
    }
    if (tag == U"sup" && raised_ > 0) {
        --raised_;
        text_ += kLowered;
        return;
    }
    if (!is_block(tag)) {
        return;
    }
    flush();
    if (heading_level(tag) > 0) {
        heading_ = 0;
    } else if (tag == U"blockquote") {
        quote_ = std::max(0, quote_ - 1);
    } else if (tag == U"pre") {
        preformatted_ = std::max(0, preformatted_ - 1);
    } else if ((tag == U"ul" || tag == U"ol") && !lists_.empty()) {
        lists_.pop_back();
    }
}

// Numbers of notes become "[1]", other superscripts are ordinary text.
Text show_notes(const Text& text) {
    static const Pattern raised = regex(U"\\x00\\s*([^\\x00\\x01]{1,6}?)\\s*\\x01");
    static const Pattern number = regex(U"^[\\[(]?\\w{1,4}[\\])]?\\z");
    Text out = replace_all(text, raised, [&](const Pattern::Match& match) {
        const Text inside = part(text, match.groups[1]);
        const TextView note = textutil::strip(inside);
        return number.search(note) ? U"[" + Text(textutil::strip(note, U"[]()")) + U"]" : inside;
    });
    std::erase_if(out, [](char32_t ch) { return ch == kRaised || ch == kLowered; });
    return out;
}

std::vector<Item> PageReader::read(TextView page) {
    html::Handler handler;
    handler.start = [this](const Text& tag, const std::vector<html::Attribute>& attributes,
                           bool is_complete) {
        if (is_complete && is_skipped(tag)) {
            return;  // no end tag will follow
        }
        start(tag, attributes);
        if (is_complete && !is_void(tag)) {
            end(tag);
        }
    };
    handler.end = [this](const Text& tag) { end(tag); };
    handler.text = [this](Text text) {
        if (skipped_ > 0) {
            return;
        }
        if (preformatted_ == 0) {
            std::replace(text.begin(), text.end(), U'\n', U' ');
        }
        text_ += text;
    };
    html::parse(page, handler);
    flush();
    for (Item& item : items_) {
        if (item.text.find_first_of(TextView(U"\0\1", 2)) != Text::npos) {
            item.text = show_notes(item.text);
        }
    }
    return std::move(items_);
}

// ------------------------------------------------------------ names inside an archive
Text decode_link(TextView link) {  // "%20"
    const Bytes data = unicode::to_utf8(link);
    const auto digit = [&](size_t i) {
        const char ch = i < data.size() ? data[i] : ' ';
        return ch >= '0' && ch <= '9'   ? ch - '0'
               : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
               : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                        : -1;
    };
    Bytes out;
    for (size_t i = 0; i < data.size(); ++i) {
        if (data[i] == '%' && digit(i + 1) >= 0 && digit(i + 2) >= 0) {
            out += static_cast<char>(digit(i + 1) * 16 + digit(i + 2));
            i += 2;
        } else {
            out += data[i];
        }
    }
    return unicode::from_utf8(out);
}

// A link from a file in the folder, without "." and ".."
std::string join_names(const std::string& folder, const std::string& link) {
    const std::string full = link.starts_with('/') || folder.empty() ? link : folder + "/" + link;
    std::vector<std::string> parts;
    for (size_t at = 0; at <= full.size();) {
        const size_t end = std::min(full.find('/', at), full.size());
        const std::string name = full.substr(at, end - at);
        if (name == ".." && !parts.empty() && parts.back() != "..") {
            parts.pop_back();
        } else if (!name.empty() && name != ".") {
            parts.push_back(name);
        }
        at = end + 1;
    }
    std::string out;
    for (const std::string& name : parts) {
        out += (out.empty() ? "" : "/") + name;
    }
    return out;
}

std::string folder_of(const std::string& file) {
    const size_t slash = file.rfind('/');
    return slash == std::string::npos ? "" : file.substr(0, slash);
}

std::set<Text> words_in(TextView text) {
    static const Pattern word = regex(U"\\w+");
    std::set<Text> out;
    const Text small = unicode::lower(text);
    for (const Pattern::Match& match : word.find_all(small)) {
        out.insert(part(small, {match.begin, match.end}));
    }
    return out;
}

Text attribute_or_empty(const xml::Element& element, std::string_view name) {
    const Text* value = element.attribute(name);
    return value == nullptr ? Text() : *value;
}

// ------------------------------------------------------------ the table of contents of an EPUB
struct Link {
    std::string file;
    Text place;  // in the file; empty: its start
    Text title;
};

Link link_to(TextView address, const std::string& from, Text title) {
    const Text link = decode_link(address);
    const size_t sign = std::min(link.find(U'#'), link.size());
    const std::string file = unicode::to_utf8(link.substr(0, sign));
    return {file.empty() ? from : join_names(folder_of(from), file),
            sign < link.size() ? link.substr(sign + 1) : Text(), std::move(title)};
}

std::optional<xml::Element> parse_file(const zip::Reader& archive, const std::string& name) {
    try {
        if (const auto data = archive.read(name)) {
            return parse_xml(xml_text(*data));
        }
    } catch (const xml::Error&) {  // NOLINT: the book is readable without this file
    }
    return std::nullopt;
}

void read_navigation(const xml::Element& page, const std::string& file, std::vector<Link>& out) {
    page.visit([&](const xml::Element& nav) {
        if (nav.local_name() != "nav" || !out.empty()) {
            return;
        }
        for (const auto& [name, value] : nav.attributes) {
            if (name.ends_with("type")) {
                const std::vector<Text> types = textutil::split_words(value);
                if (std::find(types.begin(), types.end(), U"toc") == types.end()) {
                    return;
                }
                break;
            }
        }
        nav.visit([&](const xml::Element& a) {
            const Text address = attribute_or_empty(a, "href");
            if (a.local_name() == "a" && !address.empty()) {
                if (Text title = clean(a.all_text()); !title.empty()) {
                    out.push_back(link_to(address, file, std::move(title)));
                }
            }
        });
    });
}

void read_old_contents(const xml::Element& contents, const std::string& file, std::vector<Link>& out) {
    contents.visit([&](const xml::Element& point) {
        const xml::Element* label = point.child("navLabel");
        const xml::Element* target = point.child("content");
        if (point.local_name() != "navPoint" || label == nullptr || target == nullptr) {
            return;
        }
        if (Text title = clean(label->all_text()); !title.empty()) {
            out.push_back(link_to(attribute_or_empty(*target, "src"), file, std::move(title)));
        }
    });
}

// The level of the headings that the table of contents points at, or 0
int linked_level(const std::vector<Item>& items, const std::map<Text, Text>& breaks) {
    int out = 0;
    bool pending = false;
    for (const Item& item : items) {
        pending = pending || std::any_of(item.ids.begin(), item.ids.end(),
                                         [&](const Text& id) { return breaks.contains(id); });
        if (item.type == Item::Type::mark) {
            continue;
        }
        if (item.kind == Kind::heading && pending) {
            out = out == 0 ? item.level : std::min(out, item.level);
            pending = false;
        } else if (item.kind == Kind::paragraph || item.kind == Kind::verse || item.kind == Kind::quote) {
            pending = false;
        }
    }
    return out;
}

// A first page that only repeats the title and the author
void drop_title_page(Book& book) {
    if (book.chapters.empty()) {
        return;
    }
    const Chapter& chapter = book.chapters.front();
    std::set<Text> words = words_in(book.title + U" " + book.author);
    if (words.empty() || chapter.blocks.size() > 6 || (chapter.blocks.empty() && chapter.title.empty())) {
        return;
    }
    words.insert({U"by", U"the", U"a", U"of"});
    const auto is_known = [&](const Text& text) {
        const std::set<Text> here = words_in(text);
        return std::includes(words.begin(), words.end(), here.begin(), here.end());
    };
    if (is_known(chapter.title) && std::all_of(chapter.blocks.begin(), chapter.blocks.end(),
                                               [&](const Block& one) { return is_known(one.text); })) {
        book.chapters.erase(book.chapters.begin());
    }
}

struct Package {
    std::vector<std::string> pages;  // in the order of reading
    std::string navigation;
    std::string old_contents;
};

Package read_package(const xml::Element& root, const std::string& folder, Book& book) {
    if (const xml::Element* data = root.child("metadata")) {
        data->visit([&](const xml::Element& element) {
            if (element.local_name() == "title" && book.title.empty()) {
                book.title = clean(element.all_text());
            } else if (element.local_name() == "creator") {
                const Text name = clean(element.all_text());
                if (!name.empty() && book.author.find(name) == Text::npos) {
                    book.author += (book.author.empty() ? U"" : U", ") + name;
                }
            }
        });
    }
    Package out;
    struct File {
        std::string name;
        Text type;
    };
    std::map<Text, File> files;
    if (const xml::Element* list = root.child("manifest")) {
        for (const xml::Element* item : list->all_children("item")) {
            const std::string name =
                join_names(folder, unicode::to_utf8(decode_link(attribute_or_empty(*item, "href"))));
            const Text type = attribute_or_empty(*item, "media-type");
            files.insert_or_assign(attribute_or_empty(*item, "id"), File{name, type});
            const std::vector<Text> properties =
                textutil::split_words(attribute_or_empty(*item, "properties"));
            if (std::find(properties.begin(), properties.end(), U"nav") != properties.end()) {
                out.navigation = name;
            }
            if (type == U"application/x-dtbncx+xml") {
                out.old_contents = name;
            }
        }
    }
    const xml::Element* spine = root.child("spine");
    if (spine == nullptr) {
        return out;
    }
    if (const auto found = files.find(attribute_or_empty(*spine, "toc"));
        out.old_contents.empty() && found != files.end()) {
        out.old_contents = found->second.name;
    }
    for (const xml::Element* item : spine->all_children("itemref")) {
        const auto found = files.find(attribute_or_empty(*item, "idref"));
        if (found == files.end()) {
            continue;
        }
        const Text name = unicode::lower(unicode::from_utf8(found->second.name));
        if (found->second.type.find(U"html") != Text::npos || name.ends_with(U".html") ||
            name.ends_with(U".htm") || name.ends_with(U".xhtml") || name.ends_with(U".xml")) {
            out.pages.push_back(found->second.name);
        }
    }
    return out;
}

std::string find_package(const zip::Reader& archive) {
    if (const auto data = archive.read("META-INF/container.xml")) {
        std::string out;
        parse_xml(xml_text(*data)).visit([&](const xml::Element& element) {
            if (element.local_name() == "rootfile" && out.empty()) {
                out = unicode::to_utf8(attribute_or_empty(element, "full-path"));
            }
        });
        if (!out.empty()) {
            return out;
        }
    }
    for (const std::string& name : archive.names()) {
        if (unicode::lower(unicode::from_utf8(name)).ends_with(U".opf")) {
            return name;
        }
    }
    throw Error("not an EPUB: no package file");
}

void add_page(Book& book, TextView page, const std::vector<Link>& links) {
    const std::vector<Item> items = html_items(page);
    Text first_title;
    std::map<Text, Text> breaks;
    for (const Link& link : links) {
        if (!link.place.empty()) {
            breaks[link.place] = link.title;
        } else if (first_title.empty()) {
            first_title = link.title;
        }
    }
    const int level = !breaks.empty() ? linked_level(items, breaks) : links.empty() ? 1 : 0;
    std::vector<Chapter> chapters =
        split_into_chapters(items, level, first_title, breaks.empty() ? nullptr : &breaks);
    auto first = chapters.begin();
    if (first->title.empty() && !book.chapters.empty()) {
        // What is not in the table of contents goes on with the chapter before it
        auto& before = book.chapters.back().blocks;
        if (!first->blocks.empty()) {
            add(before, Kind::gap);
            before.insert(before.end(), first->blocks.begin(), first->blocks.end());
        }
        ++first;
    }
    book.chapters.insert(book.chapters.end(), std::make_move_iterator(first),
                         std::make_move_iterator(chapters.end()));
}

}  // namespace

std::vector<Item> html_items(TextView page) {
    return PageReader().read(page);
}

Book read_html(TextView page) {
    const std::vector<Item> items = html_items(page);
    static const Pattern title = regex(U"<title[^>]*>", false);
    static const Pattern title_end = regex(U"</title>", false);
    Book book;
    if (const auto begin = title.search(page)) {
        if (const auto end = title_end.search(page, begin->end)) {
            book.title = html::unescape(clean(part(page, {begin->end, end->begin})));
        }
    }
    book.chapters = split_into_chapters(items, chapter_level(items));
    return book;
}

Book read_epub(const zip::Reader& archive) {
    const std::string package_name = find_package(archive);
    const auto package_data = archive.read(package_name);
    if (!package_data) {
        throw Error("not an EPUB: no package file");
    }
    Book book;
    const Package package = read_package(parse_xml(xml_text(*package_data)), folder_of(package_name), book);
    std::vector<Link> links;
    if (const auto page = parse_file(archive, package.navigation)) {
        read_navigation(*page, package.navigation, links);
    }
    if (links.empty()) {
        if (const auto contents = parse_file(archive, package.old_contents)) {
            read_old_contents(*contents, package.old_contents, links);
        }
    }
    std::map<std::string, std::vector<Link>> links_to;
    for (Link& link : links) {
        links_to[link.file].push_back(std::move(link));
    }
    for (const std::string& name : package.pages) {
        if (const auto data = archive.read(name)) {
            add_page(book, xml_text(*data), links_to[name]);
        }
    }
    drop_title_page(book);
    return book;
}

// ------------------------------------------------------------ XML
Text xml_text(ByteView data) {
    // The program must look into the declaration itself: Russian books are often in windows-1251
    std::optional<Encoding> encoding;
    const Text start = encodings::decode(data.substr(0, 200), Encoding::latin1);
    static const Pattern declaration =
        regex(U"^\\s*(?:\u00EF\u00BB\u00BF)?<\\?xml[^>]*?encoding\\s*=\\s*[\"']([A-Za-z0-9_.:-]+)[\"']");
    if (const auto match = declaration.search(start)) {
        encoding = encodings::from_name(unicode::to_utf8(part(start, match->groups[1])));
    }
    // Files that say windows-1251 but are in UTF-8 are common
    if (unicode::is_utf8(data) && (encoding != Encoding::utf16)) {
        encoding = Encoding::utf8;
    }
    Text text = encodings::decode(data, encoding.value_or(Encoding::utf8));
    if (std::any_of(text.begin(), text.end(), [](char32_t ch) { return ch >= 0xD800 && ch <= 0xDFFF; })) {
        text = encodings::decode(data, encodings::detect(data));
    }
    text.erase(0, text.find_first_not_of(U'\uFEFF'));
    static const Pattern header = regex(U"^\\s*<\\?xml[^>]*\\?>");
    if (const auto match = header.match_at(text, 0)) {
        text.erase(0, static_cast<size_t>(match->end));
    }
    return text;
}

namespace {

Text repair(TextView text) {
    static const Pattern entity = regex(U"&(#?\\w+);");
    static const Pattern alone = regex(U"&(?!(?:amp|lt|gt|quot|apos|#\\d+|#x[0-9a-fA-F]+);)");
    const Text known = replace_all(text, entity, [&](const Pattern::Match& match) {
        const Text name = part(text, match.groups[1]);
        if (name.starts_with(U'#') || one_of(name, {U"amp", U"lt", U"gt", U"quot", U"apos"})) {
            return part(text, {match.begin, match.end});
        }
        const Text value = html::unescape(U"&" + name + U";");
        return value.starts_with(U'&') ? Text() : html::escape(value, false);
    });
    return replace_all(known, alone, [](const Pattern::Match&) { return Text(U"&amp;"); });
}

}  // namespace

xml::Element parse_xml(TextView text) {
    try {
        return xml::parse(text);
    } catch (const xml::Error&) {
        return xml::parse(repair(text));
    }
}

}  // namespace ded::books
