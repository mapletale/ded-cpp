// What the readers of the formats share.
#pragma once

#include <map>

#include "books.h"
#include "textutil.h"
#include "xml.h"
#include "zip.h"

namespace ded::books {

using Kind = Block::Kind;

// One paragraph: no invisible characters, single spaces.
Text clean(TextView text);
bool is_separator(TextView text);
// Skips empty text and repeated breaks.
void add(std::vector<Block>& blocks, Kind kind, TextView text = {});

// A piece of a document whose chapters are not known yet
struct Item {
    enum class Type { block, mark };  // mark: only a place that links point to
    Type type = Type::block;
    Kind kind = Kind::paragraph;
    Text text = {};
    int level = 0;               // of a heading, from 1; 0: not known
    std::vector<Text> ids = {};  // links to this place
};
Item heading(Text text, int level);
Item block(Kind kind, Text text = {});

// Headings of this level and above start chapters, or the places named in `breaks` (with titles).
std::vector<Chapter> split_into_chapters(const std::vector<Item>& items, int level,
                                         const Text& first_title = {},
                                         const std::map<Text, Text>* breaks = nullptr);
// The highest level, or the next one if the highest is used once, for the title of the book.
int chapter_level(const std::vector<Item>& items);
int lowest_level(const std::vector<Item>& items);  // the number of the highest heading, or 0

// Decoded, whatever the declaration says, and without it.
Text xml_text(ByteView data);
// Also repairs what careless programs write: "&nbsp;" and "&" alone. Throws xml::Error.
xml::Element parse_xml(TextView text);
std::vector<Item> html_items(TextView page);

Book read_fb2(ByteView data);
Book read_epub(const zip::Reader& archive);
Book read_docx(const zip::Reader& archive);
Book read_odt(const zip::Reader& archive);
Book read_html(TextView page);
Book read_markdown(TextView text);
Book read_text(TextView text);

// All matches of a pattern are replaced with what the function returns.
template <typename Pattern, typename Function>
Text replace_all(TextView text, const Pattern& pattern, const Function& function) {
    Text out;
    Index at = 0;
    for (const auto& match : pattern.find_all(text)) {
        out += text.substr(static_cast<size_t>(at), static_cast<size_t>(match.begin - at));
        out += function(match);
        at = match.end;
    }
    out += text.substr(static_cast<size_t>(at));
    return out;
}
inline Text part(TextView text, const textutil::Range& range) {
    return range.begin < 0 ? Text()
                           : Text(text.substr(static_cast<size_t>(range.begin),
                                              static_cast<size_t>(range.end - range.begin)));
}

}  // namespace ded::books
