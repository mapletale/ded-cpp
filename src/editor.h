// The editor: open texts in windows, the menu, commands and the main loop.
#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "autocorrect.h"
#include "config.h"
#include "document.h"
#include "recovery.h"
#include "spell.h"
#include "syntax.h"
#include "ui.h"

namespace ded {

struct EditorOptions {
    std::vector<std::filesystem::path> files;  // also "+12" and "name:12"
    std::optional<Encoding> encoding;
    bool compare = false;  // the two files
    bool read = false;     // the files as books
};

// Run the editor in the terminal until it is closed. Returns the exit code.
int run_editor(const EditorOptions& options);

// A text with everything that the editor remembers about it
struct OpenText {
    explicit OpenText(std::shared_ptr<EditSettings> settings) : doc(std::move(settings)) {}
    Document doc;
    Index top = 0;  // the first line on the screen while the text is not shown
    Index left = 0;

    std::optional<Language> language;  // of a program; nothing: ordinary text
    std::optional<bool> prose;         // text for people? Nothing: judge by the name of the file

    std::optional<recovery::Copy> copy;  // of the unsaved text
    struct Version {
        std::filesystem::path path;
        uint64_t state;
        uint64_t edits;  // typing on continues the same step of undo
        bool secret;
        Encoding encoding;
        LineEnd line_end;
        bool operator==(const Version&) const = default;
    };
    std::optional<Version> copied;  // what the copy holds

    bool gone = false;                       // the file was deleted, and that was said already
    std::optional<files::Stamp> not_loaded;  // a change of the file that could not be read

    Text name() const;  // "notes.txt" or "Untitled"
    bool is_empty_new() const;
    // Would the text be lost if this window were gone? Also true for a text without changes whose
    // file has been deleted meanwhile.
    bool is_unsaved() const;
};
using TextPtr = std::shared_ptr<OpenText>;

class Editor final : Ui::Owner {
  public:
    Editor(const EditorOptions& options, Terminal& terminal);
    ~Editor() = default;
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    void run();  // throws Stopped
    void finish();
    // Keep every unsaved text, whatever happens.
    void on_stop() override;
    const std::string& last_words() const { return last_words_; }  // what to say after the end

    using Command = void (Editor::*)();
    static const std::map<std::string, Command>& commands();

  private:
    using path = std::filesystem::path;

    // A half of the screen
    struct Pane {
        TextPtr text;
        Index top = 0;
        Index left = 0;
        Index top_part = 0;  // of a wrapped line
        int row = 0;         // place on the screen
        int height = 0;
        int text_col = 0;
        int text_width = 0;
        struct Row {
            Index line;
            Index begin, end;  // characters of the line
            Index left;        // the column of the text at the left edge
            bool first;        // of the line
        };
        std::vector<Row> rows;  // what is shown now
    };

    // ------------------------------------------------------------ texts and windows
    Pane& pane() { return panes_[active_]; }
    TextPtr text() const { return panes_[active_].text; }
    OpenText& current() { return *panes_[active_].text; }
    Document& doc() { return current().doc; }
    size_t index_of(const TextPtr& text) const;
    bool is_open(const TextPtr& text) const;
    TextPtr make_text() const;
    void add_text(const TextPtr& text);
    void show_text(const TextPtr& text);
    path folder_of_text();

    // ------------------------------------------------------------ files (editor_files.cpp)
    void open_initial();
    void open_files();
    struct OpenHow {
        std::optional<Encoding> encoding = std::nullopt;
        bool by_person = true;  // off: opened by the editor itself, no questions about the kind of the file
        std::vector<std::shared_ptr<crypt::Lock>> locks = {};
        bool restore = false;  // the person has agreed already to restore unsaved changes
    };
    TextPtr open_path(const path& name, const OpenHow& how);
    TextPtr open_path(const path& name) { return open_path(name, OpenHow{}); }
    void add_time_stamp(Document& doc);
    bool close_text(const TextPtr& text);
    bool may_close(const TextPtr& text, const Text& title);
    void remember(const OpenText& text);
    bool save_text(const TextPtr& text, const path& to = {}, bool unprotect = false);
    bool save_as(const TextPtr& text);
    bool not_saved(const OpenText& text);
    void after_saving(const path& file);
    struct NewFile {
        Text title;
        path folder;
        Text name;
        path own = {};     // may be replaced without a question
        path source = {};  // never this file
    };
    std::optional<path> ask_new_file(NewFile question);
    bool create_example(const path& file, Bytes text);
    static void write_over(const path& name, ByteView data);
    bool append_to_file(const path& name, const Text& text);
    std::optional<Encoding> choose_encoding(const Text& title, Encoding selected);
    void check_other_programs();
    bool reload(OpenText& text);
    void restore_session();

    // ------------------------------------------------------------ encrypted files
    std::optional<Text> ask_password(const Text& title, const Text& text);
    struct NewPassword {
        Text password, again;
    };
    std::optional<NewPassword> ask_new_password(const Text& text);
    bool fill_in_password(const Ui::Form& form, std::vector<Field>& fields);
    crypt::Unlocked unlock(ByteView data, const Text& name, std::vector<std::shared_ptr<crypt::Lock>> locks);
    // False if the file is encrypted and was not opened.
    bool load(Buffer& buffer, const path& name, std::optional<Encoding> encoding = std::nullopt,
              const std::vector<std::shared_ptr<crypt::Lock>>& locks = {});
    void tell(const Text& name, const crypt::Error& error);
    enum class Instead { nothing, as_text };
    Instead cannot_decrypt(const path& name, std::optional<Encoding> encoding, const crypt::Error& error,
                           TextPtr& opened);
    void set_password(const TextPtr& text);
    void remove_password(const TextPtr& text);
    void password_kept(const crypt::Lock* lock);
    void drop_old_copies(const path& file, bool changed);
    bool may_leave(const Text& title);

    // ------------------------------------------------------------ recovery (editor_recovery.cpp)
    void autosave(bool typing = false);
    void write_copy(OpenText& text);
    void drop_copy(OpenText& text);
    struct FoundCopy {
        Text text;
        std::shared_ptr<crypt::Lock> lock;
        std::time_t time;
    };
    std::optional<FoundCopy> read_copy(const recovery::Copy& copy, const Text& name,
                                       const std::shared_ptr<crypt::Lock>& lock);
    void offer_copy(const TextPtr& text, bool restore);
    void recover_untitled();
    void recover_files();
    enum class Answer { yes, no, later };
    Answer ask_to_restore(const Text& question);
    path rescue(const OpenText& text) const;

    // ------------------------------------------------------------ drawing (editor_draw.cpp)
    void draw_background() override { draw(); }
    void draw();
    void draw_and_show();
    void lay_out();
    void draw_menu_bar();
    void draw_tabs();
    void draw_ruler();
    void draw_divider();
    std::optional<Screen::Place> draw_pane(Pane& pane, bool active);
    // The colors of words between these columns of the text
    std::vector<syntax::Piece> colored_words(const OpenText& text, const Text& line, Index begin, Index end);
    struct RowLook;
    void draw_row(const Pane& pane, const Pane::Row& row, int y, const RowLook& look);
    void draw_status();
    void draw_function_keys();
    void show_cursor_shape(CursorShape shape);

    std::vector<Index> wrap_points(const Pane& pane, Index line) const;
    void scroll_to_cursor(Pane& pane);
    std::vector<Pane::Row> visible_rows(const Pane& pane) const;
    void scroll(Pane& pane, Index rows);

    // ------------------------------------------------------------ keys and mouse (editor.cpp)
    void loop();
    void on_idle();
    void on_idle_in_dialog() override { autosave(); }
    void dispatch(const Event& event);
    void handle(const Event& event);
    void move(const std::string& base, bool ctrl, bool alt, bool shift);
    void move_by_screen_rows(Index rows);
    bool handle_drawing(const std::string& key);
    void handle_mouse(const Mouse& mouse);
    void drag_outside(int direction);
    Pane* pane_at(int row);
    void execute(const std::string& command);
    void message(const Text& text, bool error = false);
    void busy(const Text& text);  // before work that takes a noticeable time

    // ------------------------------------------------------------ menu (editor_menu.cpp)
    struct MenuItem {
        Text label;  // empty: a line between items
        std::string key;
        std::string command;
        bool is_line() const { return command.empty(); }
    };
    struct Menu {
        Text title;
        std::vector<MenuItem> items;
    };
    void build_menus();
    int menu_for_letter(char32_t letter) const;
    std::optional<bool> is_checked(const std::string& command);
    bool is_available(const std::string& command) const;
    void run_menu(int which);

    // ------------------------------------------------------------ helpers of commands
    Text unit_text(Document& doc);
    void note_part(const Document& doc);
    struct Clip {
        std::shared_ptr<const Text> text;  // the clipboard and its history share it
        bool column = false;
    };
    void set_clipboard(Text text, bool column) {
        set_clipboard(Clip{std::make_shared<const Text>(std::move(text)), column});
    }
    void set_clipboard(const Clip& clip);
    void push_ring(const Clip& clip);
    std::optional<char32_t> symbol_table();
    std::optional<Pattern> make_pattern();
    std::vector<Field> search_fields(bool replace);
    bool ask_query(const Text& title, std::vector<Field>& fields);
    void add_history(const char* key, const Text& value);
    void find(bool backward);
    void draw_box(int style);
    void tell_replaced(Index count, const Text* query);
    void show_find_results();
    void jump_to_bookmark(int direction);
    std::optional<int> ask_number(const Text& title, const Text& label, int value, int lowest, int highest);
    void toggle(bool Config::* setting);
    void toggle_editing(bool Config::* setting, const char* name);
    void set_features();
    void apply_edit_settings();
    void apply_language();
    void apply_theme();
    void apply_mouse();
    void load_key_bindings();
    void reload_keys();
    void reload_config();
    bool tell_if_broken(const char* file);
    void stop_macro(const Text& text);
    void play_macro(int times);
    void filter_off();
    void set_language_of(OpenText& text, std::optional<Language> language);
    Speller& speller();
    void type(char32_t ch);
    bool is_autocorrected(const OpenText& text) const;
    void offer_result(const Text& title, const Text& text, const Text& result, const Text& separator);
    void calculate_in_window(const Text& expression);
    void view_hex(const path& file);
    void read_book_file(const path& file, std::optional<Encoding> encoding = std::nullopt);
    void show_book(const path& file, const path& name, ByteView data, std::optional<Encoding> encoding);
    enum class Format { html, rtf, docx, pdf };
    void export_as(Format format);
    void compare(const TextPtr& left, const TextPtr& right);
    Text now_as_text() const;
    std::vector<Text> completions(const Text& prefix);
    void delete_journal(const std::optional<std::string>& day);

    // ------------------------------------------------------------ commands, by their names in keys.json
#define DED_COMMAND(name) void cmd_##name();
#include "commands.inc"
#undef DED_COMMAND

    // ------------------------------------------------------------ data
    EditorOptions options_;
    Terminal& terminal_;
    Keyboard keyboard_;
    Ui ui_;
    Config config_;
    State state_;
    Trash trash_;
    std::shared_ptr<EditSettings> settings_;
    recovery::Copies copies_;

    std::vector<TextPtr> texts_;
    std::vector<Pane> panes_;
    size_t active_ = 0;
    bool running_ = true;
    bool follow_ = true;  // scroll to the cursor
    bool drawn_ = false;  // the screen shows what the last key did
    CursorShape shape_ = CursorShape::terminal;

    struct Message {
        Text text;
        bool error;
        std::chrono::steady_clock::time_point time;
    };
    std::optional<Message> message_;
    std::optional<Screen::Place> cursor_;  // on the screen, after draw()
    std::string last_words_;

    // Places on the screen
    struct Zone {
        int begin, end;
        size_t index;
    };
    std::vector<Zone> menu_zones_;
    std::vector<Zone> tab_zones_;
    std::vector<Zone> key_zones_;
    std::optional<int> tabs_row_, ruler_row_, divider_row_, keys_row_;
    int status_row_ = 0;

    std::vector<Menu> menus_;
    std::map<std::string, std::string> bindings_;
    std::string last_command_, previous_command_;

    bool drawing_ = false;  // the mode for drawing frames
    size_t pen_ = 0;

    // The mouse
    bool dragging_ = false;
    struct Click {
        std::chrono::steady_clock::time_point time;
        Position at{-1, -1};
    };
    Click last_click_;

    // Up and Down in wrapped lines return to this column
    struct Goal {
        const OpenText* text;
        Position cursor;
        Index column;
    };
    std::optional<Goal> goal_;

    // The clipboard
    Clip clip_{std::make_shared<const Text>()};
    std::vector<Clip> ring_;
    std::optional<Text> clip_lines_;  // this text was cut or copied as whole lines
    std::optional<Text> clip_part_;   // this one started in the middle of a line

    struct Search {
        Text query, replacement;
        PatternOptions options;
        bool backward = false;
    };
    Search search_;
    struct Result {
        TextPtr text;
        Index line, begin, end;
    };
    std::vector<Result> results_;

    // Macros
    std::optional<std::vector<Event>> recording_;
    size_t recorded_before_ = 0;                      // where the keys of the current command start
    bool recorded_secret_ = false;                    // something was typed into an encrypted file meanwhile
    std::optional<std::vector<Event>> secret_macro_;  // kept in memory, not in state.json
    bool typing_password_ = false;

    // Completion of words
    struct Completion {
        const OpenText* text;
        Position start, end;
        Text prefix;
        std::vector<Text> words;
        size_t index;
    };
    std::optional<Completion> completion_;
    syntax::Highlighter highlighter_;
    std::unique_ptr<Speller> speller_;
    AutoCorrect autocorrect_;
    std::weak_ptr<OpenText> compared_;  // the text of the last comparison

    size_t spot_ = 0;  // in the list of the latest edits
    Index symbol_ = 0;

    // Passwords typed while the files are opened on start
    std::optional<std::vector<std::shared_ptr<crypt::Lock>>> start_locks_;

    std::chrono::steady_clock::time_point last_autosave_ = std::chrono::steady_clock::now();
    std::chrono::steady_clock::duration copy_time_{};  // how long the last recovery copies took
};

}  // namespace ded
