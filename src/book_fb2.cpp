// FB2, the format of Russian electronic libraries.
#include <algorithm>

#include "book_parts.h"
#include "unicode.h"

namespace ded::books {
namespace {

using xml::Element;

// "[1]" from "{1}", or nothing if it is not a short mark of a note
Text note_mark(TextView text) {
    const Text mark = clean(text);
    return mark.empty() || mark.size() > 6 ? Text(text)
                                           : U"[" + Text(textutil::strip(mark, U"[]{}()*")) + U"]";
}

bool is_link_to_note(const Element& element) {
    if (element.local_name() != "a") {
        return false;
    }
    if (const Text* type = element.attribute("type"); type != nullptr && *type == U"note") {
        return true;
    }
    return std::any_of(element.attributes.begin(), element.attributes.end(), [](const auto& attribute) {
        return attribute.first.ends_with("href") && attribute.second.starts_with(U'#');
    });
}

void collect_text(const Element& parent, Text& out) {
    out += parent.text;
    for (const Element& element : parent.children) {
        if (is_link_to_note(element)) {
            out += note_mark(element.all_text());
        } else if (element.local_name() != "image") {
            collect_text(element, out);
        }
        out += element.tail;
    }
}

Text text_of(const Element* element) {
    Text out;
    if (element != nullptr) {
        collect_text(*element, out);
    }
    return clean(out);
}

Text title_of(const Element* title) {
    if (title == nullptr) {
        return {};
    }
    std::vector<Text> lines;
    for (const Element* p : title->all_children("p")) {
        if (Text line = text_of(p); !line.empty()) {
            lines.push_back(std::move(line));
        }
    }
    if (lines.size() < 2) {
        return lines.empty() ? text_of(title) : lines[0];
    }
    Text out;
    for (Text& line : lines) {
        line.erase(line.find_last_not_of(U'.') + 1);
        out += (&line == &lines.front() ? U"" : U". ") + line;
    }
    return out;
}

void add_block(const Element& element, std::vector<Block>& blocks, bool quote = false);

// A section inside a chapter, or with notes: "1. The text of the note"
void add_section(const Element& section, std::vector<Block>& blocks, bool notes = false) {
    const Text title = title_of(section.child("title"));
    bool first = true;
    for (const Element& element : section.children) {
        const auto tag = element.local_name();
        if (tag == "title") {
            if (!title.empty() && !notes) {
                add(blocks, Kind::heading, title);
            }
            continue;
        }
        if (tag == "section") {
            add_section(element, blocks, notes);
            continue;
        }
        if (notes && first && !title.empty() && tag == "p") {
            add(blocks, Kind::paragraph, title + (title.ends_with(U'.') ? U" " : U". ") + text_of(&element));
        } else {
            add_block(element, blocks);
        }
        first = false;
    }
    if (notes && first) {
        add(blocks, Kind::paragraph, title);
    }
}

void add_poem(const Element& poem, std::vector<Block>& blocks) {
    add(blocks, Kind::gap);
    for (const Element& element : poem.children) {
        const auto tag = element.local_name();
        if (tag == "title") {
            add(blocks, Kind::heading, title_of(&element));
        } else if (tag == "epigraph") {
            add_block(element, blocks);
        } else if (tag == "stanza") {
            for (const Element& line : element.children) {
                if (line.local_name() == "v") {
                    add(blocks, Kind::verse, U"    " + text_of(&line));
                } else if (line.local_name() == "title" || line.local_name() == "subtitle") {
                    add(blocks, Kind::heading, text_of(&line));
                }
            }
            add(blocks, Kind::gap);
        } else if (tag == "text-author" || tag == "date") {
            add(blocks, Kind::author, text_of(&element));
        }
    }
    add(blocks, Kind::gap);
}

void add_block(const Element& element, std::vector<Block>& blocks, bool quote) {
    const auto tag = element.local_name();
    if (tag == "subtitle") {
        const Text title = text_of(&element);
        add(blocks, is_separator(title) ? Kind::separator : Kind::heading, title);
    } else if (tag == "empty-line" || tag == "image") {
        return;  // the space between paragraphs comes from the reader
    } else if (tag == "poem") {
        add_poem(element, blocks);
    } else if (tag == "epigraph" || tag == "cite" || tag == "annotation") {
        for (const Element& inside : element.children) {
            add_block(inside, blocks, true);
        }
        add(blocks, Kind::gap);
    } else if (tag == "text-author") {
        add(blocks, Kind::author, text_of(&element));
    } else if (tag == "table") {
        for (const Element& row : element.children) {
            Text line;
            for (const Element& cell : row.children) {
                if (const Text words = text_of(&cell); !words.empty()) {
                    line += (line.empty() ? U"" : U" | ") + words;
                }
            }
            add(blocks, Kind::paragraph, line);
        }
    } else if (tag == "section") {
        add_section(element, blocks);
    } else {
        add(blocks, quote ? Kind::quote : Kind::paragraph, text_of(&element));
    }
}

void add_body(const Element& body, Book& book) {
    Chapter start;
    for (const Element& element : body.children) {
        const auto tag = element.local_name();
        if (tag != "title" && tag != "section" && tag != "image") {
            add_block(element, start.blocks);
        }
    }
    // The title of the first body repeats the author and the name of the book
    if (!book.chapters.empty()) {
        start.title = title_of(body.child("title"));
    }
    if (!start.blocks.empty() || !start.title.empty()) {
        book.chapters.push_back(std::move(start));
    }
    for (const Element* section : body.all_children("section")) {
        Chapter chapter{title_of(section->child("title")), {}};
        for (const Element& element : section->children) {
            if (element.local_name() != "title") {
                add_block(element, chapter.blocks);
            }
        }
        book.chapters.push_back(std::move(chapter));
    }
}

void read_description(const Element& info, Book& book) {
    book.title = text_of(info.child("book-title"));
    for (const Element* author : info.all_children("author")) {
        Text name;
        for (const char* field : {"first-name", "middle-name", "last-name"}) {
            if (const Text word = text_of(author->child(field)); !word.empty()) {
                name += (name.empty() ? U"" : U" ") + word;
            }
        }
        if (name.empty()) {
            name = text_of(author->child("nickname"));
        }
        if (!name.empty()) {
            book.author += (book.author.empty() ? U"" : U", ") + name;
        }
    }
}

// ------------------------------------------------------------ files with broken tags
Text between(TextView text, TextView begin, TextView end) {
    const size_t start = text.find(begin);
    const size_t stop = start == TextView::npos ? start : text.find(end, start + begin.size());
    return stop == TextView::npos ? Text()
                                  : Text(text.substr(start + begin.size(), stop - start - begin.size()));
}

Text without_tags(TextView text, TextView instead) {
    Text out;
    for (size_t at = 0; at < text.size();) {
        const size_t begin = std::min(text.find(U'<', at), text.size());
        const size_t end = text.find(U'>', begin);
        out += text.substr(at, begin - at);
        if (end == TextView::npos) {
            out += text.substr(begin);
            break;
        }
        out += end > begin + 1 ? instead : TextView(U"<>");
        at = end + 1;
    }
    return out;
}

void remove_all(Text& text, TextView begin, TextView end) {
    size_t at = 0;
    Text out;
    while (true) {
        const size_t start = text.find(begin, at);
        const size_t stop = start == Text::npos ? start : text.find(end, start);
        if (stop == Text::npos) {
            break;
        }
        out.append(text, at, start - at);
        at = stop + end.size();
    }
    out.append(text, at, Text::npos);
    text = std::move(out);
}

void rename_tag(Text& text, TextView from, TextView to) {
    Text out;
    for (size_t at = 0; at < text.size();) {
        const size_t start = std::min(text.find(U'<', at), text.size());
        out.append(text, at, start - at);
        if (start == text.size()) {
            break;
        }
        const size_t name = start + (start + 1 < text.size() && text[start + 1] == U'/' ? 2 : 1);
        out.append(text, start, name - start);
        at = name;
        if (TextView(text).substr(std::min(name, text.size())).starts_with(Text(from) + U">")) {
            out += to;
            at += from.size();
        }
    }
    text = std::move(out);
}

// Read as leniently as a web page.
Book read_broken(Text text) {
    Book book;
    book.title = clean(without_tags(between(text, U"<book-title>", U"</book-title>"), U""));
    book.author = clean(without_tags(between(text, U"<author>", U"</author>"), U" "));
    remove_all(text, U"<description>", U"</description>");
    remove_all(text, U"<binary", U"</binary>");
    for (const auto& [from, to] :
         std::initializer_list<std::pair<TextView, TextView>>{{U"title", U"h2"},
                                                              {U"subtitle", U"h4"},
                                                              {U"v", U"p"},
                                                              {U"text-author", U"p"},
                                                              {U"stanza", U"blockquote"},
                                                              {U"epigraph", U"blockquote"},
                                                              {U"cite", U"blockquote"}}) {
        rename_tag(text, from, to);
    }
    book.chapters = split_into_chapters(html_items(text), 2);
    return book;
}

}  // namespace

Book read_fb2(ByteView data) {
    const Text text = xml_text(data);
    Element root;
    try {
        root = parse_xml(text);
    } catch (const xml::Error&) {
        return read_broken(text);
    }
    Book book;
    if (const Element* description = root.child("description")) {
        if (const Element* info = description->child("title-info")) {
            read_description(*info, book);
        }
    }
    const auto name_of = [](const Element& body) {
        const Text* name = body.attribute("name");
        return name == nullptr ? Text() : unicode::lower(*name);
    };
    std::vector<const Element*> notes;
    const std::vector<const Element*> bodies = root.all_children("body");
    for (const Element* body : bodies) {
        const Text name = name_of(*body);
        if (body != bodies.front() && (name == U"notes" || name == U"comments" || name == U"footnotes")) {
            notes.push_back(body);
        } else {
            add_body(*body, book);
        }
    }
    for (const Element* body : notes) {
        Chapter chapter{title_of(body->child("title")), {}};
        if (chapter.title.empty()) {
            chapter.title = name_of(*body) == U"notes" ? U"Notes" : U"Comments";
        }
        for (const Element* section : body->all_children("section")) {
            add_section(*section, chapter.blocks, true);
        }
        book.chapters.push_back(std::move(chapter));
    }
    return book;
}

}  // namespace ded::books
