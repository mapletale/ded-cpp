// One step of undo: everything edited while it exists is undone together. A step inside another one is
// a part of it.
#pragma once

#include "document.h"

namespace ded {

class Document::Step {
  public:
    explicit Step(Document& document, EditKind kind = EditKind::edit);
    Step(const Step&) = delete;
    Step& operator=(const Step&) = delete;
    ~Step();

  private:
    Document& document_;
    uint64_t edits_;
    bool inner_;
};

}  // namespace ded
