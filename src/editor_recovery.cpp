// Recovery copies of unsaved texts.
#include <algorithm>
#include <map>

#include "editor.h"
#include "i18n.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

using std::filesystem::path;
using Clock = std::chrono::steady_clock;

void restore_format(Buffer& buffer, const recovery::About& about) {
    buffer.format.encoding = about.encoding.value_or(buffer.format.encoding);
    buffer.format.line_end = about.line_end.value_or(buffer.format.line_end);
}

}  // namespace

// Write recovery copies from time to time: after a pause sooner than while typing, and less often if
// the texts are so big that it takes a noticeable time.
void Editor::autosave(bool typing) {
    const auto start = Clock::now();
    const Clock::duration pause =
        std::max<Clock::duration>(std::chrono::seconds(typing ? 15 : 5), copy_time_ * 30);
    if (!config_.autosave || start - last_autosave_ < pause) {
        return;
    }
    for (const TextPtr& text : texts_) {
        try {
            if (text->is_unsaved()) {
                write_copy(*text);
            }
        } catch (const std::system_error& error) {  // said every time: nothing protects the text now
            message(say("No recovery copy: %s", error.code().message()), true);
        } catch (const std::exception& error) {
            message(say("No recovery copy: %s", error.what()), true);
        }
    }
    last_autosave_ = Clock::now();
    copy_time_ = last_autosave_ - start;
}

// Encrypted if the file is. Does nothing if the last copy has the same text.
void Editor::write_copy(OpenText& text) {
    const Buffer& buffer = text.doc.buffer;
    const OpenText::Version version{buffer.path,
                                    buffer.state_id(),
                                    buffer.edit_count(),
                                    buffer.lock != nullptr,
                                    buffer.format.encoding,
                                    buffer.format.line_end};
    if (text.copy && text.copied == version) {
        return;
    }
    Bytes data = recovery::pack(buffer.lines());
    if (buffer.lock) {
        data = buffer.lock->seal_copy(data);
    }
    recovery::About about;
    about.file = buffer.path.empty() ? path() : paths::absolute(buffer.path);
    about.encoding = buffer.format.encoding;
    about.line_end = buffer.format.line_end;
    text.copy = copies_.write(text.copy, buffer.path, data, buffer.lock != nullptr, about);
    text.copied = version;
}

// The text is saved or was refused: its copy is not needed any more.
void Editor::drop_copy(OpenText& text) {
    if (text.copy) {
        copies_.drop(*text.copy);
    }
    text.copy.reset();
    text.copied.reset();
}

// Write the text next to its file, to the home folder or to the temporary one. Empty: nowhere.
path Editor::rescue(const OpenText& text) const {
    const Buffer& buffer = text.doc.buffer;
    Bytes data;
    try {
        data = recovery::pack(buffer.lines());
        if (buffer.lock) {
            data = buffer.lock->seal_copy(data);
        }
    } catch (const std::exception&) {
        return {};
    }
    std::vector<path> folders{paths::home(), paths::temporary_folder()};
    if (!buffer.path.empty()) {
        folders.insert(folders.begin(), paths::absolute(buffer.path).parent_path());
    }
    const path name = buffer.path.empty() ? path("ded-unnamed.txt") : buffer.path.filename();
    for (const path& folder : folders) {
        for (int n = 1; n < 1000; ++n) {
            path file = folder / name;
            file += (n > 1 ? "-" + std::to_string(n) : "") + ".ded-recover";
            std::error_code error;
            if (std::filesystem::exists(std::filesystem::symlink_status(file, error))) {
                continue;  // from an earlier crash
            }
            try {
                files::write_private(file, data);
                return file;
            } catch (const std::exception&) {
                break;
            }
        }
    }
    return {};
}

// Nothing if the copy stays closed.
std::optional<Editor::FoundCopy> Editor::read_copy(const recovery::Copy& copy, const Text& name,
                                                   const std::shared_ptr<crypt::Lock>& lock) {
    const path file = copy.file();
    const auto entry = file.empty() ? std::nullopt : paths::find(file);
    if (!entry) {
        return std::nullopt;
    }
    FoundCopy found;
    found.time = entry->modified;
    try {
        Bytes data = files::read(file).data;
        if (file.extension() == ".age") {
            crypt::Unlocked opened = unlock(data, say("Unsaved copy of %s", name), {lock});
            data = std::move(opened.plain);
            found.lock = std::move(opened.lock);
        }
        found.text = recovery::unpack(data);
    } catch (const crypt::Error& error) {
        message(unicode::from_utf8(error.what()), true);
        return std::nullopt;
    } catch (const std::system_error&) {
        return std::nullopt;
    }
    return found;
}

// Esc must not throw away unsaved text: only a clear no deletes the copy.
Editor::Answer Editor::ask_to_restore(const Text& question) {
    const int answer =
        ui_.ask({say("Recovery"), question, {say("&Yes"), say("&No, delete"), say("&Later")}, 0, true});
    if (answer == 0) {
        return Answer::yes;
    }
    if (answer == 1) {
        return Answer::no;
    }
    message(say("Kept, ded will ask again next time"));
    return Answer::later;
}

// If an unsaved copy of the file was left by a crash, offer it.
void Editor::offer_copy(const TextPtr& text, bool restore) {
    Document& d = text->doc;
    Buffer& buffer = d.buffer;
    const std::string key = recovery::key_of(buffer.path);
    for (const recovery::Copy& copy : copies_.left(key)) {
        const auto found = read_copy(copy, text->name(), buffer.lock);
        if (!found) {
            return;  // one that could not be read this time must not be lost
        }
        if (found->text == buffer.text()) {
            copies_.drop(copy);
            continue;
        }
        if (!restore) {
            const Text time = paths::format_time(paths::local_time(found->time), "%d.%m.%Y %H:%M");
            const Answer answer = ask_to_restore(
                say("An unsaved copy of \"%s\" from %s was found.\nRestore it?", text->name(), time));
            if (answer == Answer::later) {
                return;
            }
            if (answer == Answer::no) {
                copies_.drop(copy);
                message(say("The unsaved copy was deleted"));
                continue;
            }
        }
        d.set_text(found->text);
        buffer.lock = buffer.lock ? buffer.lock : found->lock;
        if (!buffer.stamp) {
            restore_format(buffer, copy.about());
        }
        text->copy = copy;
        message(say("Restored unsaved changes (Ctrl+Z to undo)"));
        return;
    }
    const auto all = copies_.all();
    if (std::any_of(all.begin(), all.end(), [&](const recovery::Copy& copy) {
            return copy.key == key && !copies_.is_mine(copy) && copies_.is_alive(copy);
        })) {
        message(say("Another ded window has unsaved changes here"), true);
    }
}

void Editor::recover_untitled() {
    std::set<std::string> known;
    for (const TextPtr& text : texts_) {
        known.insert(recovery::key_of(text->doc.buffer.path));
    }
    std::vector<recovery::Copy> copies;
    for (const recovery::Copy& copy : copies_.all()) {
        const bool untitled = copy.key == recovery::kUntitled;
        if (!copies_.is_alive(copy) &&
            (untitled || (!known.contains(copy.key) && copy.about().file.empty()))) {
            copies.push_back(copy);
        }
    }
    if (copies.empty()) {
        return;
    }
    const Answer answer = ask_to_restore(
        say("Found %d unsaved untitled document(s) from the last session.\nRestore them?", copies.size()));
    if (answer == Answer::later) {
        return;
    }
    if (answer == Answer::no) {
        for (const recovery::Copy& copy : copies) {
            copies_.drop(copy);
        }
        message(say("The unsaved copies were deleted"));
        return;
    }
    for (auto copy = copies.rbegin(); copy != copies.rend(); ++copy) {
        const auto found = read_copy(*copy, say("Untitled"), nullptr);
        if (!found) {
            continue;
        }
        const TextPtr text = make_text();
        text->doc.buffer.lock = found->lock;
        restore_format(text->doc.buffer, copy->about());
        text->copy = *copy;
        text->doc.insert_text(found->text, EditKind::edit);
        text->doc.set_cursor({0, 0});
        texts_.push_back(text);
        show_text(text);
    }
}

// Unsaved changes of files that are not open now: without this nobody would hear of them until the
// file is opened again.
void Editor::recover_files() {
    std::set<std::string> known{recovery::kUntitled};
    for (const TextPtr& text : texts_) {
        known.insert(recovery::key_of(text->doc.buffer.path));
    }
    std::vector<path> names;
    std::map<path, std::vector<recovery::Copy>> copies;
    for (const recovery::Copy& copy : copies_.all()) {
        if (known.contains(copy.key) || copies_.is_alive(copy)) {
            continue;
        }
        if (const path file = copy.about().file; !file.empty()) {
            if (copies[file].empty()) {
                names.push_back(file);
            }
            copies[file].push_back(copy);
        }
    }
    if (names.empty()) {
        return;
    }
    const bool only_tell = !options_.files.empty();
    Text list;
    for (size_t i = 0; i < names.size(); ++i) {
        if (!only_tell && i == 5) {
            list += U"\n...";
            break;
        }
        list += (i == 0 ? U"" : only_tell ? U", " : U"\n") + paths::base_name(names[i]);
    }
    if (only_tell) {
        message(say("Unsaved copies of other files: %s", list), true);
        return;
    }
    const Answer answer = ask_to_restore(
        say("Unsaved changes were found in files that are not open:\n%s\nOpen and restore them?", list));
    if (answer == Answer::yes) {
        for (const path& name : names) {
            OpenHow how;
            how.by_person = false;
            how.restore = true;
            open_path(name, how);
        }
    } else if (answer == Answer::no) {
        for (const auto& [name, found] : copies) {
            for (const recovery::Copy& copy : found) {
                copies_.drop(copy);
            }
        }
        message(say("The unsaved copies were deleted"));
    }
}

}  // namespace ded
