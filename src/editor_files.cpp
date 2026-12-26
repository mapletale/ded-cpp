// Opening, saving and closing files.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <ctime>
#include <utility>

#include "books.h"
#include "editor.h"
#include "errors.h"
#include "hex_view.h"
#include "i18n.h"
#include "journal.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

using std::filesystem::path;
using Locks = std::vector<std::shared_ptr<crypt::Lock>>;

Text short_name(Encoding encoding) {
    return unicode::from_utf8(encodings::short_name(encoding));
}

std::optional<Index> to_number(TextView text) {
    if (text.empty() || text.size() > 12 ||
        !std::all_of(text.begin(), text.end(), [](char32_t ch) { return ch >= U'0' && ch <= U'9'; })) {
        return std::nullopt;
    }
    return static_cast<Index>(std::atoll(unicode::to_utf8(text).c_str()));
}

const char* name_of(LineEnd end) {
    return end == LineEnd::crlf ? "CRLF" : end == LineEnd::cr ? "CR" : "LF";
}

}  // namespace

// ------------------------------------------------------------ opening
void Editor::open_initial() {
    start_locks_.emplace();
    try {
        open_files();
    } catch (...) {
        start_locks_.reset();
        throw;
    }
    start_locks_.reset();
}

void Editor::open_files() {
    std::optional<Index> go_to;
    std::vector<path> files;
    for (const path& argument : options_.files) {
        const Text text = paths::to_text(argument);
        const auto number = text.starts_with(U'+') ? to_number(TextView(text).substr(1)) : std::nullopt;
        if (number) {
            go_to = number;
        } else {
            files.push_back(argument);
        }
    }
    for (path file : files) {
        std::optional<Index> line;
        if (const Text text = paths::to_text(file); !paths::find(file) && text.find(U':') != Text::npos) {
            const size_t colon = text.rfind(U':');
            const path base = paths::from_text(TextView(text).substr(0, colon));
            if (const auto number = to_number(TextView(text).substr(colon + 1));
                number && paths::find(base)) {
                file = base;
                line = number;
            }
        }
        if (const auto entry = paths::find(file); entry && entry->folder) {
            if (const auto chosen = ui_.choose_file({say("Open file"), file})) {
                open_path(*chosen);
            }
            continue;
        }
        if (options_.read && paths::find(file)) {
            read_book_file(file, options_.encoding);
            continue;
        }
        const TextPtr opened = open_path(file, {options_.encoding});
        if (line && opened) {
            opened->doc.go_to_line(*line);
        }
    }
    if (files.empty() && config_.restore_session) {
        restore_session();
    }
    if (texts_.empty()) {
        cmd_new();
    }
    recover_untitled();
    recover_files();
    if (go_to) {
        doc().go_to_line(*go_to);
    }
    for (const char* name : {"config.json", "keys.json"}) {
        if (config::problem(name)) {
            message(say("There is a mistake in %s, it is not used", name), true);
        }
    }
    if (options_.compare && texts_.size() > 1) {
        show_text(texts_[0]);
        compare(texts_[0], texts_[1]);
    }
}

TextPtr Editor::open_path(const path& name, const OpenHow& how) {
    const path file = paths::absolute(paths::expand_user(name));
    for (const TextPtr& open : texts_) {
        if (!open->doc.buffer.path.empty() && paths::absolute(open->doc.buffer.path) == file) {
            show_text(open);
            return open;
        }
    }
    const TextPtr text = make_text();
    Buffer& buffer = text->doc.buffer;
    buffer.path = file;
    Text words;
    if (const auto entry = paths::find(file)) {
        if (entry->folder) {
            const auto chosen = ui_.choose_file({say("Open file"), file});
            return chosen ? open_path(*chosen) : nullptr;
        }
        const bool encrypted = crypt::is_encrypted_file(file);
        if (how.by_person && books::is_book(encrypted ? syntax::without_age(file) : file)) {
            read_book_file(file);
            return nullptr;
        }
        if (how.by_person && !how.encoding && !encrypted && hex::is_binary(file)) {
            const int button = ui_.ask({say("Open"),
                                        say("\"%s\" looks like a binary file.", paths::base_name(file)),
                                        {say("&Hex view"), say("As &text"), say("&Cancel")}});
            if (button == 0) {
                view_hex(file);
            } else if (button != 1) {
                message(say("Not opened: %s", paths::base_name(file)), true);
            }
            if (button != 1) {
                return nullptr;
            }
        }
        try {
            Buffer::LoadOptions options;
            options.encoding = how.encoding;
            options.unlock = [&](ByteView data) { return unlock(data, text->name(), how.locks); };
            try {
                buffer.load(file, options);
            } catch (const crypt::Error& error) {
                TextPtr instead;
                if (cannot_decrypt(file, how.encoding, error, instead) != Instead::as_text) {
                    return instead;
                }
                options.unlock = nullptr;
                buffer.load(file, options);
            }
        } catch (const std::system_error& error) {
            ui_.message(say("Error"),
                        say("Cannot open file:\n%s\n%s", paths::to_text(file), error_text(error)), true);
            return nullptr;
        }
        words = say("Opened: %s (%s)", text->name(), short_name(buffer.format.encoding));
        if (buffer.mixed_line_ends) {
            words += U"  " + say("Mixed line endings: will be saved as %s", name_of(buffer.format.line_end));
        }
        if (buffer.lossy) {
            words = say("Not all of it is %s, saving will ask", short_name(buffer.format.encoding));
        }
    } else {
        buffer.format.encoding = how.encoding.value_or(buffer.format.encoding);
        words = say("New file: %s", text->name());
    }
    Document& d = text->doc;
    set_language_of(*text, syntax::detect(file, buffer.line(0)));
    for (const Index row : state_.bookmarks(file)) {
        if (row < buffer.size()) {
            buffer.marks.push_back(row);
        }
    }
    if (const auto at = state_.position(file)) {
        d.set_cursor(*at);
        text->top = std::max<Index>(0, d.cursor().row - 5);
    }
    add_text(text);
    state_.touch(file);
    message(words, buffer.lossy);
    offer_copy(text, how.restore);
    if (how.by_person && buffer.stamp) {
        Text first = buffer.line(0);
        while (!first.empty() && unicode::is_space(first.back())) {
            first.pop_back();
        }
        if (first == U".LOG") {
            add_time_stamp(d);
        }
    }
    return text;
}

// As in Notepad: a file starting with .LOG gets the date and time appended.
void Editor::add_time_stamp(Document& d) {
    d.clear_selection();
    d.move_to_end();
    d.insert_text((d.line().empty() ? U"" : U"\n") + now_as_text() + U"\n");
    d.buffer.close_group();
}

void Editor::restore_session() {
    const Json* saved = state_.session().find(U"files");
    if (saved == nullptr || saved->array() == nullptr) {
        return;
    }
    const Json* number = state_.session().find(U"active");
    const int64_t wanted = number != nullptr ? number->integer().value_or(-1) : 0;
    TextPtr active;
    int opened = 0;
    for (size_t i = 0; i < saved->array()->size(); ++i) {
        const Text* name = (*saved->array())[i].string();
        const auto entry = name != nullptr ? paths::find(paths::from_text(*name)) : std::nullopt;
        if (!entry || entry->folder) {
            continue;
        }
        OpenHow how;
        how.by_person = false;
        if (const TextPtr text = open_path(entry->name, how)) {
            ++opened;
            active = static_cast<int64_t>(i) == wanted ? text : active;
        }
    }
    if (active) {
        show_text(active);
    }
    if (opened > 0) {
        message(say("Session restored: %d file(s)", opened));
    }
}

// ------------------------------------------------------------ closing
bool Editor::close_text(const TextPtr& text) {
    if (!may_close(text, say("Close"))) {
        return false;
    }
    remember(*text);
    drop_copy(*text);
    const size_t index = index_of(text);
    texts_.erase(texts_.begin() + static_cast<std::ptrdiff_t>(index));
    if (texts_.empty()) {
        texts_.push_back(make_text());
    }
    const TextPtr other = texts_[std::min(index, texts_.size() - 1)];
    for (Pane& p : panes_) {
        if (p.text == text) {
            p.text = other;
            p.top = other->top;
            p.left = other->left;
            p.top_part = 0;
        }
    }
    follow_ = true;
    return true;
}

bool Editor::may_close(const TextPtr& text, const Text& title) {
    if (!text->is_unsaved()) {
        return true;
    }
    const char* question = text->doc.buffer.modified()
                               ? N_("Save changes to \"%s\"?")
                               : N_("\"%s\" is not on the disk any more.\nSave the text again?");
    const int answer =
        ui_.ask({title, say(question, text->name()), {say("&Yes"), say("&No"), say("&Cancel")}});
    return answer == 1 || (answer == 0 && save_text(text));
}

void Editor::remember(const OpenText& text) {
    const Buffer& buffer = text.doc.buffer;
    if (!buffer.path.empty()) {
        state_.touch(buffer.path, text.doc.cursor());
        state_.set_bookmarks(buffer.path, buffer.marks);
    }
}

// ------------------------------------------------------------ saving
bool Editor::not_saved(const OpenText& text) {
    // The person has asked to save, so say that it did not happen
    message(say("Not saved: %s", text.name()), true);
    return false;
}

bool Editor::save_text(const TextPtr& text, const path& to, bool unprotect) {
    Buffer& buffer = text->doc.buffer;
    if (to.empty() && buffer.path.empty()) {
        return save_as(text);
    }
    const path target = to.empty() ? buffer.path : to;
    const auto is_sure = [&](const Text& title, const Text& question) {
        return ui_.ask({title, question, {}, 1}) == 0;
    };
    if (target == buffer.path) {
        // Without a stamp the file did not exist when it was opened here; now it does
        const auto now = files::stamp(target);
        if (now && now != buffer.stamp &&
            !is_sure(say("File changed"), say("\"%s\" was changed by another program.\n"
                                              "Save anyway and replace those changes?",
                                              text->name()))) {
            return not_saved(*text);
        }
        if (buffer.readonly && now && !paths::is_writable(target)) {
            if (!is_sure(say("Write-protected file"),
                         say("\"%s\" is write-protected.\nSave anyway?", text->name()))) {
                return not_saved(*text);
            }
            buffer.even_protected = true;
        }
        if (buffer.lossy && !is_sure(say("Encoding"), say("\"%s\" has bytes that cannot be read as %s.\n"
                                                          "Saving will change them for good. Save anyway?",
                                                          text->name(), short_name(buffer.disk_encoding)))) {
            return not_saved(*text);
        }
    }
    try {
        buffer.encode();
    } catch (const encodings::CannotEncode& error) {
        const Text question = say("Character \"%(ch)s\" cannot be written in %(enc)s.\nSave as UTF-8?",
                                  Text(1, error.character), short_name(buffer.format.encoding));
        if (ui_.ask({say("Encoding"), question, {say("&Yes, UTF-8"), say("&Cancel")}}) != 0) {
            return not_saved(*text);
        }
        const Encoding old = std::exchange(buffer.format.encoding, Encoding::utf8);
        try {
            buffer.encode();
        } catch (const encodings::CannotEncode&) {
            buffer.format.encoding = old;
            ui_.message(say("Encoding"),
                        say("The text has a broken character (half of a pair).\n"
                            "Choose UTF-16 in Save with encoding, or delete it."),
                        true);
            return not_saved(*text);
        }
    }
    if (!buffer.lock && !unprotect && crypt::is_encrypted_file(target) &&
        !crypt::is_encrypted(buffer.encode()) &&
        !is_sure(say("Encrypted file"), say("\"%s\" is encrypted on the disk.\n"
                                            "Replace it with text that anyone can read?",
                                            paths::base_name(target)))) {
        return not_saved(*text);
    }
    if (buffer.lock) {
        busy(say("Encrypting..."));
    }
    try {
        Buffer::SaveOptions options;
        options.backup = config_.backup;
        options.before_overwrite = [&] {
            try {
                write_copy(*text);
            } catch (const std::exception&) {  // NOLINT: the file is still put back if writing fails
            }
        };
        buffer.save(target, options);
    } catch (const crypt::Error& error) {
        message_.reset();
        ui_.message(say("Write error"),
                    say("The file was not saved.") + U"\n" + unicode::from_utf8(error.what()), true);
        return not_saved(*text);
    } catch (const std::system_error& error) {
        const bool damaged = dynamic_cast<const files::DamagedFile*>(&error) != nullptr;
        const char* question =
            damaged ? N_("The disk has failed while writing, and the file is damaged now:\n%s\n%s\n\n"
                         "The text is safe in ded. Save it under another name?")
                    : N_("Cannot save file:\n%s\n%s\n\nSave under another name?");
        if (damaged) {
            buffer.mark_unsaved();  // the text is only here now
        }
        if (ui_.ask({say("Write error"), say(question, paths::to_text(target), error_text(error)), {}}) ==
            0) {
            return save_as(text);
        }
        return not_saved(*text);
    }
    state_.touch(target, text->doc.cursor());
    if (config_.journal) {
        journal::add(target, config_.journal_exclude, std::time(nullptr));
    }
    drop_copy(*text);
    if (!to.empty()) {
        set_language_of(*text, syntax::detect(target, buffer.line(0)));
    }
    message(
        say(buffer.lock ? N_("Saved with a password: %s  (%d lines, %s)") : N_("Saved: %s  (%d lines, %s)"),
            text->name(), buffer.size(), short_name(buffer.format.encoding)));
    if (!buffer.backup_error.empty()) {
        message(say("Saved, but without a backup copy: %s", buffer.backup_error), true);
    }
    after_saving(target);
    return true;
}

void Editor::after_saving(const path& file) {
    const path saved = paths::absolute(file);
    if (saved == paths::absolute(config::file("keys.json"))) {
        reload_keys();
    } else if (saved == paths::absolute(config::file("config.json"))) {
        reload_config();
    } else if (saved == paths::absolute(AutoCorrect::file())) {
        autocorrect_.load();
        message(say("AutoCorrect list applied"));
    }
}

bool Editor::save_as(const TextPtr& text) {
    const path& own = text->doc.buffer.path;
    const path folder = own.empty() ? paths::current_folder() : own.parent_path();
    const auto name = ask_new_file({say("Save as"), folder, paths::base_name(own), own});
    return name ? save_text(text, *name) : not_saved(*text);
}

// Ask for a file to write to. An existing file is replaced only after a clear yes; otherwise the
// name is asked for again.
std::optional<path> Editor::ask_new_file(NewFile question) {
    Text note;
    while (true) {
        auto name = ui_.choose_file({question.title, question.folder, question.name, false, note});
        if (!name) {
            return std::nullopt;
        }
        if (!question.source.empty() && paths::same(*name, question.source)) {
            note = say("This is the text itself, type another name");
        } else if (*name == question.own || !paths::find(*name) ||
                   ui_.ask({question.title,
                            say("File \"%s\" already exists.\nReplace it?", paths::base_name(*name)),
                            {say("&Yes"), say("&No, another name")},
                            1}) == 0) {
            return name;
        } else {
            note = say("Type another name, or Esc to cancel");
        }
        question.folder = name->parent_path();
        question.name = paths::base_name(*name);
    }
}

// Write a file that the person is going to edit, unless it exists. It opens as a text of this system.
bool Editor::create_example(const path& file, Bytes text) {
    if (paths::find(file)) {
        return true;
    }
#ifdef _WIN32
    for (size_t at = text.find('\n'); at != Bytes::npos; at = text.find('\n', at + 2)) {
        text.insert(at, 1, '\r');
    }
#endif
    try {
        std::filesystem::create_directories(file.parent_path());
        files::store(file, text);
        return true;
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), unicode::from_utf8(error_text(error)), true);
        return false;
    }
}

// Write a block or an exported file. The old file stays if this fails.
void Editor::write_over(const path& name, ByteView data) {
    if (paths::find(name) && !paths::is_writable(name)) {
        throw std::system_error(std::make_error_code(std::errc::permission_denied));
    }
    files::store(name, data);
}

// Add a block to the end of a file in the encoding, with the line endings and the password of that
// file.
bool Editor::append_to_file(const path& name, const Text& text) {
    Buffer buffer;
    if (!load(buffer, name)) {
        return false;
    }
    if (buffer.lossy) {
        ui_.message(say("Error"), say("This is not a text file, or its encoding is unknown."), true);
        return false;
    }
    if (buffer.readonly) {
        throw std::system_error(std::make_error_code(std::errc::permission_denied));
    }
    const Index last = buffer.size() - 1;
    buffer.insert({last, buffer.length(last)}, (buffer.line(last).empty() ? U"" : U"\n") + text);
    buffer.save(name);
    return true;
}

// ------------------------------------------------------------ changes made by other programs
void Editor::check_other_programs() {
    for (const Pane& p : std::vector<Pane>(panes_)) {
        OpenText& text = *p.text;
        Buffer& buffer = text.doc.buffer;
        if (buffer.path.empty() || !buffer.stamp) {
            continue;
        }
        const auto now = files::stamp(buffer.path);
        if (!now) {
            if (!text.gone) {
                text.gone = true;
                message(say("File \"%s\" was deleted or moved on disk", text.name()), true);
            }
            continue;
        }
        text.gone = false;
        if (now == buffer.stamp || now == text.not_loaded) {
            continue;
        }
        const auto before = std::exchange(buffer.stamp, now);
        if (buffer.modified()) {
            const Text question =
                say("\"%s\" was changed by another program.\nReload it and lose your changes?", text.name());
            if (ui_.ask({say("File changed"), question, {say("&Reload"), say("&Keep mine")}, 1, true}) != 0) {
                message(say("Your text is kept, F2 writes it"));
                continue;
            }
        }
        if (reload(text)) {
            message(say("Reloaded \"%s\": changed on disk", text.name()));
            if (buffer.lock && !buffer.disk_lock) {
                message(say("No longer encrypted on the disk: %s", text.name()), true);
            }
        } else {  // do not ask again, but do not let saving replace it silently
            buffer.stamp = before;
            text.not_loaded = now;
        }
    }
}

// Read the file again without losing the undo history.
bool Editor::reload(OpenText& text) {
    Buffer& buffer = text.doc.buffer;
    Buffer fresh;
    try {
        Buffer::LoadOptions options;
        if (buffer.forced_encoding) {
            options.encoding = buffer.disk_encoding;
        } else {
            options.guess = [&](ByteView data) {
                return encodings::detect_again(data, buffer.disk_encoding);
            };
        }
        options.unlock = [&](ByteView data) { return unlock(data, text.name(), {buffer.lock}); };
        fresh.load(buffer.path, options);
    } catch (const crypt::Error& error) {
        tell(text.name(), error);
        return false;
    } catch (const std::system_error&) {
        return false;
    }
    text.doc.clear_selection();
    text.doc.set_text(fresh.text());
    buffer.disk_lock = fresh.lock;
    if (fresh.lock) {  // otherwise it stays protected: another program has written open text
        buffer.lock = fresh.lock;
    }
    buffer.format = fresh.format;
    buffer.disk_encoding = fresh.disk_encoding;
    buffer.mixed_line_ends = fresh.mixed_line_ends;
    buffer.lossy = fresh.lossy;
    buffer.readonly = fresh.readonly;
    buffer.even_protected = false;
    buffer.stamp = fresh.stamp;
    buffer.mark_saved();
    return true;
}

// ------------------------------------------------------------ passwords
bool Editor::fill_in_password(const Ui::Form& form, std::vector<Field>& fields) {
    if (panes_.empty()) {
        cmd_new();  // the dialog needs a background
    }
    // A macro must not type into this dialog, and what is typed here must not get into a macro
    keyboard_.stop_macro();
    typing_password_ = true;
    try {
        const bool done = ui_.fill_in(form, fields);
        typing_password_ = false;
        return done;
    } catch (...) {
        typing_password_ = false;
        throw;
    }
}

namespace {

Text password_note(const Text& password) {
    if (password.empty()) {
        return {};
    }
    // Typed in the wrong keyboard layout?
    const bool latin = std::all_of(password.begin(), password.end(), [](char32_t ch) { return ch <= 126; });
    return say(latin ? N_("Characters: %d") : N_("Characters: %d, not only Latin"), password.size());
}

Field password_field(const char* name, const Text& label) {
    Field f{Field::Kind::edit, name, label, {}};
    f.shown_by = "show";
    return f;
}

}  // namespace

std::optional<Text> Editor::ask_password(const Text& title, const Text& text) {
    std::vector<Field> fields{password_field("password", say("Password:")),
                              {Field::Kind::check, "show", say("&Show the password"), {}}};
    Ui::Form form{title};
    form.text = text;
    form.note = [](const std::vector<Field>& typed) { return password_note(typed[0].value); };
    return fill_in_password(form, fields) ? std::optional(fields[0].value) : std::nullopt;
}

std::optional<Editor::NewPassword> Editor::ask_new_password(const Text& text) {
    std::vector<Field> fields{password_field("password", say("Password:")),
                              password_field("again", say("The same again:")),
                              {Field::Kind::check, "show", say("&Show the password"), {}}};
    Ui::Form form{say("New password")};
    form.text = text;
    form.note = [](const std::vector<Field>& typed) {
        const bool differ =
            !typed[0].value.empty() && !typed[1].value.empty() && typed[0].value != typed[1].value;
        return differ ? say("The passwords are different") : password_note(typed[0].value);
    };
    return fill_in_password(form, fields) ? std::optional(NewPassword{fields[0].value, fields[1].value})
                                          : std::nullopt;
}

namespace {

// The person did not type a password.
class Refused : public crypt::Error {
  public:
    explicit Refused(const Text& name)
        : Error(crypt::Problem::password, unicode::to_utf8(say("Not opened: %s", name))) {}
};

}  // namespace

// Decrypt with one of the known locks or with a password typed now.
crypt::Unlocked Editor::unlock(ByteView data, const Text& name, Locks locks) {
    crypt::describe(data);  // a file that cannot be opened is reported before asking
    std::erase(locks, nullptr);
    if (start_locks_) {
        locks.insert(locks.end(), start_locks_->begin(), start_locks_->end());
    }
    const auto attempt = [&](const auto& key) -> std::optional<crypt::Unlocked> {
        if (!panes_.empty()) {
            busy(say("Checking the password..."));
        }
        message_.reset();
        try {
            crypt::Unlocked opened = crypt::unlock(data, key);
            opened.lock->prepare();
            if (start_locks_) {
                start_locks_->insert(start_locks_->begin(), opened.lock);
                start_locks_->resize(std::min<size_t>(start_locks_->size(), 3));  // each takes time to try
            }
            return opened;
        } catch (const crypt::Error& error) {
            if (error.problem == crypt::Problem::password) {
                return std::nullopt;
            }
            throw;
        }
    };
    for (const auto& lock : locks) {
        if (auto opened = attempt(*lock)) {
            return std::move(*opened);
        }
    }
    const Text question = say("\"%s\" is protected by a password.", name);
    Text text = question;
    while (true) {
        const auto password = ask_password(say("Password"), text);
        if (!password) {
            throw Refused(name);
        }
        if (password->empty()) {
            text = say("Type the password, or press Esc.") + U"\n" + question;
            continue;
        }
        if (auto opened = attempt(ByteView(unicode::to_utf8(*password)))) {
            return std::move(*opened);
        }
        text = say("Wrong password. Check the keyboard layout and Caps Lock.") + U"\n" + question;
    }
}

bool Editor::load(Buffer& buffer, const path& name, std::optional<Encoding> encoding, const Locks& locks) {
    Buffer::LoadOptions options;
    options.encoding = encoding;
    options.unlock = [&](ByteView data) { return unlock(data, paths::base_name(name), locks); };
    try {
        buffer.load(name, options);
    } catch (const crypt::Error& error) {
        tell(paths::base_name(name), error);
        return false;
    }
    return true;
}

void Editor::tell(const Text& name, const crypt::Error& error) {
    const Text words = unicode::from_utf8(error.what());
    if (dynamic_cast<const Refused*>(&error) != nullptr) {
        message(words, true);
    } else {
        ui_.message(say("Encrypted file"), name + U"\n" + words, true);
    }
}

// Opening an encrypted file has failed. opened: a new text with what could be saved of it.
Editor::Instead Editor::cannot_decrypt(const path& file, std::optional<Encoding> encoding,
                                       const crypt::Error& error, TextPtr& opened) {
    const Text name = paths::base_name(file);
    const Text words = unicode::from_utf8(error.what());
    if (dynamic_cast<const Refused*>(&error) != nullptr) {
        message(words, true);
        return Instead::nothing;
    }
    if (panes_.empty()) {
        cmd_new();
    }
    if (const auto* damaged = dynamic_cast<const crypt::Damaged*>(&error);
        damaged != nullptr && !damaged->plain.empty()) {
        const Text question =
            name + U"\n" + words + U"\n\n" +
            say("Open the undamaged part as a new document? The file itself will not be changed.");
        if (ui_.ask({say("Encrypted file"), question, {}}) != 0) {
            message(say("Not opened: %s", name), true);
            return Instead::nothing;
        }
        opened = make_text();
        Buffer& buffer = opened->doc.buffer;
        buffer.set_data(damaged->plain, encoding);
        buffer.lock = damaged->lock;  // still secret: saved with the same password
        buffer.mark_unsaved();
        set_language_of(*opened, syntax::detect(file, buffer.line(0)));
        add_text(opened);
        message(say("Part of %s, save it as a new file", name), true);
        return Instead::nothing;
    }
    const int button = ui_.ask({say("Encrypted file"),
                                name + U"\n" + words,
                                {say("&Hex view"), say("As &text"), say("&Cancel")},
                                2});
    if (button == 0) {
        view_hex(file);
        return Instead::nothing;
    }
    if (button == 1) {
        return Instead::as_text;
    }
    message(say("Not opened: %s", name), true);
    return Instead::nothing;
}

void Editor::cmd_password() {
    const TextPtr text = this->text();
    if (const auto lock = text->doc.buffer.lock) {
        Ui::List list{say("Encrypted file"), {say("Change the password..."), say("Remove the password...")}};
        list.width = 44;
        list.hint = unicode::from_utf8(lock->about());
        const auto choice = ui_.choose(list);
        if (!choice) {
            return;
        }
        if (*choice == 1) {
            remove_password(text);
            return;
        }
    }
    set_password(text);
}

void Editor::password_kept(const crypt::Lock* lock) {
    // After a cancelled or failed change: what state is the file in?
    message(say(lock == nullptr ? N_("The file is NOT encrypted") : N_("The old password stays")), true);
}

void Editor::set_password(const TextPtr& text) {
    Buffer& buffer = text->doc.buffer;
    const std::shared_ptr<crypt::Lock> old = buffer.lock;
    const Text about =
        say("The file is saved encrypted right away, and ded will ask for the password to open it.\n"
            "If you forget the password, nobody can restore the text.");
    Text words = about;
    std::optional<NewPassword> typed;
    while (true) {
        typed = ask_new_password(words);
        if (!typed) {
            password_kept(old.get());
            return;
        }
        if (typed->password.empty()) {
            words = say("Type a password, or press Esc.") + U"\n" + about;
        } else if (typed->password != typed->again) {
            words = say("The passwords are different, type them again.") + U"\n" + about;
        } else if (typed->password.size() < 8 &&
                   ui_.ask({say("Short password"),
                            say("A password this short can be guessed quickly."),
                            {say("&Use it anyway"), say("&Type another")}}) != 0) {
            words = say("Nothing has changed yet. Type a longer password.") + U"\n" + about;
        } else {
            break;
        }
    }
    crypt::Lock::Options options;
    if (old) {
        options = {old->work(), old->armored()};
    }
    buffer.lock = std::make_shared<crypt::Lock>(ByteView(unicode::to_utf8(typed->password)), options);
    bool done = false;
    try {
        done = save_text(text);
    } catch (...) {
        buffer.lock = old;
        throw;
    }
    if (!done) {
        buffer.lock = old;
        password_kept(old.get());
        return;
    }
    drop_old_copies(buffer.path, old != nullptr);
}

void Editor::remove_password(const TextPtr& text) {
    Buffer& buffer = text->doc.buffer;
    const std::shared_ptr<crypt::Lock> old = buffer.lock;
    if (ui_.ask({say("Remove the password"),
                 say("The file will be saved as text that anyone can read. Continue?"),
                 {},
                 1}) != 0) {
        password_kept(old.get());
        return;
    }
    buffer.lock.reset();
    bool done = false;
    try {
        done = save_text(text, {}, true);
    } catch (...) {
        buffer.lock = old;
        throw;
    }
    if (done) {
        message(say("Password removed, the file is open text"));
    } else {
        buffer.lock = old;
        password_kept(old.get());
    }
}

// Copies next to the file that can be read without the new password.
void Editor::drop_old_copies(const path& file, bool changed) {
    path backup = files::resolve(file);
    backup += "~";
    path rescued = file;
    rescued += ".ded-recover";
    std::vector<path> old;
    Text names;
    for (const path& name : {backup, rescued}) {
        const auto entry = paths::find(name);
        if (entry && !entry->folder && (changed || !crypt::is_encrypted_file(name))) {
            old.push_back(name);
            names += (names.empty() ? U"" : U"\n") + paths::base_name(name);
        }
    }
    if (old.empty()) {
        return;
    }
    if (ui_.ask({say("Old copies"),
                 say("These copies do not need the new password:\n%s\nDelete them?", names),
                 {}}) != 0) {
        message(say(changed ? N_("Opens with the old password: %s") : N_("NOT encrypted: old copy %s"),
                    paths::base_name(old[0])),
                true);
        return;
    }
    for (const path& name : old) {
        std::error_code error;
        if (!std::filesystem::remove(name, error) && error) {
            ui_.message(say("Error"), paths::to_text(name) + U"\n" + unicode::from_utf8(error_text(error)),
                        true);
        }
    }
}

// The text of an encrypted file is about to be written somewhere else.
bool Editor::may_leave(const Text& title) {
    if (!doc().buffer.lock ||
        ui_.ask({title, say("The new file will not have a password. Continue?"), {}, 1}) == 0) {
        return true;
    }
    message(say("Nothing was written"), true);
    return false;
}

// ------------------------------------------------------------ commands
void Editor::cmd_new() {
    const TextPtr text = make_text();
    texts_.push_back(text);
    show_text(text);
}

void Editor::cmd_open() {
    if (const auto name = ui_.choose_file({say("Open file"), folder_of_text()})) {
        open_path(*name);
    }
}

void Editor::cmd_recent() {
    const std::vector<path> recent = state_.recent();
    if (recent.empty()) {
        message(say("No recent files"));
        return;
    }
    Ui::List list{say("Recent files"), {}};
    for (const path& name : recent) {
        list.items.push_back(paths::shorten_home(paths::to_text(name)));
    }
    list.filter = true;
    if (const auto i = ui_.choose(list)) {
        open_path(recent[static_cast<size_t>(*i)]);
    }
}

void Editor::cmd_save() {
    save_text(text());
}

void Editor::cmd_save_as() {
    save_as(text());
}

void Editor::cmd_save_all() {
    int saved = 0;
    int failed = 0;
    const TextPtr before = text();
    for (const TextPtr& text : std::vector<TextPtr>(texts_)) {
        if (text->is_unsaved()) {
            show_text(text);
            ++(save_text(text) ? saved : failed);
        }
    }
    show_text(before);
    if (failed > 0) {
        message(say("NOT saved: %d, saved: %d", failed, saved), true);
    } else {
        message(say("Files saved: %d", saved));
    }
}

void Editor::cmd_close() {
    close_text(text());
}

void Editor::cmd_quit() {
    for (const TextPtr& text : std::vector<TextPtr>(texts_)) {
        if (text->is_unsaved()) {
            show_text(text);
            if (!may_close(text, say("Exit"))) {
                return;
            }
        }
    }
    Json::Array names;
    int active = 0;
    for (const TextPtr& text : texts_) {
        remember(*text);
        drop_copy(*text);
        if (const path& file = text->doc.buffer.path; !file.empty()) {
            if (text == this->text()) {
                active = static_cast<int>(names.size());
            }
            names.emplace_back(paths::to_text(paths::absolute(file)));
        }
    }
    state_.set_session(Json::Object{{U"files", std::move(names)}, {U"active", active}});
    running_ = false;
}

std::optional<Encoding> Editor::choose_encoding(const Text& title, Encoding selected) {
    Ui::List list{title, {}};
    const auto all = encodings::all();
    for (size_t i = 0; i < all.size(); ++i) {
        list.items.push_back(unicode::from_utf8(encodings::display_name(all[i])));
        if (all[i] == selected) {
            list.selected = static_cast<Index>(i);
        }
    }
    const auto i = ui_.choose(list);
    return i ? std::optional(all[static_cast<size_t>(*i)]) : std::nullopt;
}

void Editor::cmd_set_encoding() {
    Buffer& buffer = doc().buffer;
    if (const auto encoding = choose_encoding(say("Save with encoding"), buffer.format.encoding)) {
        if (*encoding != buffer.format.encoding) {
            buffer.format.encoding = *encoding;
            buffer.mark_unsaved();  // not saved in this encoding yet
        }
        message(say("Encoding for saving: %s (press F2)", tr(encodings::display_name(*encoding))));
    }
}

void Editor::cmd_reload_encoding() {
    Buffer& buffer = doc().buffer;
    if (buffer.path.empty() || !paths::find(buffer.path)) {
        message(say("The file is not saved on disk yet"), true);
        return;
    }
    const auto encoding = choose_encoding(say("Reload with encoding"), buffer.format.encoding);
    if (!encoding) {
        return;
    }
    if (buffer.modified() &&
        ui_.ask({say("Reload"), say("Unsaved changes will be lost. Continue?"), {}, 1}) != 0) {
        message(say("Not reloaded, your changes are kept"));
        return;
    }
    const Position at = doc().cursor();
    if (!load(buffer, buffer.path, *encoding, {buffer.lock})) {
        return;
    }
    drop_copy(current());
    doc().clear_selection();
    doc().set_cursor(at);
    if (buffer.lossy) {
        message(say("Not all of it is %s, saving will ask", short_name(*encoding)), true);
    } else {
        message(say("Reloaded as %s", tr(encodings::display_name(*encoding))));
    }
}

void Editor::cmd_set_eol() {
    Buffer& buffer = doc().buffer;
    constexpr std::array kEnds{LineEnd::lf, LineEnd::crlf, LineEnd::cr};
    const auto now = std::find(kEnds.begin(), kEnds.end(), buffer.format.line_end) - kEnds.begin();
    const auto i = ui_.choose({say("Line endings"),
                               {U"LF - Unix, Linux, macOS", U"CRLF - Windows, DOS", say("CR - classic Mac")},
                               now});
    if (i && *i != now) {
        buffer.format.line_end = kEnds[static_cast<size_t>(*i)];
        buffer.mark_unsaved();
        message(say("Line endings: %s", name_of(buffer.format.line_end)));
    }
}

void Editor::cmd_insert_file() {
    const auto name = ui_.choose_file({say("Insert file"), folder_of_text()});
    if (!name) {
        return;
    }
    Buffer buffer;
    try {
        if (!load(buffer, *name)) {
            return;
        }
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), paths::to_text(*name) + U"\n" + unicode::from_utf8(error_text(error)),
                    true);
        return;
    }
    doc().insert_text(buffer.text());
    message(say("Inserted file %s", paths::base_name(*name)));
}

void Editor::cmd_write_block() {
    const Text block = doc().selection_text();
    if (block.empty()) {
        message(say("No block selected"), true);
        return;
    }
    if (!may_leave(say("Write block"))) {
        return;
    }
    const auto name = ui_.choose_file({say("Write block to file"), folder_of_text(), {}, false});
    bool append = false;
    bool written = name.has_value();
    if (name && paths::find(*name)) {
        const int answer = ui_.ask(
            {say("Write block"), say("File exists."), {say("&Replace"), say("A&ppend"), say("&Cancel")}, 2});
        append = answer == 1;
        written = answer == 0 || answer == 1;
    }
    try {
        if (written && append) {
            written = append_to_file(*name, block);
        } else if (written) {
            write_over(*name, encode_text(textutil::split_lines(block), doc().buffer.format));
        }
    } catch (const encodings::CannotEncode& error) {
        ui_.message(say("Error"),
                    say("Nothing was written. The encoding of the file (%s) does not have the "
                        "character \"%s\".",
                        short_name(doc().buffer.format.encoding), Text(1, error.character)),
                    true);
        return;
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), paths::to_text(*name) + U"\n" + unicode::from_utf8(error_text(error)),
                    true);
        return;
    }
    if (written) {
        message(say("Block written to %s", paths::base_name(*name)));
    } else {
        message(say("Nothing was written"), true);
    }
}

void Editor::cmd_stats() {
    const Buffer& buffer = doc().buffer;
    const auto [lines, words, characters] = doc().statistics();
    size_t size = 0;
    try {
        size = buffer.encode().size();
    } catch (const encodings::CannotEncode&) {
        size = unicode::to_utf8(buffer.text()).size();
    }
    Index solid = 0;
    for (const Text& line : buffer.lines()) {
        solid += std::count_if(line.begin(), line.end(), [](char32_t ch) { return !unicode::is_space(ch); });
    }
    Text words_about =
        say("Lines: %d\nWords: %d\nCharacters: %d\nWithout spaces: %d\nSize: %d bytes\nEncoding: %s", lines,
            words, characters, solid, size, tr(encodings::display_name(buffer.format.encoding)));
    if (buffer.lock) {
        words_about += U"\n" + say("Encryption: %s", buffer.lock->about());
    }
    ui_.message(say("Statistics"), words_about);
}

}  // namespace ded
