// The bytes of a file on the screen, as in Norton Commander or Far. Read only.
#pragma once

#include <filesystem>
#include <fstream>
#include <optional>

#include "bytes.h"
#include "ui.h"

namespace ded::hex {

// Bytes of a file, which may be huge and is read in pieces, or of the memory.
class Source {
  public:
    explicit Source(const std::filesystem::path& file);  // throws std::system_error
    explicit Source(Bytes data);

    int64_t size() const { return size_; }
    Bytes read(int64_t at, int64_t count);
    std::optional<int64_t> find(ByteView what, int64_t from);

  private:
    std::ifstream file_;
    Bytes data_;
    int64_t size_ = 0;
};

// "DE AD BE EF" or "0xDEADBEEF" as bytes; anything else is a text.
Bytes parse_bytes(const Text& text);
// "0x1F0", "1F0h", "1F0" or a decimal number, within the size.
std::optional<int64_t> parse_offset(const Text& text, int64_t size);

// Zero bytes at the start of a file mean that it is not a text.
bool is_binary(const std::filesystem::path& file);

void show(Ui& ui, const Text& title, Source source);

}  // namespace ded::hex
