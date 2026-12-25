#include "line_edit.h"

#include <algorithm>
#include <functional>

#include "clipboard.h"
#include "unicode.h"

namespace ded {

LineEdit::LineEdit(Text text, std::vector<Text> history)
    : text_(std::move(text)), at_(std::ssize(text_)), history_(std::move(history)), fresh_(!text_.empty()) {}

LineEdit::~LineEdit() {
    volatile char32_t* data = text_.data();
    for (size_t i = 0; i < text_.size(); ++i) {
        data[i] = 0;
    }
}

void LineEdit::set(Text text) {
    text_ = std::move(text);
    at_ = std::ssize(text_);
    fresh_ = false;
}

void LineEdit::insert(TextView text) {
    if (fresh_) {
        text_.clear();
        at_ = 0;
    }
    text_.insert(static_cast<size_t>(at_), text);
    at_ += std::ssize(text);
}

void LineEdit::step_history(int direction) {
    const Index next = history_at_ + direction;
    if (next >= std::ssize(history_) || next < -1) {
        return;
    }
    history_at_ = next;
    set(next < 0 ? Text() : history_[static_cast<size_t>(next)]);
}

bool LineEdit::handle(const Event& event) {
    const std::string& key = event.key;
    const auto is = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* name) { return key == name; });
    };
    if (event.kind == Event::Kind::paste) {
        insert(TextView(event.text).substr(0, event.text.find(U'\n')));
    } else if (event.kind != Event::Kind::key) {
        return false;
    } else if (event.character != 0) {
        insert(TextView(&event.character, 1));
    } else if (key == "Left") {
        at_ = std::max<Index>(0, at_ - 1);
    } else if (key == "Right") {
        at_ = std::min(std::ssize(text_), at_ + 1);
    } else if (is({"Home", "C-a"})) {
        at_ = 0;
    } else if (is({"End", "C-e"})) {
        at_ = std::ssize(text_);
    } else if (key == "C-Left") {
        at_ = textutil::word_left(text_, at_);
    } else if (key == "C-Right") {
        at_ = textutil::word_right(text_, at_);
    } else if (is({"C-u", "C-y"}) || (fresh_ && is({"Backspace", "Del"}))) {
        set({});
    } else if (key == "Backspace") {
        if (at_ > 0) {
            text_.erase(static_cast<size_t>(--at_), 1);
        }
    } else if (key == "Del") {
        if (at_ < std::ssize(text_)) {
            text_.erase(static_cast<size_t>(at_), 1);
        }
    } else if (key == "C-k") {
        text_.resize(static_cast<size_t>(at_));
    } else if (is({"C-p", "M-Up", "S-Up", "C-Up"})) {
        step_history(1);
    } else if (is({"C-n", "M-Down", "S-Down", "C-Down"})) {
        step_history(-1);
    } else if (key == "C-v") {
        if (const auto text = clipboard::paste(); text && !text->empty()) {
            insert(TextView(*text).substr(0, text->find(U'\n')));
        }
    } else {
        return false;
    }
    fresh_ = false;
    return true;
}

Screen::Place LineEdit::draw(Screen& screen, int row, int col, int width, Style style, bool focused) {
    screen.fill(row, col, width, style);
    const Text text = stars_ ? Text(text_.size(), U'*') : text_;
    const Index x = textutil::display_width(TextView(text).substr(0, static_cast<size_t>(at_)));
    if (x - scroll_ >= width - 1) {
        scroll_ = x - width + 2;
    }
    if (x < scroll_) {
        scroll_ = std::max<Index>(0, x - 4);
    }
    Text shown;
    Index at = 0;
    for (const char32_t ch : text) {
        const int cells = unicode::width(ch);
        if (at >= scroll_ && at + cells - scroll_ <= width) {
            shown += ch;
        }
        at += cells;
    }
    if (fresh_ && focused && !text_.empty()) {
        style.reverse = true;
    }
    screen.put(row, col, shown, style, width);
    return {row, col + static_cast<int>(x - scroll_)};
}

}  // namespace ded
