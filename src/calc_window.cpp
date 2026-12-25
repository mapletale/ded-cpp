#include "calc_window.h"

#include <algorithm>

#include "calc.h"
#include "clipboard.h"
#include "i18n.h"
#include "unicode.h"

namespace ded {
namespace {

constexpr TextView kButtons = U"C←%/789*456-123+0.±=";
constexpr TextView kOperators = U"+-*/^%";
constexpr int kTile = 7;
constexpr int kGap = 1;
constexpr int kWidth = 4 * kTile + 3 * kGap + 6;

Text centered(TextView text, int width) {
    const auto room = static_cast<size_t>(width) - text.size();
    const size_t left = room / 2 + (room % 2 != 0 && width % 2 != 0 ? 1 : 0);  // as str.center() of Python
    return Text(left, U' ') + Text(text) + Text(room - left, U' ');
}

std::optional<int> button_of(char32_t key) {
    const size_t found = kButtons.find(key);
    return found == TextView::npos ? std::nullopt : std::optional(static_cast<int>(found));
}

bool is_function_call(TextView text) {  // "sqrt("
    for (size_t i = 1; i < text.size(); ++i) {
        if (text[i] == U'(' && text[i - 1] >= U'a' && text[i - 1] <= U'z') {
            return true;
        }
    }
    return false;
}

Text replace_all(Text text, TextView what, TextView by) {
    for (size_t at = 0; (at = text.find(what, at)) != Text::npos; at += by.size()) {
        text.replace(at, what.size(), by);
    }
    return text;
}

}  // namespace

// ================================================================ the calculator
void Calculator::set(const Text& expression) {
    expression_ = expression;
    done_ = false;
}

std::optional<Text> Calculator::answer() const {
    try {
        return calc::evaluate(expression_);
    } catch (const calc::Error&) {
        return std::nullopt;
    }
}

bool Calculator::press(char32_t key) {
    if (key == U'C') {
        set({});
    } else if (key == U'←') {
        if (!done_ && !expression_.empty()) {
            expression_.pop_back();
        }
        done_ = false;
    } else if (key == U'=') {
        done_ = answer().has_value();
        return done_;
    } else if (key == U'±') {
        go_on_with_answer();
        change_sign();
    } else {
        if (done_ && kOperators.find(key) != TextView::npos) {
            go_on_with_answer();
            if (key == U'^' && expression_.starts_with(U'-')) {
                expression_ = U"(" + expression_ + U")";  // the answer is squared with its sign
            }
        } else if (done_) {
            set({});
        }
        if (expression_.size() < calc::kLongest) {
            expression_ += key == U'.' || key == U',' ? point() : key;
        }
    }
    return true;
}

void Calculator::go_on_with_answer() {
    if (done_) {
        set(answer().value_or(Text()));
    }
}

// The decimal comma or point, whichever was used so far.
char32_t Calculator::point() const {
    if (is_function_call(expression_)) {
        return U'.';
    }
    for (size_t i = 1; i + 1 < expression_.size(); ++i) {
        if (expression_[i] == U',' && unicode::is_digit(expression_[i - 1]) &&
            unicode::is_digit(expression_[i + 1])) {
            return U',';
        }
    }
    return U'.';
}

void Calculator::change_sign() {
    const auto is_part = [](char32_t ch) { return unicode::is_digit(ch) || ch == U'.' || ch == U','; };
    const bool in_brackets = expression_.ends_with(U')');
    const size_t end = expression_.size() - (in_brackets ? 1 : 0);
    size_t start = end;
    while (start > 0 && is_part(expression_[start - 1])) {
        --start;
    }
    if (start == end) {
        return;
    }
    const Text number = expression_.substr(start, end - start);
    const Text before = expression_.substr(0, start);
    if (in_brackets) {
        if (before.ends_with(U"(-")) {
            expression_ = before.substr(0, before.size() - 2) + number;
        }
    } else if (before == U"-") {
        expression_ = number;
    } else {
        expression_ = before.empty() ? U"-" + number : before + U"(-" + number + U")";
    }
}

// ================================================================ the window
bool CalcWindow::fits(Ui& ui) {
    const ScreenSize size = ui.screen().size();
    return size.rows >= 14 && size.cols >= kWidth + 2;
}

std::optional<CalcWindow::Result> CalcWindow::run() {
    while (true) {
        draw();
        const Event event = ui_.read();
        const std::string& key = event.key;
        failed_ = false;
        if (event.kind == Event::Kind::paste || key == "C-v") {
            const Text text =
                event.kind == Event::Kind::paste ? event.text : clipboard::paste().value_or(Text());
            lit_.reset();
            Text one_line = text;
            std::replace_if(one_line.begin(), one_line.end(), unicode::is_space, U' ');
            const Text words = textutil::join(textutil::split_words(one_line), U" ");
            for (const char32_t ch : words.substr(0, calc::kLongest)) {
                type(ch);
            }
            continue;
        }
        Action action = Action::none;
        char32_t button = 0;
        if (event.kind == Event::Kind::mouse) {
            const Zone* zone = clicked(event);
            if (zone == nullptr) {
                continue;
            }
            focus_.reset();
            action = zone->action;
            button = zone->key;
        } else if (event.kind != Event::Kind::key) {
            continue;
        } else if (key == "Esc" || key == "F10") {
            return std::nullopt;
        } else if (key == "Left" || key == "Right" || key == "Up" || key == "Down") {
            move(key);
        } else if (key == "PgUp" || key == "PgDn") {
            recall(key == "PgUp" ? 1 : -1);
        } else if (key == "Enter" || (key == " " && focus_)) {
            action = Action::press;
            button = focus_ ? kButtons[static_cast<size_t>(*focus_)] : U'=';
        } else if (key == "Backspace" || key == "Del") {
            focus_.reset();
            action = Action::press;
            button = key == "Del" ? U'C' : U'←';
        } else if (key == "Ins") {
            action = Action::insert;
        } else if (key == "C-c" || key == "C-Ins") {
            action = Action::copy;
        } else if (event.character != 0) {
            focus_.reset();
            action = Action::press;
            button = event.character;
        }
        if (action == Action::close) {
            return std::nullopt;
        }
        if (action == Action::press) {
            type(button);
        } else if (action == Action::insert || action == Action::copy) {
            if (const auto answer = calculator_.answer()) {
                remember();
                return Result{*answer, action == Action::copy};
            }
            failed_ = true;
        }
    }
}

void CalcWindow::type(char32_t key) {
    key = key == U'×' || key == U'·' ? U'*' : key == U'÷' ? U'/' : key == U'−' ? U'-' : key;
    lit_ = button_of(key);
    if (key < U' ') {
        return;
    }
    if (key == U'=') {
        failed_ = !calculator_.press(key);
        if (!failed_) {
            remember();
        }
    } else {
        recalled_ = -1;
        calculator_.press(key);
    }
}

void CalcWindow::remember() {
    const Text& expression = calculator_.expression();
    if (std::find(used_.begin(), used_.end(), expression) == used_.end()) {
        used_.push_back(expression);
    }
    std::erase(history_, expression);
    history_.insert(history_.begin(), expression);
}

void CalcWindow::recall(int step) {
    if (!history_.empty()) {
        recalled_ = std::max(0, std::min(recalled_ + step, static_cast<int>(history_.size()) - 1));
        calculator_.set(history_[static_cast<size_t>(recalled_)]);
    }
}

void CalcWindow::move(const std::string& key) {
    lit_.reset();
    if (!focus_) {
        focus_ = button_of(U'5');
        return;
    }
    const int down = key == "Down" ? 1 : key == "Up" ? 4 : 0;  // of 5 rows
    const int right = key == "Right" ? 1 : key == "Left" ? 3 : 0;
    focus_ = (*focus_ / 4 + down) % 5 * 4 + (*focus_ + right) % 4;
}

const CalcWindow::Zone* CalcWindow::clicked(const Event& event) const {
    if (event.mouse.action != Mouse::Action::press || event.mouse.button != 1) {
        return nullptr;
    }
    const auto found = std::find_if(zones_.begin(), zones_.end(), [&](const Zone& zone) {
        return zone.box.contains(event.mouse.row, event.mouse.col);
    });
    return found == zones_.end() ? nullptr : &*found;
}

// ------------------------------------------------------------ drawing
void CalcWindow::draw() {
    const int rows = ui_.screen().size().rows;
    const bool tall = ui_.palette().tiles() && rows >= 23;  // three rows of the screen for a button
    const int step = tall ? 3 : rows >= 19 ? 2 : 1;
    ui_.draw_background();
    const Ui::Box box = ui_.centered(5 * step + (step == 1 ? 7 : 6), kWidth);
    ui_.draw_frame(box, say("Calculator"));
    zones_.clear();
    draw_display(box.row + 1, box.col + 3, box.width - 6);
    const int top = box.row + (tall ? 3 : 4);
    for (int i = 0; i < static_cast<int>(kButtons.size()); ++i) {
        draw_button(top + i / 4 * step, box.col + 3 + i % 4 * (kTile + kGap), i, tall);
    }
    draw_actions(box.row + box.height - 2, box.col + 3, box.width - 6);
    ui_.show();
}

void CalcWindow::draw_display(int row, int col, int width) {
    Text small = replace_all(calculator_.expression(), U"**", U"^");
    small = replace_all(replace_all(std::move(small), U"*", U"×"), U"/", U"÷");
    const auto answer = calculator_.answer();
    Text big = answer ? U"= " + *answer : small.empty() ? U"0" : U"";
    if (calculator_.is_done()) {
        small += U" =";
    }
    Role role = Role::input_focus;
    if (failed_) {
        big = say("Cannot calculate");
        role = Role::error;
    }
    const auto put = [&](int y, const Text& text, Role look) {
        const Text shown = clip_start(text, width - 2);
        ui_.screen().fill(y, col, width, ui_.style(look));
        ui_.screen().put(y, col + width - 1 - static_cast<int>(shown.size()), shown, ui_.style(look));
    };
    put(row, small, Role::input);
    put(row + 1, big, role);
}

void CalcWindow::draw_button(int row, int col, int index, bool tall) {
    const char32_t key = kButtons[static_cast<size_t>(index)];
    const bool chosen = index == focus_ || index == lit_;
    const bool number = unicode::is_digit(key) || key == U'.' || key == U'±';
    const auto pick = [&](Role selected, Role digit, Role equal, Role other) -> const Style& {
        return ui_.style(chosen ? selected : number ? digit : key == U'=' ? equal : other);
    };
    const Style& style = pick(Role::button_sel, Role::calc_num, Role::calc_eq, Role::calc_op);
    const Text label(1, key == U'*' ? U'×' : key == U'/' ? U'÷' : key);
    Screen& screen = ui_.screen();
    if (tall) {
        const Style& edge =
            pick(Role::button_sel_edge, Role::calc_num_edge, Role::calc_eq_edge, Role::calc_op_edge);
        screen.put(row, col, Text(kTile, U'▄'), edge);
        screen.put(row + 1, col, centered(label, kTile), style);
        screen.put(row + 2, col, Text(kTile, U'▀'), edge);
    } else {
        screen.put(row, col, U"[" + centered(label, kTile - 2) + U"]", style);
    }
    zones_.push_back({{row, col, tall ? 3 : 1, kTile}, Action::press, key});
}

void CalcWindow::draw_actions(int row, int col, int width) {
    const std::pair<Text, Action> actions[] = {{say("Ins insert"), Action::insert},
                                               {say("^C copy"), Action::copy},
                                               {say("Esc close"), Action::close}};
    int room = width;
    for (const auto& [name, action] : actions) {
        room -= static_cast<int>(name.size());
    }
    const int gap = std::max(1, room / 2);
    for (const auto& [name, action] : actions) {
        const int end = ui_.screen().put(row, col, name, ui_.style(Role::dialog_hot));
        zones_.push_back({{row, col, 1, end}, action, 0});
        col += end + gap;
    }
}

}  // namespace ded
