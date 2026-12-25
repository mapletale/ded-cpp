#include "boxdraw.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace ded::boxdraw {
namespace {

struct Entry {
    char32_t character;
    Links links;
};

constexpr Entry kTable[] = {
    {U'─', {0, 0, 1, 1}}, {U'│', {1, 1, 0, 0}}, {U'┌', {0, 1, 0, 1}}, {U'┐', {0, 1, 1, 0}},
    {U'└', {1, 0, 0, 1}}, {U'┘', {1, 0, 1, 0}}, {U'├', {1, 1, 0, 1}}, {U'┤', {1, 1, 1, 0}},
    {U'┬', {0, 1, 1, 1}}, {U'┴', {1, 0, 1, 1}}, {U'┼', {1, 1, 1, 1}}, {U'═', {0, 0, 2, 2}},
    {U'║', {2, 2, 0, 0}}, {U'╔', {0, 2, 0, 2}}, {U'╗', {0, 2, 2, 0}}, {U'╚', {2, 0, 0, 2}},
    {U'╝', {2, 0, 2, 0}}, {U'╠', {2, 2, 0, 2}}, {U'╣', {2, 2, 2, 0}}, {U'╦', {0, 2, 2, 2}},
    {U'╩', {2, 0, 2, 2}}, {U'╬', {2, 2, 2, 2}}, {U'╒', {0, 1, 0, 2}}, {U'╓', {0, 2, 0, 1}},
    {U'╕', {0, 1, 2, 0}}, {U'╖', {0, 2, 1, 0}}, {U'╘', {1, 0, 0, 2}}, {U'╙', {2, 0, 0, 1}},
    {U'╛', {1, 0, 2, 0}}, {U'╜', {2, 0, 1, 0}}, {U'╞', {1, 1, 0, 2}}, {U'╟', {2, 2, 0, 1}},
    {U'╡', {1, 1, 2, 0}}, {U'╢', {2, 2, 1, 0}}, {U'╤', {0, 1, 2, 2}}, {U'╥', {0, 2, 1, 1}},
    {U'╧', {1, 0, 2, 2}}, {U'╨', {2, 0, 1, 1}}, {U'╪', {1, 1, 2, 2}}, {U'╫', {2, 2, 1, 1}},
};

// Recognized, but never drawn: rounded corners and half lines
constexpr Entry kOthers[] = {
    {U'╭', {0, 1, 0, 1}}, {U'╮', {0, 1, 1, 0}}, {U'╰', {1, 0, 0, 1}}, {U'╯', {1, 0, 1, 0}},
    {U'╴', {0, 0, 1, 0}}, {U'╵', {1, 0, 0, 0}}, {U'╶', {0, 0, 0, 1}}, {U'╷', {0, 1, 0, 0}},
};

std::optional<char32_t> find(const Links& links) {
    for (const Entry& entry : kTable) {
        if (entry.links == links) {
            return entry.character;
        }
    }
    return std::nullopt;
}

}  // namespace

Links links_of(char32_t ch) {
    for (const Entry& entry : kTable) {
        if (entry.character == ch) {
            return entry.links;
        }
    }
    for (const Entry& entry : kOthers) {
        if (entry.character == ch) {
            return entry.links;
        }
    }
    return {};
}

char32_t character_for(Links links, int style) {
    if (links == Links{}) {
        return U' ';
    }
    if (const auto exact = find(links)) {
        return *exact;
    }
    const bool vertical = links[up] != 0 || links[down] != 0;
    const bool horizontal = links[left] != 0 || links[right] != 0;
    // A lone end: continue the line
    if (vertical != horizontal) {
        const int a = vertical ? links[up] : links[left];
        const int b = vertical ? links[down] : links[right];
        const int line = a == style || b == style ? style : std::max(a, b);
        return *find(vertical ? Links{line, line, 0, 0} : Links{0, 0, line, line});
    }
    // Two styles on one axis: make them equal
    for (const auto& [a, b] : {std::pair(up, down), std::pair(left, right)}) {
        if (links.at(a) != 0 && links.at(b) != 0 && links.at(a) != links.at(b)) {
            links.at(a) = links.at(b) = style;
        }
    }
    if (const auto close = find(links)) {
        return *close;
    }
    for (int& link : links) {
        link = link != 0 ? style : 0;
    }
    return find(links).value_or(U' ');
}

}  // namespace ded::boxdraw
