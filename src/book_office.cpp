// Documents of Word and LibreOffice.
#include <algorithm>

#include "book_parts.h"
#include "pattern.h"
#include "unicode.h"

namespace ded::books {
namespace {

using xml::Element;

constexpr int kMostSpaces = 200;  // in one place

std::optional<Element> parse_file(const zip::Reader& archive, const std::string& name) {
    const auto data = archive.read(name);
    return data ? std::optional(parse_xml(xml_text(*data))) : std::nullopt;
}

Element parse_main(const zip::Reader& archive, const std::string& name) {
    auto root = parse_file(archive, name);
    if (!root) {
        throw Error("no text in the document");
    }
    return std::move(*root);
}

std::optional<int> to_number(const Text* text) {
    if (text == nullptr) {
        return std::nullopt;
    }
    const std::string digits = unicode::to_utf8(textutil::strip(*text));
    if (digits.empty() || digits.size() > 6 || digits.find_first_not_of("0123456789") != std::string::npos) {
        return std::nullopt;
    }
    return std::stoi(digits);
}

bool is_blank(TextView text) {
    return textutil::strip(text).empty();
}

Text on_one_line(Text text) {
    std::replace(text.begin(), text.end(), U'\n', U' ');
    return text;
}

// A paragraph; several lines in it are verse.
void add_lines(const Text& text, Kind kind, std::vector<Item>& items) {
    std::vector<Text> lines = textutil::split_lines(text);
    std::erase_if(lines, is_blank);
    if (lines.size() == 1) {
        items.push_back(block(kind, lines[0]));
    } else if (!lines.empty()) {
        for (const Text& line : lines) {
            items.push_back(block(Kind::verse, U"  " + clean(line)));
        }
        items.push_back(block(Kind::gap));
    }
}

void add_table_row(const std::vector<Text>& cells, std::vector<Item>& items) {
    Text line;
    for (const Text& cell : cells) {
        if (!cell.empty()) {
            line += (line.empty() ? U"" : U" | ") + cell;
        }
    }
    if (!line.empty()) {
        items.push_back(block(Kind::paragraph, line));
    }
}

// ------------------------------------------------------------ DOCX
using Styles = std::map<Text, Text>;  // names by their numbers

Text word_text(const Element& paragraph) {
    Text out;
    paragraph.visit([&](const Element& element) {
        const auto tag = element.local_name();
        if (tag == "t") {
            out += element.text;
        } else if (tag == "tab") {
            out += U' ';
        } else if (tag == "br" || tag == "cr") {
            const Text* type = element.local_attribute("type");
            if (type == nullptr || (*type != U"page" && *type != U"column")) {
                out += U'\n';
            }
        } else if (tag == "noBreakHyphen") {
            out += U'-';
        }
    });
    return out;
}

int word_level(const Element& paragraph, const Styles& styles) {
    const Element* properties = paragraph.child("pPr");
    if (properties == nullptr) {
        return 0;
    }
    if (const Element* style = properties->child("pStyle")) {
        const Text* id = style->local_attribute("val");
        const auto known = styles.find(id == nullptr ? Text() : *id);
        Text name = known != styles.end() ? known->second : id == nullptr ? Text() : unicode::lower(*id);
        std::replace(name.begin(), name.end(), U'_', U' ');
        static const Pattern heading(U"^(?:heading|заголовок|titre|überschrift)\\s*(\\d)",
                                     {.match_case = true, .whole_word = false, .regex = true});
        if (const auto match = heading.search(name)) {
            return static_cast<int>(name[static_cast<size_t>(match->groups[1].begin)] - U'0');
        }
        if (name == U"title" || name == U"название" || name == U"заголовок") {
            return 1;
        }
    }
    if (const Element* outline = properties->child("outlineLvl")) {
        if (const auto level = to_number(outline->local_attribute("val"))) {
            return *level + 1;
        }
    }
    return 0;
}

void add_word_paragraph(const Element& paragraph, const Styles& styles, std::vector<Item>& items) {
    const Text text = word_text(paragraph);
    if (is_blank(text)) {
        return;
    }
    if (const int level = word_level(paragraph, styles); level > 0) {
        items.push_back(heading(on_one_line(text), level));
    } else {
        add_lines(text, Kind::paragraph, items);
    }
}

void add_word_table(const Element& table, std::vector<Item>& items) {
    table.visit([&](const Element& row) {
        if (row.local_name() != "tr") {
            return;
        }
        std::vector<Text> cells;
        row.visit([&](const Element& cell) {
            if (cell.local_name() != "tc") {
                return;
            }
            Text words;
            cell.visit([&](const Element& paragraph) {
                if (paragraph.local_name() == "p") {
                    words += (words.empty() ? U"" : U" ") + clean(word_text(paragraph));
                }
            });
            cells.emplace_back(textutil::strip(words));
        });
        add_table_row(cells, items);
    });
}

Styles read_styles(const zip::Reader& archive) {
    Styles out;
    if (const auto root = parse_file(archive, "word/styles.xml")) {
        root->visit([&](const Element& style) {
            const Text* id = style.local_attribute("styleId");
            if (style.local_name() == "style" && id != nullptr) {
                const Element* name = style.child("name");
                const Text* value = name == nullptr ? nullptr : name->local_attribute("val");
                out[*id] = unicode::lower(value == nullptr ? *id : *value);
            }
        });
    }
    return out;
}

// The title and the author; without them the document is readable too.
void read_properties(const zip::Reader& archive, const std::string& file, std::string_view author,
                     Book& book) {
    try {
        if (const auto root = parse_file(archive, file)) {
            root->visit([&](const Element& element) {
                if (element.local_name() == "title" && !element.text.empty()) {
                    book.title = element.text;
                } else if (element.local_name() == author && book.author.empty()) {
                    book.author = element.text;
                }
            });
        }
    } catch (const xml::Error&) {  // NOLINT
    }
}

// ------------------------------------------------------------ ODT
void collect_office_text(const Element& parent, Text& out) {
    for (const Element& element : parent.children) {
        const auto tag = element.local_name();
        if (tag == "s") {
            const Text* count = element.local_attribute("c");
            out += Text(static_cast<size_t>(
                            std::min(count == nullptr ? 1 : to_number(count).value_or(1), kMostSpaces)),
                        U' ');
        } else if (tag == "tab") {
            out += U' ';
        } else if (tag == "line-break") {
            out += U'\n';
        } else if (tag == "note-citation") {
            out += U"[" + Text(textutil::strip(element.all_text())) + U"]";
        } else if (tag != "note-body" && tag != "frame" && tag != "annotation" && tag != "tracked-changes" &&
                   tag != "bookmark-ref") {
            out += element.text;
            collect_office_text(element, out);
        }
        out += element.tail;
    }
}

Text office_text(const Element& element) {
    Text out = element.text;
    collect_office_text(element, out);
    return out;
}

void add_office_items(const Element& parent, std::vector<Item>& items) {
    for (const Element& element : parent.children) {
        const auto tag = element.local_name();
        if (tag == "h") {
            const Text* level = element.local_attribute("outline-level");
            if (Text text = on_one_line(office_text(element)); !is_blank(text)) {
                items.push_back(heading(std::move(text), to_number(level).value_or(1)));
            }
        } else if (tag == "p") {
            add_lines(office_text(element), Kind::paragraph, items);
        } else if (tag == "table-row") {
            std::vector<Text> cells;
            for (const Element* cell : element.all_children("table-cell")) {
                cells.push_back(clean(office_text(*cell)));
            }
            add_table_row(cells, items);
        } else if (tag == "list" || tag == "list-item" || tag == "list-header" || tag == "section" ||
                   tag == "table" || tag == "table-cell" || tag == "table-header-rows" ||
                   tag == "table-rows") {
            add_office_items(element, items);
        }
    }
}

}  // namespace

Book read_docx(const zip::Reader& archive) {
    const Element root = parse_main(archive, "word/document.xml");
    const Styles styles = read_styles(archive);
    Book book;
    read_properties(archive, "docProps/core.xml", "creator", book);
    std::vector<Item> items;
    if (const Element* body = root.child("body")) {
        for (const Element& element : body->children) {
            if (element.local_name() == "p") {
                add_word_paragraph(element, styles, items);
            } else if (element.local_name() == "tbl") {
                add_word_table(element, items);
            }
        }
    }
    book.chapters = split_into_chapters(items, chapter_level(items));
    return book;
}

Book read_odt(const zip::Reader& archive) {
    const Element root = parse_main(archive, "content.xml");
    Book book;
    read_properties(archive, "meta.xml", "initial-creator", book);
    const Element* body = root.child("body");
    const Element* text = body == nullptr ? nullptr : body->child("text");
    if (text == nullptr) {
        throw Error("no text in the document");
    }
    std::vector<Item> items;
    add_office_items(*text, items);
    book.chapters = split_into_chapters(items, chapter_level(items));
    return book;
}

}  // namespace ded::books
