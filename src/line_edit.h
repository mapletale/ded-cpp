// An input field of one line, with a history.
#pragma once

#include <vector>

#include "input.h"
#include "screen.h"
#include "textutil.h"

namespace ded {

class LineEdit {
  public:
    explicit LineEdit(Text text = {}, std::vector<Text> history = {});
    // A password must not stay in memory
    ~LineEdit();
    LineEdit(const LineEdit&) = default;
    LineEdit& operator=(const LineEdit&) = default;
    LineEdit(LineEdit&&) = default;
    LineEdit& operator=(LineEdit&&) = default;

    const Text& text() const { return text_; }
    void set(Text text);
    // The first key replaces the text that was offered. Off: it is only the start of a longer one.
    void keep_text() { fresh_ = false; }
    void show_stars(bool on) { stars_ = on; }

    // False: the key has no meaning here.
    bool handle(const Event& event);
    // Returns the place of the cursor.
    Screen::Place draw(Screen& screen, int row, int col, int width, Style style, bool focused);

  private:
    void insert(TextView text);
    void step_history(int direction);

    Text text_;
    Index at_ = 0;
    Index scroll_ = 0;
    std::vector<Text> history_;
    Index history_at_ = -1;
    bool fresh_;
    bool stars_ = false;
};

}  // namespace ded
