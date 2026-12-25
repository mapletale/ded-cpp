#include "trash.h"

#include <algorithm>

#include "textutil.h"

namespace ded {
namespace {
constexpr size_t kMaxItems = 100;
constexpr size_t kMaxCharacters = 5'000'000;
}  // namespace

void Trash::add(Text text, Kind kind, std::string where) {
    if (textutil::is_blank(text)) {
        return;
    }
    std::erase_if(items_, [&](const Item& item) { return item.kind == kind && item.text == text; });
    items_.insert(items_.begin(), Item{std::move(text), kind, std::move(where)});
    size_t size = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        size += items_[i].text.size();
        if (i == kMaxItems || (size > kMaxCharacters && i > 0)) {
            items_.erase(items_.begin() + static_cast<Index>(i), items_.end());
            break;
        }
    }
}

}  // namespace ded
