// Text that is kept in memory for long: the lines of a document, the history of edits.
//
// A character of Text takes four bytes, and most texts need one or two. PackedText takes the smallest
// size of 1, 2 or 4 bytes that is enough for all its characters, and a short text needs no memory of
// its own. It is made anew by every change, so work is done in Text, and the result is packed.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

#include "bytes.h"
#include "textutil.h"

namespace ded {

class PackedText {
  public:
    PackedText() = default;
    explicit PackedText(TextView text);
    PackedText(const PackedText& other) : PackedText(join({{&other, 0, other.size()}})) {}
    PackedText(PackedText&& other) noexcept : data_(other.data_) { other.data_ = {}; }
    PackedText& operator=(const PackedText& other) {
        if (this != &other) {
            *this = PackedText(other);
        }
        return *this;
    }
    PackedText& operator=(PackedText&& other) noexcept {
        data_.swap(other.data_);
        return *this;
    }
    ~PackedText();

    // A part of a text; the text must live until it is used.
    struct Part {
        const PackedText* text;
        size_t from, count;
    };
    static PackedText join(std::span<const Part> parts);
    // The same for millions of parts that need no list: the function gives them all to `take` in
    // order, and it is called twice.
    using Take = std::function<void(const Part&)>;
    static PackedText join_all(const std::function<void(const Take& take)>& give);
    static PackedText join(std::initializer_list<Part> parts) {
        return join(std::span<const Part>(parts.begin(), parts.size()));
    }
    Part part(size_t from, size_t count = Text::npos) const {
        return {this, from, std::min(count, size() - from)};
    }

    size_t size() const;
    bool empty() const { return size() == 0; }
    char32_t operator[](size_t at) const;
    Text text() const;
    Bytes to_utf8() const;  // see unicode::to_utf8()
    // Is every character one byte in all encodings but UTF-16? Then adds them.
    bool append_ascii(Bytes& out) const;
    void append_to(Text& out, size_t from = 0, size_t count = Text::npos) const;

    size_t find(char32_t ch, size_t from = 0) const;  // Text::npos: there is none
    size_t count(char32_t ch) const;
    std::vector<PackedText> split_lines() const;

    // Equal texts are always packed in the same way.
    bool operator==(const PackedText& other) const {
        return bytes() == other.bytes() && width() == other.width();
    }
    size_t hash() const { return std::hash<ByteView>()(bytes()) + width(); }

  private:
    static constexpr size_t kShort = 14;  // bytes that fit into the object
    PackedText(size_t size, unsigned width);

    // Either the characters themselves or the address of them and their number; then the size of a
    // character and a mark: the number of bytes, or kLong.
    static constexpr unsigned char kLong = 0xFF;
    bool is_long() const { return data_[15] == kLong; }
    unsigned width() const { return data_[14] == 0 ? 1U : data_[14]; }
    const char* begin() const;
    char* begin() { return const_cast<char*>(std::as_const(*this).begin()); }
    ByteView bytes() const { return {begin(), size() * width()}; }
    alignas(8) std::array<unsigned char, 16> data_{};
};

// The lines of a text. A line is unpacked every time it is taken.
class Lines {
  public:
    Lines() = default;
    Lines(const std::vector<Text>& lines);  // NOLINT(google-explicit-constructor): the same thing
    explicit Lines(std::vector<PackedText> lines) : packed(std::move(lines)) {}

    size_t size() const { return packed.size(); }
    bool empty() const { return packed.empty(); }
    Text operator[](Index row) const { return packed[static_cast<size_t>(row)].text(); }

    class Iterator {
      public:
        using iterator_category = std::input_iterator_tag;
        using value_type = Text;
        using difference_type = Index;
        using pointer = void;
        using reference = Text;
        explicit Iterator(std::vector<PackedText>::const_iterator at) : at_(at) {}
        Text operator*() const { return at_->text(); }
        Iterator& operator++() {
            ++at_;
            return *this;
        }
        bool operator==(const Iterator&) const = default;

      private:
        std::vector<PackedText>::const_iterator at_;
    };
    Iterator begin() const { return Iterator(packed.begin()); }
    Iterator end() const { return Iterator(packed.end()); }
    bool operator==(const Lines&) const = default;

    std::vector<PackedText> packed;
};

}  // namespace ded

template <>
struct std::hash<ded::PackedText> {
    size_t operator()(const ded::PackedText& text) const noexcept { return text.hash(); }
};
