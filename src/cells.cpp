#include "cells.h"

#include "unicode.h"

namespace ded {
namespace {

CellPiece piece_of(char32_t ch, Index x, int tab_width, bool show_spaces) {
    using Look = CellPiece::Look;
    const Look space = show_spaces ? Look::special : Look::plain;
    if (ch == U'\t') {
        const int width = tab_width - static_cast<int>(x % tab_width);
        Text text(static_cast<size_t>(width), U' ');
        if (show_spaces) {
            text[0] = U'→';
        }
        return {0, x, width, std::move(text), space};
    }
    if (ch == U' ') {
        return {0, x, 1, show_spaces ? U"·" : U" ", space};
    }
    if (ch < 0x20 || ch == 0x7F) {
        return {0, x, 2, Text{U'^', ch ^ 0x40U}, Look::special};
    }
    const int width = unicode::width(ch);
    if (ch >= 0x80) {
        if (auto glyph = special_glyph(ch, show_spaces)) {
            return {0, x, width, std::move(*glyph), textutil::is_styled(ch) ? Look::emphasis : Look::special};
        }
    }
    return {0, x, width, Text(1, ch), Look::plain};
}

}  // namespace

std::optional<Text> special_glyph(char32_t ch, bool show_spaces) {
    if (textutil::is_styled(ch)) {
        return Text(1, unicode::plain(ch));
    }
    // A terminal could take U+0080..U+009F for commands
    if (ch < 0x20 || (ch >= 0x7F && ch < 0xA0) || unicode::is_invisible(ch)) {
        return ch == 0xAD ? U"-" : U"♦";
    }
    if (show_spaces && unicode::is_space_separator(ch)) {
        return unicode::width(ch) == 2 ? U"° " : U"°";
    }
    return std::nullopt;
}

void for_each_cell(TextView line, Index start, Index x, int tab_width, bool show_spaces,
                   const std::function<bool(const CellPiece&)>& visit) {
    for (Index i = start; i < std::ssize(line); ++i) {
        CellPiece piece = piece_of(line[i], x, tab_width, show_spaces);
        piece.index = i;
        x += piece.width;
        if (!visit(piece)) {
            return;
        }
    }
}

}  // namespace ded
