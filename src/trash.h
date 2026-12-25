// Deleted lines and blocks, kept until the editor is closed.
#pragma once

#include <string>
#include <vector>

#include "packed_text.h"

namespace ded {

class Trash {
  public:
    enum class Kind { lines, block, column };
    struct Item {
        PackedText text;
        Kind kind;
        std::string where;  // "file.txt:12"
    };
    void add(const Text& text, Kind kind, std::string where) {
        add(PackedText(text), kind, std::move(where));
    }
    void add(PackedText text, Kind kind, std::string where);
    const std::vector<Item>& items() const { return items_; }  // the newest first

  private:
    std::vector<Item> items_;
};

}  // namespace ded
