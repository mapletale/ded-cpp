// Dialogs: questions, lists, forms, the file chooser. Each of them waits until it is answered.
#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "line_edit.h"
#include "screen.h"
#include "terminal.h"
#include "themes.h"

namespace ded {

// A label with a hotkey: "&File" is "File" with an underlined F.
struct HotLabel {
    explicit HotLabel(TextView label);
    Text text;
    Index hot = -1;  // the index of the letter
    char32_t letter() const { return hot >= 0 ? text[static_cast<size_t>(hot)] : U'\0'; }
};
// Is it the key of the letter, in any keyboard layout?
bool is_hot_key(char32_t key, char32_t letter);

// Cut the start of a text, keeping the last columns.
Text clip_start(TextView text, Index width);
Text clip_end(TextView text, Index width);

// The terminal is gone, or the system asks the program to end. Everything has been saved already;
// this only leaves all dialogs.
struct Stopped {};

struct Field {
    enum class Kind { edit, check };
    Kind kind;
    std::string name;
    Text label;
    Text value;  // of an input field
    bool checked = false;
    std::vector<Text> history = {};
    // A password: stars are shown until the check box of this name is on
    std::string shown_by = {};
};
Field& field(std::vector<Field>& fields, std::string_view name);
const Field& field(const std::vector<Field>& fields, std::string_view name);

class Ui {
  public:
    // What the dialogs need from the editor
    class Owner {
      public:
        virtual void draw_background() = 0;
        virtual void on_idle_in_dialog() = 0;  // a dialog may stay open for hours
        virtual void on_stop() = 0;            // save everything now

      protected:
        ~Owner() = default;
    };

    Ui(Owner& owner, Terminal& terminal, Keyboard& keyboard);

    Screen& screen() { return screen_; }
    Keyboard& keyboard() { return keyboard_; }
    Palette& palette() { return palette_; }
    const Style& style(Role role) const { return palette_[role]; }

    // ------------------------------------------------------------ drawing
    int put_label(int row, int col, const HotLabel& label, const Style& style, const Style& hot,
                  int width = 1 << 20);
    struct Box {
        int row, col, height, width;
        bool contains(int r, int c) const {
            return r >= row && r < row + height && c >= col && c < col + width;
        }
    };
    Box centered(int height, int width) const;
    struct FrameLook {
        Role text = Role::dialog;
        Role border = Role::dialog_border;
        Role title = Role::dialog_title;
    };
    void draw_frame(const Box& box, TextView title, const FrameLook& look);
    void draw_frame(const Box& box, TextView title) { draw_frame(box, title, FrameLook{}); }
    void draw_separator(int row, const Box& box, Role role = Role::dialog_border);
    void draw_scrollbar(int row, int col, int height, Index top, Index total);
    // Send the picture to the terminal. Without a cursor it is hidden.
    void show(std::optional<Screen::Place> cursor = std::nullopt);

    // A full-screen view draws the background of its dialogs itself.
    void set_background(std::function<void()> draw) { background_ = std::move(draw); }
    void draw_background();

    // ------------------------------------------------------------ keys
    // Wait for a key. After Resize the picture must be drawn again. Throws Stopped.
    Event read();
    // The same with a limit of time.
    std::optional<Event> read(std::chrono::milliseconds timeout);

    // ------------------------------------------------------------ dialogs
    void message(const Text& title, const Text& text, bool error = false);

    struct Question {
        Text title;
        Text text;
        std::vector<Text> buttons;  // none: "Yes" and "No"
        int chosen = 0;
        // Nobody did anything to be asked, and the person may be typing right now
        bool sudden = false;
    };
    // The number of the button, or -1 after Esc.
    int ask(const Question& question);

    struct List {
        Text title;
        std::vector<Text> items;
        Index selected = 0;
        Text hint = {};
        bool filter = false;
        int width = 0;                // 0: as wide as the items
        bool can_delete = false;      // the Del key
        std::vector<Text> full = {};  // whole texts to filter by, if the items are cut
    };
    struct Choice {
        Index index;
        bool erase;  // Del was pressed
    };
    std::optional<Choice> choose_or_delete(const List& list);
    std::optional<Index> choose(const List& list);

    struct Form {
        Text title;
        int width = 60;
        Text text = {};  // above the fields
        Text hint = {};
        std::function<Text(const std::vector<Field>&)> note =
            {};  // a line below, for the values typed so far
    };
    // False after Esc.
    bool fill_in(const Form& form, std::vector<Field>& fields);
    std::optional<Text> prompt(const Text& title, const Text& label, const Text& value = {},
                               const std::vector<Text>& history = {}, int width = 60, const Text& text = {});

    void view_text(const Text& title, const Text& text);

    struct FileQuestion {
        Text title;
        std::filesystem::path folder;  // empty: the current one
        Text name = {};
        bool must_exist = true;  // off: a file to write to
        Text note = {};
    };
    std::optional<std::filesystem::path> choose_file(const FileQuestion& question);

    // Is it the second click at the same place in a short time?
    bool is_double_click(int row, int col);

  private:
    void take_size();
    void wait_for_silence();

    Owner& owner_;
    Terminal& terminal_;
    Keyboard& keyboard_;
    Screen screen_;
    Palette palette_;
    std::function<void()> background_;
    struct Click {
        std::chrono::steady_clock::time_point time;
        int row = -1;
        int col = -1;
    };
    Click last_click_;
};

std::vector<Text> wrap_text(TextView text, Index width);

}  // namespace ded
