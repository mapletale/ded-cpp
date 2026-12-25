#include "ui.h"

#include <algorithm>
#include <array>

#include "i18n.h"
#include "layout.h"
#include "unicode.h"

namespace ded {
namespace {

using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;

int columns(TextView text) {
    return static_cast<int>(textutil::display_width(text));
}

// Latin keys for buttons (y = yes, n = no ...) in any language of the interface
struct Alias {
    TextView word;
    char32_t key;
};
constexpr Alias kAliases[] = {
    {U"да", U'y'},        {U"нет", U'n'},      {U"отмена", U'c'},    {U"все", U'a'},
    {U"стоп", U'q'},      {U"заменить", U'r'}, {U"дописать", U'a'},  {U"подтверждать", U'p'},
    {U"по", U'l'},        {U"oui", U'y'},      {U"non", U'n'},       {U"annuler", U'c'},
    {U"tout", U'a'},      {U"arrêt", U'q'},    {U"remplacer", U'r'}, {U"ajouter", U'a'},
    {U"confirmer", U'p'},
};

bool is_alias(char32_t key, const Text& label) {
    const Text word = unicode::lower(textutil::strip(TextView(label).substr(0, label.find(U','))));
    const TextView first = TextView(word).substr(0, word.find(U' '));
    return std::any_of(std::begin(kAliases), std::end(kAliases),
                       [&](const Alias& alias) { return alias.word == first && alias.key == key; });
}

bool is_left_press(const Event& event) {
    return event.kind == Event::Kind::mouse && event.mouse.action == Mouse::Action::press &&
           event.mouse.button == 1;
}

}  // namespace

HotLabel::HotLabel(TextView label) : text(label) {
    if (const size_t at = text.find(U'&'); at != Text::npos) {
        text.erase(at, 1);
        hot = at < text.size() ? static_cast<Index>(at) : -1;
    }
}

bool is_hot_key(char32_t key, char32_t letter) {
    if (key == 0 || letter == 0) {
        return false;
    }
    const char32_t a = unicode::to_lower(key);
    const char32_t b = unicode::to_lower(letter);
    return a == b || layout::to_latin(a) == layout::to_latin(b) || layout::to_cyrillic(a) == b;
}

Text clip_start(TextView text, Index width) {
    if (textutil::display_width(text) <= width) {
        return Text(text);
    }
    size_t start = text.size();
    for (Index used = 3; start > 0; --start) {
        used += unicode::width(text[start - 1]);
        if (used > width) {
            break;
        }
    }
    return U"..." + Text(text.substr(start));
}

Text clip_end(TextView text, Index width) {
    size_t end = 0;
    for (Index used = 0; end < text.size(); ++end) {
        used += unicode::width(text[end]);
        if (used > width) {
            break;
        }
    }
    return Text(text.substr(0, end));
}

std::vector<Text> wrap_text(TextView text, Index width) {
    std::vector<Text> lines;
    for (const Text& paragraph : textutil::split_lines(text)) {
        Text line;
        size_t at = 0;
        bool empty = true;
        while (at <= paragraph.size()) {
            const size_t end = std::min(paragraph.find(U' ', at), paragraph.size());
            const TextView word = TextView(paragraph).substr(at, end - at);
            if (!line.empty() && columns(line) + 1 + columns(word) > width) {
                lines.push_back(std::move(line));
                line = word;
                empty = false;
            } else if (line.empty()) {
                line = word;
            } else {
                line += U' ';
                line += word;
            }
            at = end + 1;
        }
        if (!line.empty() || empty) {
            lines.push_back(std::move(line));
        }
    }
    return lines;
}

Field& field(std::vector<Field>& fields, std::string_view name) {
    return *std::find_if(fields.begin(), fields.end(), [&](const Field& f) { return f.name == name; });
}

const Field& field(const std::vector<Field>& fields, std::string_view name) {
    return *std::find_if(fields.begin(), fields.end(), [&](const Field& f) { return f.name == name; });
}

Ui::Ui(Owner& owner, Terminal& terminal, Keyboard& keyboard)
    : owner_(owner), terminal_(terminal), keyboard_(keyboard), screen_(terminal.size()) {}

// ------------------------------------------------------------ drawing
int Ui::put_label(int row, int col, const HotLabel& label, const Style& style, const Style& hot, int width) {
    const int used = screen_.put(row, col, label.text, style, width);
    if (label.hot >= 0) {
        const TextView text = label.text;
        const auto at = static_cast<size_t>(label.hot);
        const int x = columns(text.substr(0, at));
        if (x < width) {
            screen_.put(row, col + x, text.substr(at, 1), hot);
        }
    }
    return used;
}

Ui::Box Ui::centered(int height, int width) const {
    const auto [rows, cols] = screen_.size();
    width = std::min(width, cols - 2);
    height = std::min(height, rows - 2);
    return {std::max(0, (rows - height) / 2), std::max(0, (cols - width) / 2), height, width};
}

void Ui::draw_frame(const Box& box, TextView title, const FrameLook& look) {
    const Palette::Border& line = palette_.border();
    const Style& border = style(look.border);
    for (int row = box.row + 1; row <= box.row + box.height; ++row) {
        screen_.restyle(row, box.col + box.width, 2, style(Role::shadow));
    }
    screen_.restyle(box.row + box.height, box.col + 2, box.width, style(Role::shadow));

    const Text edge(static_cast<size_t>(std::max(box.width - 2, 0)), line.horizontal);
    screen_.put(box.row, box.col, line.top_left + edge + line.top_right, border);
    for (int row = box.row + 1; row < box.row + box.height - 1; ++row) {
        screen_.put(row, box.col, Text(1, line.vertical), border);
        screen_.fill(row, box.col + 1, box.width - 2, style(look.text));
        screen_.put(row, box.col + box.width - 1, Text(1, line.vertical), border);
    }
    screen_.put(box.row + box.height - 1, box.col, line.bottom_left + edge + line.bottom_right, border);
    if (!title.empty()) {
        const Text text = clip_end(U" " + Text(title) + U" ", box.width - 4);
        screen_.put(box.row, box.col + (box.width - columns(text)) / 2, text, style(look.title));
    }
}

void Ui::draw_separator(int row, const Box& box, Role role) {
    const Palette::Border& line = palette_.border();
    screen_.put(row, box.col,
                line.tee_left + Text(static_cast<size_t>(std::max(box.width - 2, 0)), U'─') + line.tee_right,
                style(role));
}

void Ui::draw_scrollbar(int row, int col, int height, Index top, Index total) {
    if (total <= height || height < 2) {
        return;
    }
    const Index thumb = std::max<Index>(1, Index{height} * height / total);
    const Index at = (height - thumb) * top / std::max<Index>(1, total - height);
    for (int i = 0; i < height; ++i) {
        screen_.put(row + i, col, at <= i && i < at + thumb ? U"█" : U"░", style(Role::dialog_border));
    }
}

void Ui::show(std::optional<Screen::Place> cursor) {
    screen_.set_cursor(cursor);
    if (const Bytes changes = screen_.update(); !changes.empty()) {
        terminal_.write(changes);
    }
}

void Ui::draw_background() {
    if (background_) {
        background_();
    } else {
        owner_.draw_background();
    }
}

// ------------------------------------------------------------ keys
void Ui::take_size() {
    if (const ScreenSize size = terminal_.size(); size != screen_.size()) {
        screen_.resize(size);
    } else {
        screen_.invalidate();
    }
}

std::optional<Event> Ui::read(milliseconds timeout) {
    std::optional<Event> event = keyboard_.read(timeout);
    if (event && event->kind == Event::Kind::stop) {
        owner_.on_stop();
        throw Stopped();
    }
    if (event && event->kind == Event::Kind::resize) {
        take_size();
    }
    return event;
}

Event Ui::read() {
    while (true) {
        if (auto event = read(milliseconds(1000))) {
            return *event;
        }
        owner_.on_idle_in_dialog();
    }
}

void Ui::wait_for_silence() {
    // Drop what was typed for the text: a letter must not answer a question that has just appeared
    const auto end = Clock::now() + std::chrono::seconds(5);
    while (Clock::now() < end && read(milliseconds(250))) {
    }
}

bool Ui::is_double_click(int row, int col) {
    const auto now = Clock::now();
    const bool twice = now - last_click_.time < milliseconds(500) && last_click_.row == row &&
                       (col < 0 || last_click_.col == col);
    last_click_ = twice ? Click() : Click{now, row, col};
    return twice;
}

// ------------------------------------------------------------ dialogs
void Ui::message(const Text& title, const Text& text, bool error) {
    const std::vector<Text> lines = wrap_text(text, 60);
    int width = std::max(columns(title) + 4, 20);
    for (const Text& line : lines) {
        width = std::max(width, columns(line));
    }
    const FrameLook look = error ? FrameLook{Role::error, Role::error, Role::error} : FrameLook{};
    while (true) {
        draw_background();
        const Box box = centered(static_cast<int>(lines.size()) + 4, width + 6);
        draw_frame(box, title, look);
        for (int i = 0; i < std::min(static_cast<int>(lines.size()), box.height - 4); ++i) {
            screen_.put(box.row + 1 + i, box.col + 3, lines[static_cast<size_t>(i)], style(look.text),
                        box.width - 6);
        }
        const Text button = U"[ OK ]";
        screen_.put(box.row + box.height - 2, box.col + (box.width - static_cast<int>(button.size())) / 2,
                    button, style(Role::button_sel));
        show();
        const Event event = read();
        if (event.key == "Enter" || event.key == "Esc" || event.key == " " || is_left_press(event)) {
            return;
        }
    }
}

int Ui::ask(const Question& question) {
    std::vector<HotLabel> buttons;
    for (const Text& label :
         question.buttons.empty() ? std::vector{say("&Yes"), say("&No")} : question.buttons) {
        buttons.emplace_back(label);
    }
    const int count = static_cast<int>(buttons.size());
    int chosen = question.chosen;
    bool sudden = question.sudden;
    while (true) {
        const auto [rows, cols] = screen_.size();
        // On a narrow screen the text wraps narrower and the buttons get more compact
        const std::vector<Text> lines = wrap_text(question.text, std::max(10, std::min(60, cols - 8)));
        const int text_rows = static_cast<int>(lines.size());
        std::vector<Text> labels(buttons.size());
        int gap = 2;
        int offset = 2;  // of the text in a button
        int width = 0;
        bool stacked = false;
        bool letters = false;
        const auto lay_out = [&](TextView open, TextView close, bool only_letters) {
            letters = only_letters;
            gap = offset = static_cast<int>(open.size());
            width = gap * (count - 1);
            int widest = 0;
            for (size_t i = 0; i < labels.size(); ++i) {
                const HotLabel& button = buttons[i];
                const Text text = !only_letters     ? button.text
                                  : button.hot >= 0 ? Text(1, button.letter())
                                                    : button.text.substr(0, 1);
                labels[i] = Text(open) + text + Text(close);
                width += columns(labels[i]);
                widest = std::max(widest, columns(labels[i]));
            }
            return widest;
        };
        int widest = lay_out(U"[ ", U" ]", false);
        if (width > cols - 4) {
            lay_out(U"[", U"]", false);
        }
        if (width > cols - 4) {
            widest = lay_out(U"[ ", U" ]", false);
            stacked = widest <= cols - 4 && text_rows + count + 3 <= rows;
            if (stacked) {
                width = widest;
            } else {
                lay_out(U"[", U"]", true);
            }
        }
        const int extra = stacked ? count - 1 : 0;  // more rows of buttons
        int box_width = std::max({columns(question.title) + 4, width});
        for (const Text& line : lines) {
            box_width = std::max(box_width, columns(line));
        }
        draw_background();
        const int height = text_rows + 4 + extra;
        const Box box = centered(height, box_width + 6);
        // No empty line when space is tight
        const int shown = box.height >= height ? box.height - 4 - extra : std::max(0, box.height - 3 - extra);
        draw_frame(box, question.title);
        for (int i = 0; i < std::min(shown, text_rows); ++i) {
            screen_.put(box.row + 1 + i, box.col + 3, lines[static_cast<size_t>(i)], style(Role::dialog),
                        box.width - 6);
        }
        std::vector<Box> places;
        int col = box.col + (box.width - width) / 2;
        for (int i = 0; i < count; ++i) {
            const auto n = static_cast<size_t>(i);
            const Style look = style(i == chosen ? Role::button_sel : Role::button);
            const int row = box.row + box.height - 2 - extra + (stacked ? i : 0);
            screen_.put(row, col, labels[n], look);
            if (const HotLabel& button = buttons[n]; button.hot >= 0) {
                const int x =
                    letters ? 0 : columns(TextView(button.text).substr(0, static_cast<size_t>(button.hot)));
                Style hot = i == chosen ? look : style(Role::dialog_hot);
                hot.underline = true;
                screen_.put(row, col + offset + x, Text(1, button.letter()), hot);
            }
            places.push_back({row, col, 1, columns(labels[n])});
            col += stacked ? 0 : columns(labels[n]) + gap;
        }
        show();
        if (sudden) {
            sudden = false;
            wait_for_silence();
            continue;  // the window may have been resized meanwhile
        }
        const Event event = read();
        const std::string& key = event.key;
        if (key == "Left" || key == "S-Tab" || key == "Up") {
            chosen = (chosen + count - 1) % count;
        } else if (key == "Right" || key == "Tab" || key == "Down") {
            chosen = (chosen + 1) % count;
        } else if (key == "Enter" || key == " ") {
            return chosen;
        } else if (key == "Esc") {
            return -1;
        } else if (is_left_press(event)) {
            for (int i = 0; i < count; ++i) {
                if (places[static_cast<size_t>(i)].contains(event.mouse.row, event.mouse.col)) {
                    return i;
                }
            }
        } else if (event.character != 0) {
            // First the letter of a button as it is, then the Latin one, then the key of the letter in
            // the other keyboard layout
            const char32_t typed = unicode::to_lower(event.character);
            const std::array<std::function<bool(const HotLabel&)>, 3> rules{
                [&](const HotLabel& button) {
                    return button.hot >= 0 && typed == unicode::to_lower(button.letter());
                },
                [&](const HotLabel& button) { return is_alias(typed, button.text); },
                [&](const HotLabel& button) { return is_hot_key(typed, button.letter()); },
            };
            for (const auto& rule : rules) {
                if (const auto it = std::find_if(buttons.begin(), buttons.end(), rule); it != buttons.end()) {
                    return static_cast<int>(it - buttons.begin());
                }
            }
        }
    }
}

std::optional<Index> Ui::choose(const List& list) {
    const auto choice = choose_or_delete(list);
    return choice ? std::optional(choice->index) : std::nullopt;
}

std::optional<Ui::Choice> Ui::choose_or_delete(const List& list) {
    const std::vector<Text>& items = list.items;
    const Index count = std::ssize(items);
    int full_width = list.width;
    if (full_width == 0) {
        full_width = std::max(24, columns(list.title) + 4);
        for (const Text& item : items) {
            full_width = std::max(full_width, columns(item));
        }
    }
    std::vector<Text> searched;  // in lower case, made when needed
    Text query;
    Text shown_query;
    std::vector<Index> found(items.size());
    for (Index i = 0; i < count; ++i) {
        found[static_cast<size_t>(i)] = i;
    }
    Index selected = std::clamp<Index>(list.selected, 0, std::max<Index>(count - 1, 0));
    Index top = 0;
    while (true) {
        if (query != shown_query) {
            shown_query = query;
            if (searched.empty()) {
                for (const Text& item : list.full.empty() ? items : list.full) {
                    searched.push_back(unicode::lower(item));
                }
            }
            const Text wanted = unicode::lower(query);
            found.clear();
            for (Index i = 0; i < count; ++i) {
                if (searched[static_cast<size_t>(i)].find(wanted) != Text::npos) {
                    found.push_back(i);
                }
            }
        }
        const Index total = std::ssize(found);
        const auto place = std::lower_bound(found.begin(), found.end(), selected);
        Index at = place != found.end() && *place == selected ? place - found.begin() : 0;
        selected = found.empty() ? -1 : found[static_cast<size_t>(at)];

        const auto [screen_rows, screen_cols] = screen_.size();
        const int extra = list.filter || !list.hint.empty() ? 1 : 0;
        const int height = std::max(
            static_cast<int>(std::min<Index>(total, screen_rows - 6 - extra)) + 2 + extra, 3 + extra);
        draw_background();
        const Box box = centered(height, std::min(full_width + 6, screen_cols - 4));
        draw_frame(box, list.title);
        const int rows = std::max(1, box.height - 2 - extra);
        top = std::clamp(top, at - rows + 1, at);
        for (Index i = top; i < std::min(top + rows, total); ++i) {
            const Style& look = style(i == at ? Role::list_sel : Role::dialog);
            const int row = box.row + 1 + static_cast<int>(i - top);
            screen_.fill(row, box.col + 1, box.width - 2, look);
            screen_.put(row, box.col + 2, items[static_cast<size_t>(found[static_cast<size_t>(i)])], look,
                        box.width - 4);
        }
        if (found.empty() && count > 0) {
            screen_.put(box.row + 1, box.col + 2, say("Nothing found, Backspace - back"), style(Role::dialog),
                        box.width - 4);
        }
        draw_scrollbar(box.row + 1, box.col + box.width - 1, rows, top, total);
        if (extra != 0) {
            const Text line = !query.empty()      ? say("Filter: ") + query
                              : list.hint.empty() ? say("Start typing to filter")
                                                  : list.hint;
            screen_.put(box.row + box.height - 2, box.col + 2, line, style(Role::dialog_hot), box.width - 4);
        }
        show();
        const Event event = read();
        const std::string& key = event.key;
        if (key == "Esc") {
            if (query.empty()) {
                return std::nullopt;
            }
            query.clear();
        } else if (key == "Backspace" && list.filter) {
            if (!query.empty()) {
                query.pop_back();
            }
        } else if (event.character != 0 && list.filter) {
            query += event.character;
        } else if (found.empty()) {
            continue;
        } else if (key == "Enter") {
            return Choice{selected, false};
        } else if (key == "Del" && list.can_delete) {
            return Choice{selected, true};
        } else if (key == "Up") {
            at = (at + total - 1) % total;
        } else if (key == "Down") {
            at = (at + 1) % total;
        } else if (key == "PgUp") {
            at = std::max<Index>(0, at - rows);
        } else if (key == "PgDn") {
            at = std::min(total - 1, at + rows);
        } else if (key == "Home" || key == "C-Home") {
            at = 0;
        } else if (key == "End" || key == "C-End") {
            at = total - 1;
        } else if (event.kind == Event::Kind::mouse) {
            const Mouse& mouse = event.mouse;
            if (mouse.action == Mouse::Action::wheel_up) {
                at = std::max<Index>(0, at - 3);
            } else if (mouse.action == Mouse::Action::wheel_down) {
                at = std::min(total - 1, at + 3);
            } else if (is_left_press(event) &&
                       Box{box.row + 1, box.col, rows, box.width}.contains(mouse.row, mouse.col)) {
                if (const Index i = top + mouse.row - box.row - 1; i < total) {
                    at = i;
                    if (is_double_click(static_cast<int>(found[static_cast<size_t>(i)]), -1)) {
                        return Choice{found[static_cast<size_t>(i)], false};
                    }
                }
            }
        } else if (event.character != 0) {
            for (Index step = 1; step <= total; ++step) {  // the next one that starts with the letter
                const Index i = (at + step) % total;
                const TextView text =
                    textutil::strip(items[static_cast<size_t>(found[static_cast<size_t>(i)])]);
                if (!text.empty() && is_hot_key(event.character, text[0])) {
                    at = i;
                    break;
                }
            }
        }
        if (!found.empty()) {
            selected = found[static_cast<size_t>(at)];
        }
    }
}

bool Ui::fill_in(const Form& form, std::vector<Field>& fields) {
    std::vector<LineEdit> edits;  // one for each field, also for those that do not need it
    for (const Field& f : fields) {
        edits.emplace_back(f.value, f.history);
    }
    const size_t count = fields.size();
    size_t focus = 0;
    while (true) {
        const auto [screen_rows, screen_cols] = screen_.size();
        int need = 4 + (form.note ? 1 : 0);
        for (size_t i = 0; i < count; ++i) {
            fields[i].value = edits[i].text();
            need += fields[i].kind == Field::Kind::edit ? 2 : 1;
        }
        std::vector<Text> lines;
        if (!form.text.empty()) {
            lines = wrap_text(form.text, std::max(10, std::min(form.width, screen_cols - 2) - 6));
            // The fields matter more on a small screen
            lines.resize(std::min(lines.size(), static_cast<size_t>(std::max(0, screen_rows - need))));
        }
        draw_background();
        const Box box = centered(need + static_cast<int>(lines.size()), form.width);
        draw_frame(box, form.title);
        const int left = box.col + 3;
        const int inside = box.width - 6;
        int row = box.row + 1;
        for (const Text& line : lines) {
            screen_.put(row++, left, line, style(Role::dialog), inside);
        }
        std::optional<Screen::Place> cursor;
        std::vector<std::pair<int, size_t>> places;  // rows of the screen and their fields
        for (size_t i = 0; i < count; ++i) {
            const Field& f = fields[i];
            const bool focused = i == focus;
            places.emplace_back(row, i);
            if (f.kind == Field::Kind::edit) {
                screen_.put(row++, left, f.label, style(Role::dialog), inside);
                places.emplace_back(row, i);
                edits[i].show_stars(!f.shown_by.empty() && !field(fields, f.shown_by).checked);
                const auto at = edits[i].draw(screen_, row, left, inside,
                                              style(focused ? Role::input_focus : Role::input), focused);
                cursor = focused ? at : cursor;
            } else {
                const Style& look = style(focused ? Role::list_sel : Role::dialog);
                screen_.put(row, left, f.checked ? U"[x] " : U"[ ] ", look);
                put_label(row, left + 4, HotLabel(f.label), look, focused ? look : style(Role::dialog_hot),
                          box.width - 10);
                cursor = focused ? Screen::Place{row, left + 1} : cursor;
            }
            ++row;
        }
        if (form.note) {
            screen_.put(row, left, form.note(fields), style(Role::dialog), inside);
        }
        screen_.put(box.row + box.height - 2, left,
                    form.hint.empty() ? say("Enter - OK   Esc - cancel   Tab - next field") : form.hint,
                    style(Role::dialog_hot), inside);
        show(cursor);
        const Event event = read();
        const std::string& key = event.key;
        Field& active = fields[focus];
        if (key == "Esc") {
            return false;
        }
        if (key == "Enter") {
            if (!active.shown_by.empty() && !active.value.empty() && focus + 1 < count &&
                !fields[focus + 1].shown_by.empty() && fields[focus + 1].value.empty()) {
                ++focus;  // the password still has to be repeated
                continue;
            }
            return true;
        }
        if (event.kind == Event::Kind::mouse) {
            const Mouse& mouse = event.mouse;
            const auto place = std::find_if(places.begin(), places.end(),
                                            [&](const auto& item) { return item.first == mouse.row; });
            if (is_left_press(event) && mouse.col > box.col && mouse.col < box.col + box.width - 1 &&
                place != places.end()) {
                focus = place->second;
                Field& clicked = fields[focus];
                clicked.checked = clicked.kind == Field::Kind::check && !clicked.checked;
            }
            continue;
        }
        if (key == "Tab" || key == "Down") {
            focus = (focus + 1) % count;
            continue;
        }
        if (key == "S-Tab" || key == "Up") {
            focus = (focus + count - 1) % count;
            continue;
        }
        if (const Text name = unicode::from_utf8(key); name.size() == 3 && name.starts_with(U"M-")) {
            bool hit = false;
            for (Field& f : fields) {
                if (f.kind == Field::Kind::check && is_hot_key(name[2], HotLabel(f.label).letter())) {
                    f.checked = !f.checked;
                    hit = true;
                }
            }
            if (hit) {
                continue;
            }
        }
        if (active.kind == Field::Kind::edit) {
            edits[focus].handle(event);
        } else if (key == " ") {
            active.checked = !active.checked;
        }
    }
}

std::optional<Text> Ui::prompt(const Text& title, const Text& label, const Text& value,
                               const std::vector<Text>& history, int width, const Text& text) {
    std::vector<Field> fields{{Field::Kind::edit, "value", label, value, false, history}};
    Form form{title, width, text};
    return fill_in(form, fields) ? std::optional(fields[0].value) : std::nullopt;
}

void Ui::view_text(const Text& title, const Text& text) {
    const std::vector<Text> lines = textutil::split_lines(text);
    const int count = static_cast<int>(lines.size());
    int full_width = 0;
    for (const Text& line : lines) {
        full_width = std::max(full_width, columns(line) + 6);
    }
    int top = 0;
    while (true) {
        const auto [screen_rows, screen_cols] = screen_.size();
        draw_background();
        const Box box = centered(std::min(count + 2, screen_rows - 2), std::min(full_width, screen_cols - 4));
        draw_frame(box, title);
        const int rows = std::max(1, box.height - 2);
        top = std::max(0, std::min(top, count - rows));
        for (int i = 0; i < std::min(rows, count - top); ++i) {
            TextView line = lines[static_cast<size_t>(top + i)];
            Role role = Role::dialog;
            if (line.starts_with(U"## ")) {
                line.remove_prefix(3);
                role = Role::dialog_title;
            }
            screen_.put(box.row + 1 + i, box.col + 2, line, style(role), box.width - 4);
        }
        draw_scrollbar(box.row + 1, box.col + box.width - 1, rows, top, count);
        show();
        const Event event = read();
        const std::string& key = event.key;
        if (key == "Esc" || key == "Enter" || key == "F1" || key == "F10" || key == "q") {
            return;
        }
        if (key == "Up") {
            --top;
        } else if (key == "Down") {
            ++top;
        } else if (key == "PgUp") {
            top -= rows - 1;
        } else if (key == "PgDn" || key == " ") {
            top += rows - 1;
        } else if (key == "Home" || key == "C-Home") {
            top = 0;
        } else if (key == "End" || key == "C-End") {
            top = count;
        } else if (event.kind == Event::Kind::mouse) {
            top += event.mouse.action == Mouse::Action::wheel_up     ? -3
                   : event.mouse.action == Mouse::Action::wheel_down ? 3
                                                                     : 0;
        }
    }
}

}  // namespace ded
