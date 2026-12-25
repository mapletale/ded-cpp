// Books in FB2, FB2.ZIP, EPUB, DOCX, ODT, HTML, Markdown and plain text.
//
// All of them become the same simple model: chapters of headings, paragraphs, verse, quotes and
// breaks. Pictures and fonts are left out.
#pragma once

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <vector>

#include "encodings.h"

namespace ded::books {

class Error : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Block {
    enum class Kind : uint8_t {
        heading,  // inside a chapter
        paragraph,
        verse,  // a line that stays a line
        quote,
        author,     // of a quote
        gap,        // an empty line, between verses
        separator,  // "* * *"
    };
    Kind kind;
    Text text;
    bool operator==(const Block&) const = default;
};
struct Chapter {
    Text title;  // may be empty
    std::vector<Block> blocks;
};
struct Book {
    Text title;
    Text author;
    std::vector<Chapter> chapters;
};

// By the name: files that are always opened for reading.
bool is_book(const std::filesystem::path& file);

// The name tells the format. The encoding matters for HTML, Markdown and plain text; it is guessed
// if there is none. Throws Error.
Book read(const std::filesystem::path& name, ByteView data, std::optional<Encoding> encoding = std::nullopt);

}  // namespace ded::books
