// Any bytes from the terminal. The keys must not depend on the pieces in which the bytes arrive.
#include <vector>

#include "fuzz.h"
#include "input.h"

using namespace ded;

namespace {

bool same(const Event& a, const Event& b) {
    return a.kind == b.kind && a.key == b.key && a.character == b.character && a.text == b.text &&
           a.mouse == b.mouse;
}

void read_all(InputParser& parser, std::vector<Event>& out) {
    while (auto event = parser.next()) {
        REQUIRE(event->kind != Event::Kind::key || !event->key.empty());
        REQUIRE(unicode::is_utf8(event->key));
        REQUIRE(event->kind != Event::Kind::mouse || (event->mouse.row >= 0 && event->mouse.col >= 0));
        out.push_back(std::move(*event));
    }
}

void finish(InputParser& parser, std::vector<Event>& out) {
    for (int i = 0; parser.patience(); ++i) {
        REQUIRE(i < 100000);  // it must not wait for ever
        parser.give_up();
        read_all(parser, out);
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    FuzzedDataProvider input(bytes, size);
    const bool ctrl_backspace = input.ConsumeBool();
    std::vector<size_t> pieces;
    for (int i = input.ConsumeIntegralInRange(0, 8); i > 0; --i) {
        pieces.push_back(input.ConsumeIntegralInRange<size_t>(1, 16));
    }
    const Bytes data = input.ConsumeRemainingBytesAsString();
    InputParser whole(ctrl_backspace);
    std::vector<Event> expected;
    whole.feed(data);
    read_all(whole, expected);
    finish(whole, expected);

    InputParser parts(ctrl_backspace);
    std::vector<Event> got;
    size_t at = 0;
    for (size_t i = 0; at < data.size(); ++i) {
        const size_t count = pieces.empty() ? 1 : pieces[i % pieces.size()];
        parts.feed(ByteView(data).substr(at, count));
        read_all(parts, got);
        at += count;
    }
    finish(parts, got);
    REQUIRE(got.size() == expected.size());
    for (size_t i = 0; i < got.size(); ++i) {
        REQUIRE(same(got[i], expected[i]));
    }
    return 0;
}
