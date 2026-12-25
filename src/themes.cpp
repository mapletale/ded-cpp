#include "themes.h"

#include <algorithm>
#include <limits>
#include <optional>

#include "i18n.h"

namespace ded {
namespace {

constexpr unsigned kBold = 1;
constexpr unsigned kUnderline = 2;
constexpr unsigned kReverse = 4;

struct Color {
    int foreground;
    int background;
    unsigned flags = 0;
};

enum class Edge { single_line, double_line };

constexpr size_t kRoles = static_cast<size_t>(Role::calc_num_edge);

struct Theme {
    ThemeName name;
    Edge edge;
    std::array<Color, kRoles> colors;  // in the order of Role
    std::array<Color, static_cast<size_t>(Syntax::count)> syntax;
};

// clang-format off
constexpr Theme kThemes[] = {
    {{"modern", N_("Modern dark")},
     Edge::single_line,
     {{
         {252, 235},  // text
         {255, 236},  // curline
         {255, 24},  // sel
         {240, 235},  // linenum
         {214, 236, kBold},  // linenum_cur
         {66, 235},  // special
         {66, 236},  // special_cur
         {237, 235},  // margin
         {238, 235},  // eof
         {250, 237},  // menu
         {214, 237, kBold},  // menu_hot
         {255, 31},  // menu_sel
         {226, 31, kBold},  // menu_sel_hot
         {243, 237},  // menu_dis
         {250, 238},  // status
         {255, 238, kBold},  // status_hi
         {16, 214, kBold},  // status_acc
         {16, 167, kBold},  // status_mod
         {214, 235, kBold},  // fkey_num
         {250, 237},  // fkey_label
         {245, 236},  // tabs
         {255, 235, kBold},  // tab_active
         {214, 236, kBold},  // tab_mod
         {252, 238},  // dialog
         {39, 238},  // dialog_border
         {214, 238, kBold},  // dialog_title
         {214, 238, kBold},  // dialog_hot
         {255, 235},  // input
         {255, 24},  // input_focus
         {252, 240},  // button
         {255, 31, kBold},  // button_sel
         {255, 31},  // list_sel
         {117, 238, kBold},  // list_dir
         {255, 31, kBold},  // list_sel_dir
         {242, 233},  // shadow
         {255, 124, kBold},  // error
         {16, 214},  // draw_cursor
         {16, 179},  // match
         {252, 22},  // diff_add
         {252, 52},  // diff_del
         {255, 239},  // diff_chg
         {255, 242},  // calc_num
         {214, 235},  // calc_op
         {16, 214},  // calc_eq
     }},
     {{
         {176, -1},  // keyword
         {80, -1},  // type
         {150, -1},  // string
         {244, -1},  // comment
         {215, -1},  // number
         {117, -1},  // key
         {75, -1, kBold},  // tag
         {180, -1},  // op
         {203, -1, kUnderline},  // error
     }}},
    {{"lexicon", N_("Classic (Lexicon)")},
     Edge::double_line,
     {{
         {15, 4},  // text
         {15, 4, kBold},  // curline
         {0, 6},  // sel
         {6, 4},  // linenum
         {11, 4, kBold},  // linenum_cur
         {6, 4},  // special
         {6, 4},  // special_cur
         {6, 4},  // margin
         {6, 4},  // eof
         {0, 6},  // menu
         {15, 6, kBold},  // menu_hot
         {15, 0},  // menu_sel
         {11, 0, kBold},  // menu_sel_hot
         {8, 6},  // menu_dis
         {0, 6},  // status
         {15, 6, kBold},  // status_hi
         {15, 1, kBold},  // status_acc
         {11, 1, kBold},  // status_mod
         {15, 0, kBold},  // fkey_num
         {0, 6},  // fkey_label
         {0, 6},  // tabs
         {11, 4, kBold},  // tab_active
         {1, 6, kBold},  // tab_mod
         {0, 7},  // dialog
         {15, 7, kBold},  // dialog_border
         {1, 7, kBold},  // dialog_title
         {1, 7, kBold},  // dialog_hot
         {15, 4},  // input
         {11, 4, kBold},  // input_focus
         {0, 6},  // button
         {15, 2, kBold},  // button_sel
         {15, 0},  // list_sel
         {4, 7, kBold},  // list_dir
         {11, 0, kBold},  // list_sel_dir
         {8, 0},  // shadow
         {15, 1, kBold},  // error
         {0, 11},  // draw_cursor
         {0, 3},  // match
         {15, 2},  // diff_add
         {15, 1},  // diff_del
         {11, 4},  // diff_chg
         {15, 4},  // calc_num
         {0, 6},  // calc_op
         {15, 1},  // calc_eq
     }},
     {{
         {15, -1, kBold},  // keyword
         {14, -1},  // type
         {10, -1},  // string
         {7, -1},  // comment
         {13, -1},  // number
         {11, -1},  // key
         {11, -1, kBold},  // tag
         {14, -1},  // op
         {9, -1, kBold | kUnderline},  // error
     }}},
    {{"light", N_("Light")},
     Edge::single_line,
     {{
         {236, 255},  // text
         {232, 254},  // curline
         {232, 153},  // sel
         {247, 255},  // linenum
         {25, 254, kBold},  // linenum_cur
         {110, 255},  // special
         {110, 254},  // special_cur
         {253, 255},  // margin
         {252, 255},  // eof
         {236, 252},  // menu
         {25, 252, kBold},  // menu_hot
         {255, 25},  // menu_sel
         {229, 25, kBold},  // menu_sel_hot
         {246, 252},  // menu_dis
         {236, 252},  // status
         {232, 252, kBold},  // status_hi
         {255, 25, kBold},  // status_acc
         {255, 160, kBold},  // status_mod
         {25, 255, kBold},  // fkey_num
         {236, 252},  // fkey_label
         {242, 253},  // tabs
         {232, 255, kBold},  // tab_active
         {160, 253, kBold},  // tab_mod
         {236, 254},  // dialog
         {25, 254},  // dialog_border
         {25, 254, kBold},  // dialog_title
         {25, 254, kBold},  // dialog_hot
         {232, 255},  // input
         {232, 153},  // input_focus
         {236, 251},  // button
         {255, 25, kBold},  // button_sel
         {255, 25},  // list_sel
         {25, 254, kBold},  // list_dir
         {255, 25, kBold},  // list_sel_dir
         {245, 250},  // shadow
         {255, 160, kBold},  // error
         {255, 166},  // draw_cursor
         {232, 222},  // match
         {232, 194},  // diff_add
         {232, 224},  // diff_del
         {232, 230},  // diff_chg
         {232, 231},  // calc_num
         {25, 250},  // calc_op
         {255, 166},  // calc_eq
     }},
     {{
         {90, -1},  // keyword
         {24, -1},  // type
         {28, -1},  // string
         {245, -1},  // comment
         {130, -1},  // number
         {25, -1},  // key
         {25, -1, kBold},  // tag
         {94, -1},  // op
         {160, -1, kUnderline},  // error
     }}},
    {{"terminal", N_("Terminal colors")},
     Edge::single_line,
     {{
         {-1, -1},  // text
         {-1, -1, kBold},  // curline
         {0, 7},  // sel
         {8, -1},  // linenum
         {3, -1, kBold},  // linenum_cur
         {6, -1},  // special
         {6, -1},  // special_cur
         {8, -1},  // margin
         {8, -1},  // eof
         {0, 7},  // menu
         {1, 7, kBold},  // menu_hot
         {7, 4},  // menu_sel
         {3, 4, kBold},  // menu_sel_hot
         {8, 7},  // menu_dis
         {0, 7},  // status
         {0, 7, kBold},  // status_hi
         {0, 3, kBold},  // status_acc
         {7, 1, kBold},  // status_mod
         {-1, -1, kBold},  // fkey_num
         {0, 6},  // fkey_label
         {0, 7},  // tabs
         {-1, -1, kBold},  // tab_active
         {1, 7, kBold},  // tab_mod
         {0, 7},  // dialog
         {4, 7, kBold},  // dialog_border
         {1, 7, kBold},  // dialog_title
         {1, 7, kBold},  // dialog_hot
         {7, 0},  // input
         {7, 4, kBold},  // input_focus
         {0, 6},  // button
         {7, 4, kBold},  // button_sel
         {7, 4},  // list_sel
         {4, 7, kBold},  // list_dir
         {3, 4, kBold},  // list_sel_dir
         {8, 0},  // shadow
         {7, 1, kBold},  // error
         {0, 3},  // draw_cursor
         {0, 3},  // match
         {0, 2},  // diff_add
         {7, 1},  // diff_del
         {3, -1},  // diff_chg
         {7, 0},  // calc_num
         {0, 6},  // calc_op
         {0, 3},  // calc_eq
     }},
     {{
         {5, -1},  // keyword
         {6, -1},  // type
         {2, -1},  // string
         {8, -1},  // comment
         {3, -1},  // number
         {4, -1},  // key
         {4, -1, kBold},  // tag
         {3, -1},  // op
         {1, -1, kUnderline},  // error
     }}},
};

// A terminal without colors: reverse video for panels and the selection, bold for accents
constexpr std::array<unsigned, kRoles> kMono = {{
    0,  // text
    0,  // curline
    kReverse,  // sel
    0,  // linenum
    kBold,  // linenum_cur
    kBold,  // special
    kBold,  // special_cur
    0,  // margin
    0,  // eof
    kReverse,  // menu
    kReverse | kBold | kUnderline,  // menu_hot
    0,  // menu_sel
    kBold | kUnderline,  // menu_sel_hot
    kReverse,  // menu_dis
    kReverse,  // status
    kReverse | kBold,  // status_hi
    kBold,  // status_acc
    kBold,  // status_mod
    kBold,  // fkey_num
    kReverse,  // fkey_label
    kReverse,  // tabs
    kBold,  // tab_active
    kReverse | kBold,  // tab_mod
    0,  // dialog
    kBold,  // dialog_border
    kBold,  // dialog_title
    kBold | kUnderline,  // dialog_hot
    kUnderline,  // input
    kReverse,  // input_focus
    0,  // button
    kReverse | kBold,  // button_sel
    kReverse,  // list_sel
    kBold,  // list_dir
    kReverse | kBold,  // list_sel_dir
    0,  // shadow
    kReverse | kBold,  // error
    kReverse,  // draw_cursor
    kUnderline,  // match
    kReverse,  // diff_add
    kReverse,  // diff_del
    kBold,  // diff_chg
    0,  // calc_num
    kBold,  // calc_op
    kReverse,  // calc_eq
}};
// clang-format on

constexpr Palette::Border kSingle{U'┌', U'┐', U'└', U'┘', U'─', U'│', U'├', U'┤'};
constexpr Palette::Border kDouble{U'╔', U'╗', U'╚', U'╝', U'═', U'║', U'╟', U'╢'};

using Rgb = std::array<int, 3>;

Rgb rgb_of(int color) {
    static constexpr Rgb kFirst[] = {{0, 0, 0},       {128, 0, 0},   {0, 128, 0},   {128, 128, 0},
                                     {0, 0, 128},     {128, 0, 128}, {0, 128, 128}, {192, 192, 192},
                                     {128, 128, 128}, {255, 0, 0},   {0, 255, 0},   {255, 255, 0},
                                     {92, 92, 255},   {255, 0, 255}, {0, 255, 255}, {255, 255, 255}};
    if (color < 16) {
        return kFirst[color];
    }
    if (color < 232) {
        static constexpr int kSteps[] = {0, 95, 135, 175, 215, 255};
        color -= 16;
        return {kSteps[color / 36], kSteps[color / 6 % 6], kSteps[color % 6]};
    }
    const int level = 8 + (color - 232) * 10;
    return {level, level, level};
}

Style style_of(unsigned flags, bool allow_bold) {
    Style style;
    style.bold = allow_bold && (flags & kBold) != 0;
    style.underline = (flags & kUnderline) != 0;
    style.reverse = (flags & kReverse) != 0;
    return style;
}

void set_colors(Style& style, int foreground, int background, ColorDepth depth) {
    if (depth != ColorDepth::full) {
        const BasicColor front = to_basic(foreground, false);
        const int back = to_basic(background, true).color;
        style.bold = style.bold || front.bold;
        foreground = front.color == back && back >= 0 ? (back == 0 ? 7 : 0) : front.color;
        background = back;
    }
    style.foreground = static_cast<int16_t>(foreground);
    style.background = static_cast<int16_t>(background);
}

}  // namespace

BasicColor to_basic(int color, bool background) {
    if (color < 8) {
        return {color, false};
    }
    if (color < 16) {
        return {color - 8, !background};
    }
    const Rgb rgb = rgb_of(color);
    if (color >= 232) {
        const int level = rgb[0];
        if (level < 60) {
            return {0, false};
        }
        if (level < 140) {
            return {0, !background};
        }
        return {7, level >= 200 && !background};
    }
    static constexpr Rgb kBasic[] = {{0, 0, 0},   {205, 0, 0},   {0, 205, 0},   {205, 205, 0},
                                     {0, 0, 238}, {205, 0, 205}, {0, 205, 205}, {229, 229, 229}};
    int best = 0;
    int distance = std::numeric_limits<int>::max();
    for (int i = 0; i < 8; ++i) {
        int sum = 0;
        for (size_t part = 0; part < 3; ++part) {
            const int difference = kBasic[i][part] - rgb[part];
            sum += difference * difference;
        }
        if (sum < distance) {
            best = i;
            distance = sum;
        }
    }
    return {best, *std::max_element(rgb.begin(), rgb.end()) > 200 && !background};
}

std::span<const ThemeName> theme_names() {
    static const auto names = [] {
        std::array<ThemeName, std::size(kThemes)> out{};
        std::transform(std::begin(kThemes), std::end(kThemes), out.begin(),
                       [](const Theme& theme) { return theme.name; });
        return out;
    }();
    return names;
}

void Palette::apply(std::string_view wanted, ColorDepth depth, bool bold) {
    const auto* found = std::find_if(std::begin(kThemes), std::end(kThemes),
                                     [&](const Theme& t) { return wanted == t.name.id; });
    const Theme& theme = found != std::end(kThemes) ? *found : kThemes[0];
    name_ = theme.name.id;
    border_ = theme.edge == Edge::double_line ? &kDouble : &kSingle;
    const bool color = depth != ColorDepth::mono;
    styles_.fill({});
    for (size_t i = 0; i < kRoles; ++i) {
        styles_[i] = style_of(color ? theme.colors[i].flags : kMono[i], bold || !color);
        if (color) {
            set_colors(styles_[i], theme.colors[i].foreground, theme.colors[i].background, depth);
        }
    }
    const auto color_of = [&](Role role) { return theme.colors[static_cast<size_t>(role)]; };
    for (size_t i = 0; i < theme.syntax.size(); ++i) {
        for (const Role line : {Role::text, Role::curline}) {
            Style& style = syntax_[i][line == Role::curline ? 1 : 0];
            style = style_of(theme.syntax[i].flags, bold);
            if (color) {
                set_colors(style, theme.syntax[i].foreground, color_of(line).background, depth);
            }
        }
    }
    tiles_ = color;
    const int panel = color_of(Role::dialog).background;
    struct Tile {
        Role button, edge;
    };
    for (const auto& [button, edge] :
         {Tile{Role::calc_num, Role::calc_num_edge}, Tile{Role::calc_op, Role::calc_op_edge},
          Tile{Role::calc_eq, Role::calc_eq_edge}, Tile{Role::button_sel, Role::button_sel_edge}}) {
        int own = color_of(button).background;
        if (depth == ColorDepth::basic) {
            own = to_basic(own, true).color;
        }
        if (color && (depth == ColorDepth::full || own != to_basic(panel, true).color)) {
            set_colors(styles_[static_cast<size_t>(edge)], own, panel, depth);
        } else {
            tiles_ = false;
        }
    }
}

}  // namespace ded
