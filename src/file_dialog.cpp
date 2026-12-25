#include <algorithm>

#include <cstdio>
#include <tuple>

#include "i18n.h"
#include "paths.h"
#include "ui.h"
#include "unicode.h"

namespace ded {
namespace {

namespace fs = std::filesystem;

struct Row {
    Text name;
    bool folder;
    uint64_t size;
    std::time_t modified;
    bool is_up() const { return name == U".."; }
};

std::vector<Row> read_folder(const fs::path& folder) {
    std::vector<Row> rows;
    std::vector<std::tuple<bool, bool, Text, size_t>> order;
    for (const auto& entry : paths::list(folder)) {
        const Text name = paths::to_text(entry.name);
        order.emplace_back(!entry.folder, name.starts_with(U'.'), unicode::fold_case(name), rows.size());
        rows.push_back({name, entry.folder, entry.size, entry.modified});
    }
    std::sort(order.begin(), order.end());
    std::vector<Row> out;
    if (folder.has_relative_path()) {
        out.push_back({U"..", true, 0, 0});
    }
    for (const auto& key : order) {
        out.push_back(std::move(rows[std::get<3>(key)]));
    }
    return out;
}

Text human_size(uint64_t size) {
    if (size < 1024) {
        return say("%d B", size);
    }
    auto value = static_cast<double>(size);
    const char* unit = "";
    for (const char* next : {"K", "M", "G", "T"}) {
        unit = next;
        value /= 1024;
        if (value < 1024) {
            break;
        }
    }
    // Rounded to one digit, a half to the even one, as printf() does
    char text[64];
    std::snprintf(text, sizeof text, "%.1f %s", value, unit);
    return unicode::from_utf8(text);
}

bool contains(const Text& name, const Text& part) {
    return unicode::lower(name).find(unicode::lower(part)) != Text::npos;
}

bool starts_with(const Text& name, const Text& start) {
    return unicode::lower(name).starts_with(unicode::lower(start));
}

}  // namespace

std::optional<fs::path> Ui::choose_file(const FileQuestion& question) {
    fs::path folder = paths::absolute(question.folder);
    LineEdit edit(question.name);
    edit.keep_text();
    Text note = question.note;
    std::vector<Row> all = read_folder(folder);
    Index selected = 0;
    Index top = 0;
    Text shown_filter;
    bool filter_shown = false;
    bool picked = false;  // the person has moved in the list: Enter takes the line, not the typed text

    const auto open_folder = [&](const fs::path& next, const Text& came_from) {
        folder = next;
        all = read_folder(folder);
        selected = top = 0;
        shown_filter.clear();
        filter_shown = true;
        for (Index i = 0; !came_from.empty() && i < std::ssize(all); ++i) {
            if (all[static_cast<size_t>(i)].name == came_from) {
                selected = i;
            }
        }
    };
    const auto go_up = [&] { open_folder(folder.parent_path(), paths::base_name(folder)); };

    while (true) {
        const bool is_path =
            edit.text().find_first_of(fs::path::preferred_separator == '/' ? U"/" : U"/\\") != Text::npos;
        const Text filter = is_path ? Text() : edit.text();
        std::vector<const Row*> found;
        for (const Row& row : all) {
            if (filter.empty() || row.is_up() || contains(row.name, filter)) {
                found.push_back(&row);
            }
        }
        const Index total = std::ssize(found);
        if (!filter.empty() && total > 1 && (!filter_shown || filter != shown_filter)) {
            const auto it = std::find_if(found.begin(), found.end(),
                                         [&](const Row* row) { return starts_with(row->name, filter); });
            selected = it == found.end() ? selected : it - found.begin();
        }
        shown_filter = filter;
        filter_shown = true;
        selected = std::max<Index>(0, std::min(selected, total - 1));
        const Row* current = total > 0 ? found[static_cast<size_t>(selected)] : nullptr;

        const auto [screen_rows, screen_cols] = screen_.size();
        draw_background();
        const Box box =
            centered(screen_rows - 4, std::min(std::max(70, screen_cols * 2 / 3), screen_cols - 4));
        draw_frame(box, question.title);
        const int left = box.col + 2;
        const int inside = box.width - 4;
        screen_.put(box.row + 1, left, clip_start(paths::to_text(folder), inside), style(Role::dialog_title),
                    inside);
        screen_.put(box.row + 2, left, say("Name:"), style(Role::dialog));
        const auto cursor =
            edit.draw(screen_, box.row + 2, box.col + 7, box.width - 9, style(Role::input_focus), true);
        draw_separator(box.row + 3, box);
        const int rows = std::max(1, box.height - 6);
        top = std::clamp(top, std::max<Index>(0, selected - rows + 1), selected);
        for (Index i = top; i < std::min(top + rows, total); ++i) {
            const Row& row = *found[static_cast<size_t>(i)];
            const bool active = i == selected;
            const Style& look = style(row.folder ? (active ? Role::list_sel_dir : Role::list_dir)
                                                 : (active ? Role::list_sel : Role::dialog));
            const Text label = row.folder ? row.name + U"/" : row.name;
            Text info = !row.folder ? human_size(row.size) : say(row.is_up() ? N_("<UP>") : N_("<DIR>"));
            if (row.modified != 0) {
                info += U"  " + paths::format_time(paths::local_time(row.modified), "%d.%m.%Y %H:%M");
            }
            const int y = box.row + 4 + static_cast<int>(i - top);
            const int info_width = static_cast<int>(textutil::display_width(info));
            screen_.fill(y, box.col + 1, box.width - 2, look);
            screen_.put(y, left, label, look, box.width - 6 - info_width);
            screen_.put(y, box.col + box.width - 2 - info_width, info, look);
        }
        draw_scrollbar(box.row + 4, box.col + box.width - 1, rows, top, total);
        if (note.empty()) {
            note = say(question.must_exist ? N_("Enter - open  Backspace - up  Esc - cancel  ~ - home")
                                           : N_("Enter - save  Backspace - up  Esc - cancel  ~ - home"));
        }
        screen_.put(box.row + box.height - 2, left, note, style(Role::dialog_hot), inside);
        show(cursor);

        const Event event = read();
        const std::string& key = event.key;
        bool enter = key == "Enter";
        if (key == "Esc") {
            return std::nullopt;
        }
        if (key == "Up" || key == "Down" || key == "PgUp" || key == "PgDn" || key == "C-Home" ||
            key == "C-End") {
            picked = true;
            selected = key == "Up"       ? std::max<Index>(0, selected - 1)
                       : key == "Down"   ? std::min(total - 1, selected + 1)
                       : key == "PgUp"   ? std::max<Index>(0, selected - rows)
                       : key == "PgDn"   ? std::min(total - 1, selected + rows)
                       : key == "C-Home" ? 0
                                         : total - 1;
        } else if (key == "Backspace" && edit.text().empty()) {
            go_up();
        } else if (key == "~" && edit.text().empty()) {
            open_folder(paths::home(), {});
        } else if (key == "Tab") {
            if (current != nullptr) {
                edit.set(current->name + (current->folder && !current->is_up() ? U"/" : U""));
            }
        } else if (event.kind == Event::Kind::mouse) {
            const Mouse& mouse = event.mouse;
            if (mouse.action == Mouse::Action::wheel_up) {
                selected = std::max<Index>(0, selected - 3);
            } else if (mouse.action == Mouse::Action::wheel_down) {
                selected = std::min(total - 1, selected + 3);
            } else if (const Index i = top + mouse.row - box.row - 4; mouse.action == Mouse::Action::press &&
                                                                      mouse.button == 1 && i >= top &&
                                                                      i < top + rows && i < total) {
                selected = i;
                current = found[static_cast<size_t>(i)];
                picked = true;
                enter = is_double_click(static_cast<int>(i), -1);
            }
        } else if (!enter) {
            const Text before = edit.text();
            edit.handle(event);
            picked = picked && edit.text() == before;
        }
        if (!enter) {
            continue;
        }

        const Text typed_text(textutil::strip(edit.text()));
        if (typed_text.empty() && !picked && !question.must_exist) {
            note = say("Type a file name first");
            continue;
        }
        // Saving to "notes" must not replace "Notes"
        const auto is_same = [&](const Text& name) {
            return name == typed_text ||
                   (question.must_exist && unicode::lower(name) == unicode::lower(typed_text));
        };
        if (!typed_text.empty() && !(picked && current != nullptr) &&
            (current == nullptr || filter.empty() || !is_same(current->name))) {
            const fs::path typed = paths::absolute(folder / paths::expand_user(paths::from_text(typed_text)));
            const auto entry = paths::find(typed);
            if (entry && entry->folder) {
                edit.set({});
                open_folder(typed, {});
                continue;
            }
            const bool leads_to_a_file = question.must_exist && !filter.empty() &&
                                         typed_text.find(U'.') == Text::npos && current != nullptr &&
                                         starts_with(current->name, typed_text) && !entry;
            if (!leads_to_a_file) {
                return typed;  // it may be a new file
            }
        }
        if (current == nullptr) {
            continue;
        }
        if (!current->folder) {
            return folder / paths::from_text(current->name);
        }
        edit.set({});
        picked = false;
        if (current->is_up()) {
            go_up();
        } else {
            const fs::path next = folder / paths::from_text(current->name);
            open_folder(next, {});
        }
    }
}

}  // namespace ded
