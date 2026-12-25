#include "editor.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <utility>

#include "clipboard.h"
#include "console.h"
#include "i18n.h"
#include "journal.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;

constexpr Index kFarRight = Index{1} << 40U;

struct Binding {
    const char* key;
    const char* command;
};
constexpr Binding kBindings[] = {
    {"F1", "help"},
    {"F2", "save"},
    {"C-s", "save"},
    {"S-F2", "save_as"},
    {"F3", "open"},
    {"C-o", "open"},
    {"F4", "draw_mode"},
    {"F5", "insert_datetime"},
    {"S-F5", "go_back"},
    {"C-g", "goto"},
    {"F6", "next_doc"},
    {"S-F6", "prev_doc"},
    {"F7", "find"},
    {"C-f", "find"},
    {"S-F7", "find_next"},
    {"C-l", "find_next"},
    {"M-F7", "find_prev"},
    {"C-r", "replace"},
    {"F8", "delete_line"},
    {"C-k", "delete_line"},
    {"F9", "format_para"},
    {"S-F9", "format_para_justify"},
    {"F10", "menu"},
    {"M-x", "quit"},
    {"C-q", "quit"},
    {"S-F10", "quit"},
    {"F12", "other_pane"},
    {"C-z", "undo"},
    {"C-y", "redo"},
    {"C-c", "copy"},
    {"C-Ins", "copy"},
    {"C-x", "cut"},
    {"S-Del", "cut"},
    {"C-v", "paste"},
    {"S-Ins", "paste"},
    {"C-a", "select_all"},
    {"C-d", "duplicate"},
    {"M-Up", "line_up"},
    {"M-Down", "line_down"},
    {"C-n", "new"},
    {"C-w", "close"},
    {"Ins", "toggle_overwrite"},
    {"C-]", "match_bracket"},
    {"C-\\", "split"},
    {"M-u", "upper"},
    {"M-l", "lower"},
    {"M-c", "toggle_column"},
    {"C-F2", "toggle_bookmark"},
    {"M-PgDn", "next_bookmark"},
    {"M-PgUp", "prev_bookmark"},
    {"M-m", "macro_record"},
    {"M-p", "macro_play"},
    {"C-F7", "spell_check"},
    {"C-p", "print"},
    {"M-z", "toggle_word_wrap"},
    {"C-t", "symbols"},
    {"C-b", "draw_box"},
    {"C-Del", "delete_word_right"},
    {"M-Del", "delete_word_right"},
    {"M-Backspace", "delete_word_left"},
    {"C-Backspace", "delete_word_left"},
    {"C-h", "delete_word_left"},
    {"Backspace", "backspace"},
    {"Del", "delete"},
    {"Tab", "tab"},
    {"S-Tab", "unindent"},
    {"Enter", "newline"},
    {"C-e", "delete_eol"},
    {"M-Ins", "paste_ring"},
    {"C-S-v", "paste_ring"},
    {"M-/", "complete_word"},
    {"C-Space", "complete_word"},
    {"M-=", "calc"},
    {"C-F9", "calc"},
    {"C-F8", "toggle_ws"},
    {"S-F3", "read_book"},
    {"M-Right", "complete_word"},
    {"C-F3", "hex_view"},
    {"C-u", "filter"},
    {"S-F8", "trash"},
    {"M--", "toggle_fold"},
    {"M-_", "fold_all"},
};

// These commands move lines past each other or join them, so nothing may be hidden in between
const std::set<std::string> kNeedAllLines{"line_up",     "line_down",           "sort",        "sort_rev",
                                          "format_para", "format_para_justify", "format_all",  "draw_box",
                                          "draw_box2",   "draw_mode",           "toggle_fold", "fold_all"};

const std::set<std::string> kMoves{"Left", "Right", "Up", "Down", "Home", "End", "PgUp", "PgDn"};

struct Mods {
    bool ctrl = false, alt = false, shift = false;
    std::string base;
};

Mods split_mods(std::string key) {
    Mods mods;
    while (key.size() > 2 && key[1] == '-' &&
           std::string_view("CMS").find(key[0]) != std::string_view::npos) {
        mods.ctrl = mods.ctrl || key[0] == 'C';
        mods.alt = mods.alt || key[0] == 'M';
        mods.shift = mods.shift || key[0] == 'S';
        key.erase(0, 2);
    }
    mods.base = std::move(key);
    return mods;
}

std::string error_text(const std::exception& error) {
    const auto* system = dynamic_cast<const std::system_error*>(&error);
    return system != nullptr ? system->code().message() : error.what();
}

}  // namespace

const std::map<std::string, Editor::Command>& Editor::commands() {
    static const std::map<std::string, Command> all{
#define DED_COMMAND(name) {#name, &Editor::cmd_##name},
#include "commands.inc"
#undef DED_COMMAND
    };
    return all;
}

int run_editor(const EditorOptions& options) {
    std::string words;
    int status = 0;
    {
        const std::unique_ptr<Terminal> terminal = Terminal::open();
        Editor editor(options, *terminal);
        try {
            editor.run();
        } catch (const Stopped&) {
            const int signal = terminal->stop_signal();
            status = signal != 0 ? 128 + signal : 1;
        } catch (const std::exception& error) {
            editor.on_stop();
            words = std::string("ded: ") + error_text(error) + "\n";
            status = 1;
        }
        editor.finish();
        words += editor.last_words();
    }
    if (!words.empty()) {
        console::print_error(words.substr(0, words.find_last_not_of('\n') + 1));
    }
    return status;
}

Editor::Editor(const EditorOptions& options, Terminal& terminal)
    : options_(options),
      terminal_(terminal),
      keyboard_(terminal),
      ui_(*this, terminal, keyboard_),
      config_(Config::load()),
      state_(State::load()),
      settings_(std::make_shared<EditSettings>()) {
    set_language(config_.language);
    autocorrect_.language = config_.language;
    autocorrect_.load();
    if (config_.spell_check) {
        speller();  // the dictionaries are loaded in the background
    }
    keyboard_.on_event = [this](const Event& event) {
        if (recording_ && !typing_password_) {
            recording_->push_back(event);
        }
    };
    set_features();
    apply_edit_settings();
    load_key_bindings();
    build_menus();
    apply_theme();
}

void Editor::run() {
    apply_mouse();
    open_initial();
    loop();
}

void Editor::finish() {
    copies_.close();
    state_.save();
    terminal_.write(cursor_sequence(terminal_.kind(), CursorShape::terminal));
    terminal_.write(mouse_sequence(false));
}

void Editor::on_stop() {
    int kept = 0;
    Text elsewhere;
    Text lost;
    for (const TextPtr& text : texts_) {
        try {
            if (!text->is_unsaved()) {
                continue;
            }
            write_copy(*text);
            ++kept;
            continue;
        } catch (const std::exception&) {  // NOLINT: another place is tried below
        }
        // The state folder is of no use, look for another place
        if (const path file = rescue(*text); !file.empty()) {
            elsewhere += U"\n  " + paths::to_text(file);
        } else {
            lost += (lost.empty() ? U"" : U", ") + text->name();
        }
    }
    Text words;
    if (kept > 0) {
        words += say("ded has stopped. Unsaved text is kept, start ded again to restore it.") + U"\n";
    }
    if (!elsewhere.empty()) {
        words += say("ded: crashed. Unsaved texts were written to:\n  ");
        words.resize(words.find_last_not_of(U" \n") + 1);
        words += elsewhere + U"\n";
    }
    if (!lost.empty()) {
        words += say("ded could not write the unsaved text anywhere: %s", lost) + U"\n";
    }
    last_words_ = unicode::to_utf8(words);
    try {
        for (const TextPtr& text : texts_) {
            remember(*text);
        }
        state_.save();
    } catch (const std::exception&) {  // NOLINT: the texts are safe, that is what matters
    }
}

// ------------------------------------------------------------ texts and windows
Text OpenText::name() const {
    return doc.buffer.path.empty() ? say("Untitled") : paths::base_name(doc.buffer.path);
}

bool OpenText::is_empty_new() const {
    const Buffer& buffer = doc.buffer;
    return buffer.path.empty() && !buffer.modified() && buffer.size() == 1 && buffer.line(0).empty();
}

bool OpenText::is_unsaved() const {
    const Buffer& buffer = doc.buffer;
    if (buffer.modified()) {
        return true;
    }
    return buffer.stamp && !files::stamp(buffer.path) && !(buffer.size() == 1 && buffer.line(0).empty());
}

size_t Editor::index_of(const TextPtr& text) const {
    const auto it = std::find(texts_.begin(), texts_.end(), text);
    return it == texts_.end() ? 0 : static_cast<size_t>(it - texts_.begin());
}

bool Editor::is_open(const TextPtr& text) const {
    return std::find(texts_.begin(), texts_.end(), text) != texts_.end();
}

TextPtr Editor::make_text() const {
    return std::make_shared<OpenText>(settings_);
}

void Editor::add_text(const TextPtr& text) {
    if (!panes_.empty() && current().is_empty_new()) {  // it takes the place of an empty new text
        const TextPtr old = this->text();
        texts_[index_of(old)] = text;
        for (Pane& pane : panes_) {
            if (pane.text == old) {
                pane.text = text;
                pane.top = text->top;
                pane.left = 0;
            }
        }
        follow_ = true;
        return;
    }
    texts_.push_back(text);
    show_text(text);
}

void Editor::show_text(const TextPtr& text) {
    if (panes_.empty()) {
        panes_.emplace_back();
    } else {
        current().top = pane().top;
        current().left = pane().left;
    }
    Pane& p = pane();
    p.text = text;
    p.top = text->top;
    p.left = text->left;
    p.top_part = 0;
    follow_ = true;
}

Editor::path Editor::folder_of_text() {
    const path& file = doc().buffer.path;
    return file.empty() ? paths::current_folder() : paths::absolute(file).parent_path();
}

// ------------------------------------------------------------ messages
void Editor::message(const Text& text, bool error) {
    message_ = Message{text, error, Clock::now()};
}

void Editor::busy(const Text& text) {
    message(text);
    draw();
    ui_.show();
}

// ------------------------------------------------------------ the main loop
void Editor::loop() {
    while (running_) {
        draw_and_show();
        auto event = ui_.read(milliseconds(1000));
        if (!event) {
            try {
                on_idle();
            } catch (const std::exception& error) {
                message(say("Error: %s", error_text(error)), true);
            }
            continue;
        }
        dispatch(*event);
        if (keyboard_.playing() && keyboard_.interrupted()) {
            stop_macro(say("Macro stopped"));
        }
        // Keys that wait already are handled without drawing: fast when a key is held down
        for (int i = 0; i < 200 && running_; ++i) {
            event = ui_.read(milliseconds(0));
            if (!event) {
                break;
            }
            dispatch(*event);
        }
        autosave(true);
    }
}

void Editor::on_idle() {
    check_other_programs();
    autosave();
}

void Editor::dispatch(const Event& event) {
    if (recording_) {
        recorded_before_ = recording_->empty() ? 0 : recording_->size() - 1;
        recorded_secret_ = recorded_secret_ || doc().buffer.lock != nullptr;
    }
    previous_command_ = std::exchange(last_command_, {});
    const bool by_itself = event.kind == Event::Kind::resize ||
                           (event.kind == Event::Kind::mouse && event.mouse.action == Mouse::Action::release);
    if (message_ && !by_itself && Clock::now() - message_->time > milliseconds(300)) {
        message_.reset();
    }
    try {
        if (event.kind == Event::Kind::mouse && !drawn_) {
            draw_and_show();  // the click was made on what the screen should show by now
        }
        drawn_ = false;
        handle(event);
        doc().reveal();
    } catch (const std::exception& error) {  // the editor goes on when a command has failed
        message(say("Error: %s", error_text(error)), true);
    }
}

void Editor::execute(const std::string& command) {
    const auto found = commands().find(command);
    if (found == commands().end()) {
        message(say("Unknown command: %s", command), true);
        return;
    }
    last_command_ = command;
    if (kNeedAllLines.contains(command) && doc().buffer.filter) {
        message(say("Some lines are hidden. Show all lines first (Esc)"), true);
        return;
    }
    (this->*found->second)();
}

void Editor::handle(const Event& event) {
    if (event.kind == Event::Kind::paste) {
        follow_ = true;
        doc().insert_text(event.text, EditKind::paste);
        return;
    }
    if (event.kind == Event::Kind::mouse) {
        handle_mouse(event.mouse);
        return;
    }
    if (event.kind != Event::Kind::key) {
        return;
    }
    follow_ = true;
    const std::string& key = event.key;
    if (drawing_ && handle_drawing(key)) {
        return;
    }
    const auto bound = bindings_.find(key);
    const Mods mods = split_mods(key);
    if (kMoves.contains(mods.base) && bound == bindings_.end()) {
        move(mods.base, mods.ctrl, mods.alt, mods.shift);
        return;
    }
    if (bound != bindings_.end() && is_available(bound->second)) {
        execute(bound->second);
        return;
    }
    if (const Text name = unicode::from_utf8(key); name.size() == 3 && name.starts_with(U"M-")) {
        const char32_t letter = name[2];
        if (const int menu = menu_for_letter(letter); menu >= 0) {
            run_menu(menu);
            return;
        }
        if (letter == U'0') {
            execute("window_list");
            return;
        }
        if (letter >= U'1' && letter <= U'9') {
            if (const size_t index = letter - U'1'; index < texts_.size()) {
                show_text(texts_[index]);
            }
            return;
        }
    }
    if (event.character != 0) {
        if (drawing_) {
            const bool before = std::exchange(doc().overwrite, true);
            doc().type(event.character);
            doc().overwrite = before;
        } else {
            type(event.character);
        }
        return;
    }
    if (key == "Enter") {
        doc().newline();
    } else if (key == "Esc") {
        if (drawing_) {
            drawing_ = false;
        } else if (doc().buffer.filter && !doc().has_selection()) {
            filter_off();
        } else {
            doc().clear_selection();
        }
    } else {
        message(say("Key %s is not assigned", key));
    }
}

void Editor::move_by_screen_rows(Index rows) {
    Document& d = doc();
    const Pane& p = pane();
    const int tab = settings_->tab_width;
    const auto part_of = [](const std::vector<Index>& starts, Index col) {
        return std::max<Index>(0, std::upper_bound(starts.begin(), starts.end(), col) - starts.begin() - 1);
    };
    Index column = 0;
    if (goal_ && goal_->text == &current() && goal_->cursor == d.cursor()) {
        column = goal_->column;
    } else {
        const auto starts = wrap_points(p, d.cursor().row);
        const auto part = static_cast<size_t>(part_of(starts, d.cursor().col));
        column = d.cursor_x() - textutil::col_to_x(*d.buffer.shared_line(d.cursor().row), starts[part], tab);
    }
    const int step = rows > 0 ? 1 : -1;
    for (Index i = 0; i < std::abs(rows); ++i) {
        const auto [row, col] = d.cursor();
        std::vector<Index> starts = wrap_points(p, row);
        Index to_row = row;
        Index part = part_of(starts, col) + step;
        if (part < 0 || part >= std::ssize(starts)) {
            to_row = step < 0 ? d.previous_row(row) : d.next_row(row);
            if (to_row < 0) {
                d.set_cursor({row, step < 0 ? 0 : d.buffer.length(d.cursor().row)});
                break;
            }
            starts = wrap_points(p, to_row);
            part = step < 0 ? std::ssize(starts) - 1 : 0;
        }
        const auto unpacked = d.buffer.shared_line(to_row);
        const Text& line = *unpacked;
        const bool last = part + 1 == std::ssize(starts);
        const Index begin = starts[static_cast<size_t>(part)];
        const Index end = last ? std::ssize(line) : starts[static_cast<size_t>(part) + 1];
        Index to = textutil::x_to_col(line, textutil::col_to_x(line, begin, tab) + column, tab);
        if (!last) {
            to = std::min(to, end > begin ? end - 1 : end);
        }
        d.set_cursor({to_row, std::max(begin, std::min(to, end))});
    }
    goal_ = Goal{&current(), d.cursor(), column};
}

void Editor::move(const std::string& base, bool ctrl, bool alt, bool shift) {
    Document& d = doc();
    if (base != "Up" && base != "Down" && base != "PgUp" && base != "PgDn") {
        goal_.reset();
    }
    if (shift) {
        d.start_selection(alt);
    } else if (d.has_selection() && !d.is_column_selection() && !ctrl &&
               (base == "Left" || base == "Right")) {
        // Without Shift an arrow goes to its own side of the selection
        const auto [from, to] = d.selection_range();
        d.clear_selection();
        d.set_cursor(base == "Left" ? from : to);
        return;
    } else {
        d.clear_selection();
    }
    const Index page = std::max(1, pane().height - 1);
    if (shift && alt && !ctrl) {  // in a column block the cursor may go past the end of the line
        if (base == "Left" || base == "Right") {
            d.move_virtually(base == "Left" ? -1 : 1);
            return;
        }
        if (base == "Home" || base == "End") {
            d.set_virtual_x(base == "Home" ? 0
                                           : textutil::display_width(*d.buffer.shared_line(d.cursor().row),
                                                                     settings_->tab_width));
            return;
        }
    }
    const std::string name = (ctrl ? "C-" : "") + base;
    if (name == "Left") {
        d.move_left();
    } else if (name == "Right") {
        d.move_right();
    } else if (name == "Up" || name == "Down" || name == "PgUp" || name == "PgDn") {
        const int direction = name == "Up" || name == "PgUp" ? -1 : 1;
        const Index rows = direction * (base.starts_with("Pg") ? page : 1);
        if (config_.word_wrap && !alt) {
            move_by_screen_rows(rows);
            return;
        }
        if (base.starts_with("Pg")) {
            pane().top = d.step_rows(pane().top, rows);
        }
        d.move_vertically(rows);
    } else if (name == "Home") {
        d.move_home();
    } else if (name == "End") {
        d.move_end();
    } else if (name == "C-Left") {
        d.move_word_left();
    } else if (name == "C-Right") {
        d.move_word_right();
    } else if (name == "C-Home" || name == "C-PgUp") {
        d.move_to_start();
    } else if (name == "C-End" || name == "C-PgDn") {
        d.move_to_end();
    } else if (name == "C-Up") {
        d.move_paragraph(-1);
    } else if (name == "C-Down") {
        d.move_paragraph(1);
    }
}

bool Editor::handle_drawing(const std::string& key) {
    static const std::map<std::string, boxdraw::Direction> kDirections{{"Up", boxdraw::Direction::up},
                                                                       {"Down", boxdraw::Direction::down},
                                                                       {"Left", boxdraw::Direction::left},
                                                                       {"Right", boxdraw::Direction::right}};
    constexpr int kStyles[] = {1, 2, 0};
    if (const auto it = kDirections.find(key); it != kDirections.end()) {
        doc().draw(it->second, kStyles[pen_]);
        return true;
    }
    if (key.starts_with("S-")) {
        if (const auto it = kDirections.find(key.substr(2)); it != kDirections.end()) {
            doc().draw(it->second, std::nullopt);
            return true;
        }
    }
    if (key == "Tab" || key == "S-Tab") {
        pen_ = (pen_ + (key == "Tab" ? 1 : 2)) % 3;
        return true;
    }
    if (key == "F4" || key == "Esc") {
        drawing_ = false;
        return true;
    }
    return false;
}

// ------------------------------------------------------------ the mouse
Editor::Pane* Editor::pane_at(int row) {
    for (Pane& p : panes_) {
        if (p.row <= row && row < p.row + p.height) {
            return &p;
        }
    }
    return nullptr;
}

void Editor::handle_mouse(const Mouse& mouse) {
    using Action = Mouse::Action;
    if (mouse.action == Action::wheel_up || mouse.action == Action::wheel_down) {
        Pane* under = pane_at(mouse.row);
        Pane& p = under != nullptr ? *under : pane();
        scroll(p, mouse.action == Action::wheel_up ? -3 : 3);
        if (&p == &pane()) {
            follow_ = false;
        }
        return;
    }
    const bool pressed = mouse.action == Action::press && mouse.button == 1;
    const auto zone_at = [&](const std::vector<Zone>& zones) {
        return std::find_if(zones.begin(), zones.end(), [&](const Zone& zone) {
            return zone.begin <= mouse.col && mouse.col < zone.end;
        });
    };
    if (pressed && mouse.row == 0) {
        if (const auto it = zone_at(menu_zones_); it != menu_zones_.end()) {
            run_menu(static_cast<int>(it->index));
        }
        return;
    }
    if (pressed && tabs_row_ == mouse.row) {
        if (const auto it = zone_at(tab_zones_); it != tab_zones_.end()) {
            show_text(texts_[it->index]);
        }
        return;
    }
    if (pressed && keys_row_ == mouse.row) {
        if (const auto it = zone_at(key_zones_); it != key_zones_.end()) {
            static constexpr const char* kCommands[] = {
                "help",     "save", "open",        "draw_mode",   "insert_datetime",
                "next_doc", "find", "delete_line", "format_para", "menu"};
            execute(kCommands[it->index]);
        }
        return;
    }
    Pane* under = pane_at(mouse.row);
    if (dragging_ && !pressed && under != &pane()) {
        // The mouse left the text with the button down: select on and scroll
        if (mouse.action == Action::release) {
            dragging_ = false;
        } else if (mouse.action == Action::drag) {
            drag_outside(mouse.row < pane().row ? -1 : 1);
        }
        return;
    }
    if (under == nullptr) {
        return;
    }
    if (pressed) {
        active_ = static_cast<size_t>(under - panes_.data());
    }
    Document& d = doc();
    const Pane& p = pane();
    if (p.rows.empty()) {
        return;
    }
    const Index row = mouse.row - p.row;
    const bool below = row >= std::ssize(p.rows);
    const Pane::Row& place = below || row < 0 ? p.rows.back() : p.rows[static_cast<size_t>(row)];
    if (pressed && mouse.col < p.text_col && !below && place.begin == 0 && d.unfold(place.line)) {
        return;  // a click on "►" beside the line opens the section
    }
    const Text& line = d.buffer.line(place.line);
    const Index x = below ? kFarRight : std::max<Index>(0, place.left + mouse.col - p.text_col);
    Index col = std::clamp(textutil::x_to_col(line, x, settings_->tab_width), place.begin, place.end);
    if (config_.word_wrap && col == place.end && place.end < std::ssize(line) && place.end > place.begin) {
        --col;
    }
    const Position at{place.line, col};
    follow_ = true;
    if (pressed) {
        const auto now = Clock::now();
        if (now - last_click_.time < milliseconds(400) && last_click_.at == at) {
            d.set_cursor(at);
            d.select_word();
            last_click_ = {};
            dragging_ = false;
            return;
        }
        last_click_ = {now, at};
        if (mouse.shift) {
            d.start_selection();
            d.set_cursor(at);
        } else {
            d.clear_selection();
            d.select(at, at);
        }
        dragging_ = true;
    } else if (mouse.action == Action::drag && dragging_) {
        if (!d.anchor()) {
            d.start_selection();
        }
        d.set_cursor(at);
    } else if (mouse.action == Action::release) {
        if (dragging_) {
            d.set_cursor(at);
        }
        dragging_ = false;
        if (d.anchor() == d.cursor()) {
            d.clear_selection();
        }
    }
}

void Editor::drag_outside(int direction) {
    Document& d = doc();
    if (!pane().rows.empty()) {
        const Pane::Row& edge = direction < 0 ? pane().rows.front() : pane().rows.back();
        d.set_cursor({edge.line, direction < 0 ? edge.begin : edge.end});
    }
    scroll(pane(), direction);
    if (config_.word_wrap) {
        move_by_screen_rows(direction);
    } else {
        d.move_vertically(direction);
    }
    follow_ = true;
}

void Editor::load_key_bindings() {
    bindings_.clear();
    for (const Binding& binding : kBindings) {
        bindings_[binding.key] = binding.command;
    }
    for (const auto& [key, command] : config::load_keys()) {
        if (commands().contains(command)) {
            bindings_[key] = command;
        }
    }
}

}  // namespace ded
