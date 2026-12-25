// Damaged books. For archives the input is the content of the files: a random change of a packed file
// would only break its checksum.
#include <chrono>

#include "books.h"
#include "fuzz.h"
#include "page_layout.h"
#include "zip.h"

using namespace ded;

namespace {

constexpr const char* kNames[] = {"a.fb2",  "a.html", "a.md",  "a.txt",
                                  "a.epub", "a.docx", "a.odt", "a.fb2.zip"};
constexpr const char* kEpub[] = {
    "META-INF/container.xml", "o/p.opf", "o/a.xhtml", "o/b.xhtml", "o/toc.ncx", "o/nav.xhtml"};
constexpr const char* kDocx[] = {"word/document.xml", "word/styles.xml", "docProps/core.xml"};
constexpr const char* kOdt[] = {"content.xml", "meta.xml", "styles.xml"};
constexpr const char* kFb2[] = {"a.fb2"};

Bytes archive_of(ByteView input, std::span<const char* const> names) {
    std::vector<zip::File> files;
    for (const char* name : names) {
        const size_t end = std::min(input.find('\0'), input.size());  // no format allows a zero byte
        files.push_back({name, Bytes(input.substr(0, end))});
        input.remove_prefix(std::min(end + 1, input.size()));
    }
    return zip::pack(files);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    if (size < 2) {
        return 0;
    }
    const size_t kind = bytes[0] % 16U;
    const ByteView input(reinterpret_cast<const char*>(bytes) + 1, size - 1);
    Bytes data(input);
    if (kind == 4) {
        data = archive_of(input, kEpub);
    } else if (kind == 5) {
        data = archive_of(input, kDocx);
    } else if (kind == 6) {
        data = archive_of(input, kOdt);
    } else if (kind == 7) {
        data = archive_of(input, kFb2);
    }
    books::Book book;
    try {
        book = books::read(kNames[kind % 8], data);
    } catch (const books::Error&) {
        return 0;
    }
    for (const auto& [width, height] : {std::pair<Index, Index>{10, 3}, {66, 20}}) {
        const auto lines = books::lay_out(book, width, kind >= 8);
        Index at = 0;
        for (const textutil::Range& page : books::paginate(lines, height)) {
            REQUIRE(page.begin >= at && page.end >= page.begin && page.end <= std::ssize(lines));
            REQUIRE(page.end - page.begin <= height);
            for (Index i = at; i < page.begin; ++i) {  // only empty lines may be left out
                REQUIRE(lines[static_cast<size_t>(i)].text.empty());
            }
            at = page.end;
        }
    }
    return 0;
}
