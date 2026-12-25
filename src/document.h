// A document: the text with a cursor, a selection and all editing commands. Knows nothing about the
// screen.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "boxdraw.h"
#include "buffer.h"
#include "outline.h"
#include "pattern.h"
#include "trash.h"

namespace ded {

// Shared by all open documents.
struct EditSettings {
    int tab_width = 4;
    bool expand_tabs = true;
    bool auto_indent = true;
    int right_margin = 72;
    bool auto_wrap = false;
    Trash* trash = nullptr;  // where deleted text is kept, if anywhere
};

enum class LetterCase { upper, lower, title, sentence, swap };
enum class Alignment { left, center, right, justify };
enum class Found { no, yes, wrapped };  // wrapped: after going past the end of the text
enum class FoldResult { none, folded, unfolded };

class Document {
  public:
    explicit Document(std::shared_ptr<EditSettings> settings) : settings_(std::move(settings)) {}

    Buffer buffer;
    const EditSettings& settings() const { return *settings_; }

    // ------------------------------------------------------------ the cursor
    Position cursor() const { return cursor_; }
    void set_cursor(Position to);  // the nearest existing place
    Index cursor_x() const;        // column on the screen
    Index virtual_x() const;       // in a column block it may be past the end of the line
    Text line() const { return buffer.line(cursor_.row); }

    void move_left();
    void move_right();
    void move_vertically(Index rows);
    void move_home();  // to the first letter, then to the start of the line
    void move_end();
    void move_word_left();
    void move_word_right();
    void move_to_start();
    void move_to_end();
    void move_paragraph(int direction);
    void go_to_line(Index number);  // from 1
    bool match_bracket();
    // Move by columns of the screen, also past the end of the line (column block).
    void move_virtually(Index columns);
    void set_virtual_x(Index x);

    // ------------------------------------------------------------ the selection
    bool has_selection() const;
    bool is_column_selection() const { return column_; }
    std::optional<Position> anchor() const { return anchor_; }
    void clear_selection();
    void start_selection(bool column = false);
    void select(Position from, Position to);
    void select_all();
    void select_word();
    void select_line();
    std::pair<Position, Position> selection_range() const;  // only if there is a selection
    struct Rectangle {
        Index top, bottom, left, right;  // lines and columns of the screen
    };
    Rectangle rectangle() const;
    Text selection_text() const { return packed_selection().text(); }
    PackedText packed_selection() const;
    struct Size {
        Index lines, characters;
    };
    Size selection_size() const;
    std::pair<Index, Index> selected_lines() const;  // or the current line
    std::map<Index, textutil::Range> selected_spans() const;

    // ------------------------------------------------------------ typing
    bool overwrite = false;
    void type(char32_t ch);
    void insert_text(TextView text, EditKind kind = EditKind::paste);
    void paste_column(TextView text);
    void insert_lines(TextView lines);  // whole lines, above the current one
    void replace_range(Position from, Position to, TextView text);
    // Everything done in the function is undone together.
    void in_one_step(const std::function<void()>& edits);
    void newline();
    void tab();
    void backspace();
    void erase_right();
    void erase_word_left();
    void erase_word_right();
    void erase_to_line_end();
    void erase_selection(bool to_trash = true);
    // The last key would have joined lines with hidden ones between them, so it did nothing.
    bool blocked() const { return blocked_; }

    // ------------------------------------------------------------ whole lines
    Text erase_line(bool to_trash = true);
    void duplicate();
    void move_lines(int direction);
    void indent(int direction);
    Index strip_trailing();
    void sort_lines(bool reverse = false);

    // ------------------------------------------------------------ changing the text
    void change_case(LetterCase to);
    Index plain_letters();  // styled letters become ordinary ones; returns how many
    void set_text(TextView text);
    void format_paragraph(bool justify = false);
    void format_all(bool justify = false);
    void align(Alignment alignment);

    // ------------------------------------------------------------ search
    Found find(const Pattern& pattern, bool backward = false, bool wrap = true);
    bool is_match_selected(const Pattern& pattern) const { return selected_match(pattern).has_value(); }
    bool replace_current(const Pattern& pattern, const Replacement& replacement);
    Index replace_all(const Pattern& pattern, const Replacement& replacement, bool in_selection = false);

    // ------------------------------------------------------------ drawing
    // style: 1 or 2 lines, 0 an eraser, nothing: only move.
    void draw(boxdraw::Direction direction, std::optional<int> style);
    bool draw_box(int style = 1);

    // ------------------------------------------------------------ undo
    bool undo();
    bool redo();

    // ------------------------------------------------------------ hidden lines
    // While the filter is on, commands touch only the lines that are shown. A folded section is one
    // line for moving around, and copying or deleting its heading takes the whole section.
    Index next_row(Index row) const;  // the next line shown, or -1
    Index previous_row(Index row) const;
    Index step_rows(Index row, Index count) const;
    Index filter_lines(const Pattern& pattern, bool without = false);  // returns how many are shown
    void show_all();
    void reveal();  // a jump may land on a hidden line: show it
    outline::Style outline_style = outline::Style::prose;
    FoldResult toggle_fold();
    bool unfold(Index row);  // open the section folded under the row
    Index fold_all();
    void unfold_all() { buffer.folds.reset(); }
    bool is_folded(Index row) const;
    Index unit_end(Index row) const;  // the last line of the section folded under row, or row

    Text word_at_cursor() const;
    struct Statistics {
        Index lines, words, characters;
    };
    Statistics statistics() const;

  private:
    // One step of undo.
    class Step;

    int tabs() const { return settings_->tab_width; }
    void place(Index row, Index col) { cursor_ = {row, col}; }
    void remember_column() { wanted_x_ = cursor_x(); }
    void remember_spot();
    const Rows* hidden() const;
    std::vector<Index> shown_rows(Index first, Index last) const;
    std::pair<Index, Index> shown_ends() const;
    void snap();
    void open_fold();
    void drop_empty_folds();
    std::pair<Index, Index> selected_unit() const;
    textutil::Range columns(Index row, Index x1, Index x2) const;
    bool remove_selection(bool to_trash = true);
    void remove_shown(Position from, Position to);
    void remove_rows(const std::vector<Index>& rows);
    void to_trash(PackedText text, Trash::Kind kind, Index row) const;
    bool is_hidden_beside(int direction);
    void wrap_while_typing();
    void shift_columns(Index row, Index delta);
    std::optional<Rows> fold_part(Index first, Index last) const;
    void set_fold_part(Index row, const std::optional<Rows>& part);
    std::optional<textutil::Range> paragraph(Index row) const;
    Text formatted(Index first, Index last, bool justify) const;  // these lines as one paragraph
    std::optional<Pattern::Match> selected_match(const Pattern& pattern) const;
    void pad(Index row, Index col);
    void draw_cell(Position at, boxdraw::Direction direction, int style);

    std::shared_ptr<EditSettings> settings_;
    Position cursor_;
    Index wanted_x_ = 0;  // the column to return to when moving through short lines
    std::optional<Position> anchor_;
    Index anchor_x_ = 0;
    bool column_ = false;
    bool blocked_ = false;
    bool in_step_ = false;
    struct Drawn {
        Position at;
        char32_t character;
        boxdraw::Links links;
    };
    std::optional<Drawn> drawn_;  // the true links of the end of a line
};

Text change_case(TextView text, LetterCase to);

}  // namespace ded
