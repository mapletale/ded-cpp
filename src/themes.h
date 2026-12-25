// Color themes. Colors come from the xterm palette of 256 and are reduced to 8 when needed.
#pragma once

#include <array>
#include <span>
#include <string>
#include <string_view>

#include "screen.h"
#include "terminal.h"

namespace ded {

// What a color is for. The names are those of the original ded.
enum class Role : uint8_t {
    text,
    curline,
    sel,
    linenum,
    linenum_cur,
    special,
    special_cur,
    margin,
    eof,
    menu,
    menu_hot,
    menu_sel,
    menu_sel_hot,
    menu_dis,
    status,
    status_hi,
    status_acc,
    status_mod,
    fkey_num,
    fkey_label,
    tabs,
    tab_active,
    tab_mod,
    dialog,
    dialog_border,
    dialog_title,
    dialog_hot,
    input,
    input_focus,
    button,
    button_sel,
    list_sel,
    list_dir,
    list_sel_dir,
    shadow,
    error,
    draw_cursor,
    match,
    diff_add,
    diff_del,
    diff_chg,
    calc_num,
    calc_op,
    calc_eq,
    // Upper and lower edges of buttons that look like tiles
    calc_num_edge,
    calc_op_edge,
    calc_eq_edge,
    button_sel_edge,
    count
};

// Kinds of words in program code
enum class Syntax : uint8_t { keyword, type, string, comment, number, key, tag, op, error, count };

struct ThemeName {
    const char* id;     // in config.json
    const char* title;  // in English, for the menu
};
std::span<const ThemeName> theme_names();

class Palette {
  public:
    // An unknown theme is replaced by the first one. Bold is off by default: many terminals draw it
    // as a wider or smeared font, and the letters run together.
    void apply(std::string_view theme, ColorDepth colors, bool bold = false);

    const Style& operator[](Role role) const { return styles_[static_cast<size_t>(role)]; }
    const Style& syntax(Syntax kind, bool current_line) const {
        return syntax_[static_cast<size_t>(kind)][current_line ? 1 : 0];
    }
    const std::string& name() const { return name_; }

    struct Border {
        char32_t top_left, top_right, bottom_left, bottom_right, horizontal, vertical, tee_left, tee_right;
    };
    const Border& border() const { return *border_; }
    bool tiles() const { return tiles_; }  // buttons can be drawn as colored tiles

  private:
    std::array<Style, static_cast<size_t>(Role::count)> styles_{};
    std::array<std::array<Style, 2>, static_cast<size_t>(Syntax::count)> syntax_{};
    std::string name_;
    const Border* border_ = nullptr;
    bool tiles_ = false;
};

// Reduce a color of the palette of 256 to the 8 basic ones. bold: the color is a bright one.
struct BasicColor {
    int color;
    bool bold;
};
BasicColor to_basic(int color, bool background);

}  // namespace ded
