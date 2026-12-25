// One step of undo: everything edited while it exists is undone together.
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
};

}  // namespace ded
