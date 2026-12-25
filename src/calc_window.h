// The calculator window with buttons, for the mouse and for the keyboard.
#pragma once

#include <optional>

#include "ui.h"

namespace ded {

// What the buttons do, without the screen
class Calculator {
  public:
    explicit Calculator(Text expression = {}) : expression_(std::move(expression)) {}

    const Text& expression() const { return expression_; }
    void set(const Text& expression);
    bool is_done() const { return done_; }  // "=" was pressed: the answer is what counts now
    std::optional<Text> answer() const;     // nothing while the expression is not complete
    // A digit, a letter, an operator, "=", "C" (clear), "←" (erase) or "±". False: "=" gave no answer.
    bool press(char32_t key);

  private:
    void go_on_with_answer();
    char32_t point() const;
    void change_sign();

    Text expression_;
    bool done_ = false;
};

class CalcWindow {
  public:
    CalcWindow(Ui& ui, const Text& expression, std::vector<Text> history)
        : ui_(ui), calculator_(expression), history_(std::move(history)) {}

    static bool fits(Ui& ui);

    struct Result {
        Text answer;
        bool copy;  // to the clipboard, not into the text
    };
    std::optional<Result> run();  // nothing if the window was closed

    const Text& expression() const { return calculator_.expression(); }
    const std::vector<Text>& used() const { return used_; }  // the expressions that were calculated

  private:
    enum class Action { none, press, insert, copy, close };
    struct Zone {
        Ui::Box box;
        Action action;
        char32_t key;
    };

    void type(char32_t key);
    void remember();
    void recall(int step);
    void move(const std::string& key);
    const Zone* clicked(const Event& event) const;

    void draw();
    void draw_display(int row, int col, int width);
    void draw_button(int row, int col, int index, bool tall);
    void draw_actions(int row, int col, int width);

    Ui& ui_;
    Calculator calculator_;
    std::vector<Text> history_;
    int recalled_ = -1;
    std::optional<int> focus_;  // the button chosen with the arrows
    std::optional<int> lit_;    // the button that was just pressed
    std::vector<Text> used_;
    bool failed_ = false;
    std::vector<Zone> zones_;
};

}  // namespace ded
