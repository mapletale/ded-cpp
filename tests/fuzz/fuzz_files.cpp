// Any bytes as a text file: what is opened and saved without changes is the same file.
#include "encodings.h"
#include "fuzz.h"
#include "recovery.h"
#include "text_format.h"
#include "textutil.h"

using namespace ded;

namespace {

void check(ByteView data, std::optional<Encoding> encoding) {
    const DecodedText text = decode_text(data, encoding);
    REQUIRE(!text.lines.empty());
    for (const Text& line : text.lines) {
        REQUIRE(line.find(U'\n') == Text::npos || text.format.line_end == LineEnd::cr);
    }
    const Text whole = textutil::join({text.lines.begin(), text.lines.end()}, U"\n");
    REQUIRE(recovery::unpack(recovery::pack(text.lines)) == whole);
    Bytes saved;
    try {
        saved = encode_text(text.lines, text.format);
    } catch (const encodings::CannotEncode&) {
        REQUIRE(text.lossy);
        return;
    }
    if (!text.lossy && !text.mixed_line_ends) {
        // Only a missing mark of the byte order is added
        const bool marked =
            text.format.encoding == Encoding::utf16 || text.format.encoding == Encoding::utf8_bom;
        REQUIRE(saved == data || (marked && saved.ends_with(data) && saved.size() <= data.size() + 3));
    }
    const DecodedText again = decode_text(saved, text.format.encoding);
    REQUIRE((again.lines == text.lines) ==
            (textutil::join({again.lines.begin(), again.lines.end()}, U"\n") == whole));
    REQUIRE(again.lines == text.lines);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    const ByteView data(reinterpret_cast<const char*>(bytes), size);
    check(data, std::nullopt);
    for (const Encoding encoding : encodings::all()) {
        check(data, encoding);
        encodings::detect_again(data, encoding);
    }
    return 0;
}
