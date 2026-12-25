#include "packed_text.h"

#include <algorithm>
#include <cstring>
#include <new>

#include "unicode.h"

namespace ded {
namespace {

// All the bits that the characters use together: enough to choose their size.
template <typename Unit>
char32_t bits_of(const Unit* from, size_t count) {
    char32_t bits = 0;
    for (size_t i = 0; i < count; ++i) {
        bits |= static_cast<char32_t>(from[i]);
    }
    return bits;
}

unsigned width_for(char32_t bits) {
    return bits <= 0xFF ? 1 : bits <= 0xFFFF ? 2 : 4;
}

template <typename From, typename To>
void copy(const From* from, size_t count, To* to) {
    for (size_t i = 0; i < count; ++i) {
        to[i] = static_cast<To>(from[i]);
    }
}

// Call with a pointer to characters of the right type.
template <typename Work>
auto with_units(const char* data, unsigned width, Work work) {
    // The memory is aligned for all of them
    switch (width) {
        case 1:
            return work(reinterpret_cast<const unsigned char*>(data));
        case 2:
            return work(reinterpret_cast<const char16_t*>(data));
        default:
            return work(reinterpret_cast<const char32_t*>(data));
    }
}

template <typename From>
void copy_as(const From* from, size_t count, char* to, unsigned width) {
    switch (width) {
        case 1:
            copy(from, count, reinterpret_cast<unsigned char*>(to));
            break;
        case 2:
            copy(from, count, reinterpret_cast<char16_t*>(to));
            break;
        default:
            copy(from, count, reinterpret_cast<char32_t*>(to));
    }
}

}  // namespace

PackedText::PackedText(size_t size, unsigned width) {
    data_[14] = size == 0 ? 0 : static_cast<unsigned char>(width);
    if (size * width <= kShort) {
        data_[15] = static_cast<unsigned char>(size * width);
        return;
    }
    const char* memory = static_cast<char*>(::operator new(size * width));
    std::memcpy(data_.data(), &memory, sizeof memory);
    const uint64_t number = size;
    // 6 bytes of 8: they are the lowest on the machines that ded is made for, and enough for 2^48
    for (size_t i = 0; i < 6; ++i) {
        data_[8 + i] = static_cast<unsigned char>(number >> (8 * i));
    }
    data_[15] = kLong;
}

PackedText::PackedText(TextView text)
    : PackedText(text.size(), width_for(bits_of(text.data(), text.size()))) {
    copy_as(text.data(), text.size(), begin(), width());
}

PackedText::~PackedText() {
    if (is_long()) {
        ::operator delete(begin());
    }
}

const char* PackedText::begin() const {
    if (!is_long()) {
        return reinterpret_cast<const char*>(data_.data());
    }
    const char* memory = nullptr;
    std::memcpy(&memory, data_.data(), sizeof memory);
    return memory;
}

size_t PackedText::size() const {
    if (!is_long()) {
        return data_[15] / width();
    }
    uint64_t number = 0;
    for (size_t i = 0; i < 6; ++i) {
        number |= static_cast<uint64_t>(data_[8 + i]) << (8 * i);
    }
    return static_cast<size_t>(number);
}

char32_t PackedText::operator[](size_t at) const {
    return with_units(begin(), width(), [&](const auto* units) { return static_cast<char32_t>(units[at]); });
}

Text PackedText::text() const {
    Text out;
    append_to(out);
    return out;
}

void PackedText::append_to(Text& out, size_t from, size_t count) const {
    count = std::min(count, size() - from);
    with_units(begin(), width(), [&](const auto* units) { out.append(units + from, units + from + count); });
}

Bytes PackedText::to_utf8() const {
    constexpr size_t kPiece = 65536;  // characters: all of them at once would take four times more
    Bytes out;
    out.reserve(size());
    Text piece;
    for (size_t at = 0; at < size(); at += kPiece) {
        piece.clear();
        append_to(piece, at, kPiece);
        out += unicode::to_utf8(piece);
    }
    return out;
}

bool PackedText::append_ascii(Bytes& out) const {
    if (width() != 1 ||
        with_units(begin(), 1, [&](const auto* units) { return bits_of(units, size()); }) >= 0x80) {
        return false;
    }
    out += bytes();
    return true;
}

PackedText PackedText::join_all(const std::function<void(const Take& take)>& give) {
    unsigned wanted = 1;
    size_t size = 0;
    give([&](const Part& part) {
        const unsigned width = part.text->width();
        size += part.count;
        if (part.count == 0 || width <= wanted) {
            return;
        }
        wanted = part.count == part.text->size()
                     ? width
                     : std::max(wanted, with_units(part.text->begin(), width, [&](const auto* units) {
                                    return width_for(bits_of(units + part.from, part.count));
                                }));
    });
    PackedText out(size, wanted);
    char* to = out.begin();
    give([&](const Part& part) {
        with_units(part.text->begin(), part.text->width(),
                   [&](const auto* units) { copy_as(units + part.from, part.count, to, wanted); });
        to += part.count * wanted;
    });
    return out;
}

PackedText PackedText::join(std::span<const Part> parts) {
    return join_all([&](const Take& take) { std::for_each(parts.begin(), parts.end(), take); });
}

size_t PackedText::find(char32_t ch, size_t from) const {
    return with_units(begin(), width(), [&](const auto* units) {
        const auto* end = units + size();
        const auto* found = std::find(units + from, end, ch);
        return found == end ? Text::npos : static_cast<size_t>(found - units);
    });
}

size_t PackedText::count(char32_t ch) const {
    return with_units(begin(), width(), [&](const auto* units) {
        return static_cast<size_t>(std::count(units, units + size(), ch));
    });
}

std::vector<PackedText> PackedText::split_lines() const {
    std::vector<PackedText> lines;
    lines.reserve(count(U'\n') + 1);
    size_t start = 0;
    while (true) {
        const size_t end = find(U'\n', start);
        lines.push_back(join({part(start, end == Text::npos ? Text::npos : end - start)}));
        if (end == Text::npos) {
            return lines;
        }
        start = end + 1;
    }
}

Lines::Lines(const std::vector<Text>& lines) {
    packed.reserve(lines.size());
    for (const Text& line : lines) {
        packed.emplace_back(line);
    }
}

}  // namespace ded
