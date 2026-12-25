#include <algorithm>

#include "editor.h"
#include "i18n.h"
#include "unicode.h"

namespace ded {
namespace {

struct ItemRow {
    const char* label = nullptr;  // null: a line
    const char* key = "";
    const char* command = "";
};
struct MenuRow {
    const char* title;
    std::vector<ItemRow> items;
};

const std::vector<MenuRow>& all_menus() {
    static const std::vector<MenuRow> menus{
        {N_("&File"),
         {{N_("&New"), "C-n", "new"},
          {N_("&Open..."), "F3", "open"},
          {N_("&Recent files..."), "", "recent"},
          {N_("&Journal of files..."), "", "journal"},
          {},
          {N_("Open &book..."), "", "open_book"},
          {N_("Read as boo&k"), "S-F3", "read_book"},
          {},
          {N_("&Save"), "F2", "save"},
          {N_("Save &as..."), "S-F2", "save_as"},
          {N_("Sa&ve all"), "", "save_all"},
          {N_("Encr&ypt with password..."), "", "password"},
          {},
          {N_("&Encoding for saving..."), "", "set_encoding"},
          {N_("Re&load with encoding..."), "", "reload_encoding"},
          {N_("Line en&dings (LF/CRLF)..."), "", "set_eol"},
          {},
          {N_("&Insert file..."), "", "insert_file"},
          {N_("&Write block to file..."), "", "write_block"},
          {N_("S&tatistics"), "", "stats"},
          {},
          {N_("Export (HT&ML, RTF, DOCX, PDF)..."), "", "export"},
          {N_("&Print..."), "C-p", "print"},
          {},
          {N_("&Close window"), "C-w", "close"},
          {N_("E&xit"), "M-x", "quit"}}},
        {N_("&Edit"),
         {{N_("&Undo"), "C-z", "undo"},
          {N_("&Redo"), "C-y", "redo"},
          {},
          {N_("Cu&t"), "C-x", "cut"},
          {N_("&Copy"), "C-c", "copy"},
          {N_("&Paste"), "C-v", "paste"},
          {N_("Paste from &history..."), "M-Ins", "paste_ring"},
          {N_("Select &all"), "C-a", "select_all"},
          {},
          {N_("&Delete line"), "F8", "delete_line"},
          {N_("Dup&licate line"), "C-d", "duplicate"},
          {N_("Mo&ve line up"), "M-Up", "line_up"},
          {N_("Move line do&wn"), "M-Down", "line_down"},
          {N_("Delete to &end of line"), "C-e", "delete_eol"},
          {N_("Deleted te&xt..."), "S-F8", "trash"},
          {},
          {N_("Word completio&n"), "M-/", "complete_word"},
          {N_("&Insert date and time"), "F5", "insert_datetime"},
          {},
          {N_("&Symbol table..."), "C-t", "symbols"},
          {N_("&Overwrite mode"), "Ins", "toggle_overwrite"}}},
        {N_("&Search"),
         {{N_("&Find..."), "F7", "find"},
          {N_("Find &next"), "S-F7", "find_next"},
          {N_("Find &previous"), "M-F7", "find_prev"},
          {N_("&Replace..."), "C-r", "replace"},
          {},
          {N_("&Show only lines with..."), "C-u", "filter"},
          {},
          {N_("&Go to line..."), "C-g", "goto"},
          {N_("Back to last &edit"), "S-F5", "go_back"},
          {N_("Matching &bracket"), "C-]", "match_bracket"}}},
        {N_("&Block"),
         {{N_("Select &word"), "", "select_word"},
          {N_("Select &line"), "", "select_line"},
          {N_("&Column block"), "M-c", "toggle_column"},
          {},
          {N_("Indent &right"), "Tab", "indent"},
          {N_("Indent l&eft"), "S-Tab", "unindent"},
          {},
          {N_("&UPPER CASE"), "M-u", "upper"},
          {N_("l&ower case"), "M-l", "lower"},
          {N_("&Title Case"), "", "title"},
          {N_("&Sentence case"), "", "sentence"},
          {N_("to&GGLE cASE"), "", "swapcase"},
          {},
          {N_("Sort li&nes"), "", "sort"},
          {N_("Sort re&versed"), "", "sort_rev"},
          {N_("Strip trailing s&paces"), "", "strip"},
          {},
          {N_("&Box around block"), "C-b", "draw_box"},
          {N_("Double-line bo&x"), "", "draw_box2"}}},
        {N_("F&ormat"),
         {{N_("&Format paragraph"), "F9", "format_para"},
          {N_("&Justify paragraph"), "S-F9", "format_para_justify"},
          {N_("Format &all text"), "", "format_all"},
          {},
          {N_("Align &left"), "", "align_left"},
          {N_("Align &center"), "", "align_center"},
          {N_("Align &right"), "", "align_right"},
          {N_("Justify li&nes"), "", "align_justify"},
          {},
          {N_("Right &margin..."), "", "set_margin"},
          {N_("Auto &wrap while typing"), "", "toggle_wrap"},
          {N_("Auto &indent"), "", "toggle_indent"},
          {N_("&Tab width..."), "", "set_tab"},
          {N_("&Spaces instead of Tab"), "", "toggle_expand"},
          {},
          {N_("Convert st&yled letters to plain"), "", "plain_letters"},
          {},
          {N_("Aut&oCorrect while typing"), "", "toggle_autocorrect"},
          {N_("AutoCorrect &dictionary..."), "", "autocorrect_list"}}},
        {N_("&View"),
         {{N_("Line &numbers"), "", "toggle_numbers"},
          {N_("Highlight &current line"), "", "toggle_curline"},
          {N_("Show &invisible characters"), "C-F8", "toggle_ws"},
          {N_("B&old fonts"), "", "toggle_bold"},
          {N_("Right margin &guide"), "", "toggle_margin"},
          {N_("R&uler"), "", "toggle_ruler"},
          {N_("&Function key bar"), "", "toggle_fkeys"},
          {},
          {N_("&Draw frames"), "F4", "draw_mode"},
          {},
          {N_("Color &theme..."), "", "theme"},
          {N_("&Mouse"), "", "toggle_mouse"},
          {N_("Cursor &shape..."), "", "cursor_shape"},
          {N_("&Backup copies (file~)"), "", "toggle_backup"},
          {N_("&Autosave copies"), "", "toggle_autosave"},
          {N_("R&estore session on start"), "", "toggle_session"},
          {},
          {N_("Word w&rap"), "M-z", "toggle_word_wrap"},
          {N_("S&yntax highlighting"), "", "toggle_syntax"},
          {N_("Synta&x language..."), "", "syntax_lang"},
          {},
          {N_("Fold or o&pen section"), "M--", "toggle_fold"},
          {N_("Fold or open e&very section"), "M-_", "fold_all"},
          {},
          {N_("&Language..."), "", "language"}}},
        {N_("&Window"),
         {{N_("&Next"), "F6", "next_doc"},
          {N_("&Previous"), "S-F6", "prev_doc"},
          {N_("&List of windows..."), "M-0", "window_list"},
          {},
          {N_("&Split screen"), "C-\\", "split"},
          {N_("&Other half"), "F12", "other_pane"},
          {},
          {N_("&Compare two texts..."), "", "compare"}}},
        {N_("&Tools"),
         {{N_("Check &spelling..."), "C-F7", "spell_check"},
          {N_("Spell check as you &type"), "", "toggle_spell"},
          {N_("Spelling &languages..."), "", "spell_languages"},
          {},
          {N_("&Record macro / stop"), "M-m", "macro_record"},
          {N_("&Play macro"), "M-p", "macro_play"},
          {N_("Play macro &N times..."), "", "macro_play_n"},
          {},
          {N_("&Find in all windows..."), "", "find_all"},
          {N_("Last search res&ults..."), "", "find_results"},
          {},
          {N_("Toggle &bookmark"), "C-F2", "toggle_bookmark"},
          {N_("Ne&xt bookmark"), "M-PgDn", "next_bookmark"},
          {N_("Pre&vious bookmark"), "M-PgUp", "prev_bookmark"},
          {N_("Bookmark l&ist..."), "", "bookmark_list"},
          {N_("Clear book&marks"), "", "clear_bookmarks"},
          {},
          {N_("&Add up numbers in block"), "", "sum_block"},
          {N_("&Calculator..."), "M-=", "calc"},
          {N_("&Hex view"), "C-F3", "hex_view"},
          {N_("Hex view of &other file..."), "", "hex_open"},
          {},
          {N_("S&witch features on and off..."), "", "features"},
          {N_("&Key bindings..."), "", "keybindings"},
          {N_("Settings fil&e..."), "", "settings_file"}}},
        {N_("&Help"), {{N_("&Keys"), "F1", "help"}, {N_("&About"), "", "about"}}},
    };
    return menus;
}

// Alt+letter opens a menu in any language of the interface
constexpr TextView kLetters = U"fesbovwth";

// "Ctrl+S", "Alt+↑"
Text key_label(TextView key) {
    Text out;
    while (key.size() > 2 && key[1] == U'-') {
        out += key[0] == U'C' ? U"Ctrl+" : key[0] == U'M' ? U"Alt+" : U"Shift+";
        key.remove_prefix(2);
    }
    if (key.size() == 1) {
        return out + unicode::to_upper(key[0]);
    }
    return out + (key == U"Up"      ? Text(U"↑")
                  : key == U"Down"  ? Text(U"↓")
                  : key == U"Left"  ? Text(U"←")
                  : key == U"Right" ? Text(U"→")
                                    : Text(key));
}

int columns(TextView text) {
    return static_cast<int>(textutil::display_width(text));
}

}  // namespace

bool Editor::is_available(const std::string& command) const {
    return command == "filter"                                 ? config_.filter
           : command == "trash"                                ? config_.trash
           : command == "toggle_fold" || command == "fold_all" ? config_.folding
           : command == "compare"                              ? config_.compare
           : command == "journal"                              ? config_.journal
           : command == "password"                             ? config_.encryption
                                                               : true;
}

void Editor::build_menus() {
    menus_.clear();
    for (const MenuRow& row : all_menus()) {
        Menu menu{say(row.title), {}};
        for (const ItemRow& item : row.items) {
            if (item.label != nullptr && is_available(item.command)) {
                menu.items.push_back({say(item.label), item.key, item.command});
            } else if (item.label == nullptr && !menu.items.empty() && !menu.items.back().is_line()) {
                menu.items.emplace_back();
            }
        }
        if (menu.items.back().is_line()) {
            menu.items.pop_back();
        }
        menus_.push_back(std::move(menu));
    }
}

int Editor::menu_for_letter(char32_t letter) const {
    // The highlighted letter in the current language first, then the English one
    for (size_t i = 0; i < menus_.size(); ++i) {
        if (is_hot_key(letter, HotLabel(menus_[i].title).letter())) {
            return static_cast<int>(i);
        }
    }
    const size_t at = kLetters.find(letter);
    return at == TextView::npos ? -1 : static_cast<int>(at);
}

std::optional<bool> Editor::is_checked(const std::string& command) {
    const Document& d = doc();
    const std::map<std::string, bool> marks{
        {"toggle_numbers", config_.line_numbers},
        {"toggle_curline", config_.highlight_line},
        {"toggle_ws", config_.show_whitespace},
        {"toggle_bold", config_.bold},
        {"toggle_margin", config_.show_margin},
        {"toggle_fkeys", config_.fkey_bar},
        {"toggle_mouse", config_.mouse},
        {"toggle_backup", config_.backup},
        {"toggle_wrap", settings_->auto_wrap},
        {"toggle_indent", settings_->auto_indent},
        {"toggle_expand", settings_->expand_tabs},
        {"toggle_overwrite", d.overwrite},
        {"toggle_column", d.is_column_selection() && d.has_selection()},
        {"draw_mode", drawing_},
        {"split", panes_.size() > 1},
        {"toggle_word_wrap", config_.word_wrap},
        {"toggle_syntax", config_.syntax},
        {"toggle_spell", config_.spell_check},
        {"toggle_session", config_.restore_session},
        {"toggle_autosave", config_.autosave},
        {"macro_record", recording_.has_value()},
        {"toggle_ruler", config_.ruler},
        {"toggle_autocorrect", config_.autocorrect},
        {"filter", d.buffer.filter.has_value()},
        {"password", d.buffer.lock != nullptr},
    };
    const auto it = marks.find(command);
    return it == marks.end() ? std::nullopt : std::optional(it->second);
}

void Editor::run_menu(int which) {
    Screen& screen = ui_.screen();
    auto menu_index = static_cast<size_t>(which);
    int selected = 0;
    int top = 0;
    while (true) {
        const Menu& menu = menus_[menu_index];
        std::vector<MenuItem> items = menu.items;
        const auto [screen_rows, screen_cols] = screen.size();
        if (static_cast<int>(items.size()) + 3 > screen_rows) {
            std::erase_if(items, [](const MenuItem& item) { return item.is_line(); });
        }
        const int count = static_cast<int>(items.size());
        const auto is_line = [&](int i) { return items[static_cast<size_t>(i)].is_line(); };
        selected = std::min(selected, count - 1);
        while (is_line(selected)) {
            selected = (selected + 1) % count;
        }
        draw();
        const Style& plain = ui_.style(Role::menu);
        const Style& chosen = ui_.style(Role::menu_sel);
        const auto zone = std::find_if(menu_zones_.begin(), menu_zones_.end(),
                                       [&](const Zone& z) { return z.index == menu_index; });
        const auto [begin, end] = zone != menu_zones_.end()
                                      ? std::pair(zone->begin, zone->end)
                                      : std::pair(std::max(0, screen_cols - 12), screen_cols);
        screen.fill(0, begin, end - begin, chosen);
        ui_.put_label(0, begin + 1, HotLabel(menu.title), chosen, ui_.style(Role::menu_sel_hot));

        std::vector<Text> keys;
        int label_width = 0;
        int key_width = 0;
        for (const MenuItem& item : items) {
            std::string key = item.key;
            const auto bound = bindings_.find(key);
            if (!item.is_line() && (bound == bindings_.end() || bound->second != item.command)) {
                const auto any = std::find_if(bindings_.begin(), bindings_.end(), [&](const auto& binding) {
                    return binding.second == item.command;
                });
                key = any == bindings_.end() ? "" : any->first;
            }
            keys.push_back(key_label(unicode::from_utf8(key)));
            label_width = std::max(label_width, columns(HotLabel(item.label).text) + 4);
            key_width = std::max(key_width, columns(keys.back()));
        }
        const int width = std::min(label_width + key_width + 4, screen_cols);
        const int visible = std::max(1, std::min(count, screen_rows - 3));
        top = std::clamp(top, std::max(0, selected - visible + 1), selected);
        top = std::min(top, count - visible);  // the window may have become taller
        const Ui::Box box{1, std::min(begin, std::max(0, screen_cols - width - 2)), visible + 2, width};
        ui_.draw_frame(box, {}, {Role::menu, Role::menu, Role::menu});
        if (top > 0) {
            screen.put(box.row, box.col + width - 3, U"↑", ui_.style(Role::menu_hot));
        }
        if (top + visible < count) {
            screen.put(box.row + box.height - 1, box.col + width - 3, U"↓", ui_.style(Role::menu_hot));
        }
        for (int i = top; i < top + visible; ++i) {
            const MenuItem& item = items[static_cast<size_t>(i)];
            const int row = box.row + 1 + i - top;
            if (item.is_line()) {
                ui_.draw_separator(row, box, Role::menu);
                continue;
            }
            const Style& look = i == selected ? chosen : plain;
            const Style& hot = ui_.style(i == selected ? Role::menu_sel_hot : Role::menu_hot);
            screen.fill(row, box.col + 1, width - 2, look);
            if (is_checked(item.command).value_or(false)) {
                screen.put(row, box.col + 1, U"√", hot);
            }
            ui_.put_label(row, box.col + 3, HotLabel(item.label), look, hot);
            const Text& key = keys[static_cast<size_t>(i)];
            screen.put(row, box.col + width - 2 - columns(key), key, look);
        }
        ui_.show();

        const Event event = ui_.read();
        const std::string& key = event.key;
        const auto menu_count = menus_.size();
        if (key == "Esc" || key == "F10") {
            return;
        }
        if (key == "Left" || key == "Right") {
            menu_index = (menu_index + (key == "Left" ? menu_count - 1 : 1)) % menu_count;
            selected = top = 0;
        } else if (key == "Up") {
            do {
                selected = (selected + count - 1) % count;
            } while (is_line(selected));
        } else if (key == "Down") {
            selected = (selected + 1) % count;
        } else if (key == "Home" || key == "PgUp") {
            selected = 0;
        } else if (key == "End" || key == "PgDn") {
            selected = count - 1;
        } else if (key == "Enter") {
            execute(items[static_cast<size_t>(selected)].command);
            return;
        } else if (event.kind == Event::Kind::mouse) {
            const Mouse& mouse = event.mouse;
            const bool pressed = mouse.action == Mouse::Action::press && mouse.button == 1;
            const bool released = mouse.action == Mouse::Action::release;
            if (!pressed && !released) {
                continue;
            }
            if (mouse.row == 0) {
                for (const Zone& z : menu_zones_) {
                    if (pressed && z.begin <= mouse.col && mouse.col < z.end) {
                        if (z.index == menu_index) {
                            return;
                        }
                        menu_index = z.index;
                        selected = 0;
                        break;
                    }
                }
                continue;
            }
            const Ui::Box inside{box.row + 1, box.col, visible, width};
            if (!inside.contains(mouse.row, mouse.col)) {
                if (pressed) {
                    return;
                }
                continue;
            }
            const int i = mouse.row - inside.row + top;
            if (!is_line(i)) {
                if (released) {
                    execute(items[static_cast<size_t>(i)].command);
                    return;
                }
                selected = i;
            }
        } else if (const Text name = unicode::from_utf8(key); name.size() == 3 && name.starts_with(U"M-")) {
            if (const int other = menu_for_letter(name[2]); other >= 0) {
                menu_index = static_cast<size_t>(other);
                selected = 0;
            }
        } else if (event.character != 0) {
            for (const MenuItem& item : items) {
                if (!item.is_line() && is_hot_key(event.character, HotLabel(item.label).letter())) {
                    execute(item.command);
                    return;
                }
            }
        }
    }
}

}  // namespace ded
