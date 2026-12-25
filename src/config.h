// Settings and state (recent files, cursor positions). The files are shared with the original ded:
// config.json, keys.json and state.json in the same folder and the same form.
#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "buffer.h"
#include "json.h"

namespace ded {

namespace config {
std::filesystem::path folder();        // settings
std::filesystem::path state_folder();  // recovery copies, the journal
std::filesystem::path file(const char* name);

// What is wrong with a settings file that was edited by hand.
std::optional<std::string> problem(const char* name);
Json load(const char* name);                     // an empty object if there is no such file
void save(const char* name, const Json& value);  // errors are ignored: this must not disturb work

// The person's own keys: {"C-s", "save"}.
std::vector<std::pair<std::string, std::string>> load_keys();
}  // namespace config

struct Config {
    std::string theme = "modern";
    int tab_width = 4;
    bool expand_tabs = true;
    bool auto_indent = true;
    int right_margin = 72;
    bool auto_wrap = false;
    bool line_numbers = true;
    bool highlight_line = true;
    bool show_whitespace = false;
    bool bold = false;
    bool show_margin = false;
    bool fkey_bar = true;
    bool mouse = true;
    bool backup = false;
    std::string cursor = "block";
    bool word_wrap = false;
    bool syntax = true;
    bool spell_check = true;
    std::vector<std::string> spell_languages{"en", "ru", "fr"};
    bool restore_session = true;
    bool autosave = true;
    std::string language = "en";
    bool autocorrect = true;
    bool ruler = false;
    bool filter = true;
    bool trash = true;
    bool folding = true;
    bool compare = true;
    bool calc_buttons = true;
    bool encryption = true;
    bool journal = false;  // off until asked for: it records where the person works
    std::vector<std::string> journal_exclude;
    bool reader_justify = false;
    int reader_width = 66;
    std::string reader_pages = "auto";
    std::string date_format = "%H:%M %d.%m.%Y";

    static Config load();
    void save() const;
    Json to_json() const;
    static Config from_json(const Json& data);  // values of a wrong type are replaced by the usual ones
};

// What ded remembers between runs. Several windows may be open: saving joins what each has changed.
class State {
  public:
    State() { read(Json()); }
    static State load();
    void save();

    using Path = std::filesystem::path;
    std::vector<Path> recent() const;
    void touch(const Path& file, std::optional<Position> cursor = std::nullopt);
    std::optional<Position> position(const Path& file) const;

    Marks bookmarks(const Path& file) const;
    void set_bookmarks(const Path& file, const Marks& marks);

    std::optional<Position> book_position(const Path& file) const;
    void set_book_position(const Path& file, Position at);

    // Lines typed before, the newest first. is_private: remember only until the editor is closed.
    std::vector<Text> history(const char* key) const;
    void add_history(const char* key, const Text& value, bool is_private);

    const Json& session() const { return session_; }
    void set_session(Json session);
    const Json& macro() const { return macro_; }
    void set_macro(Json macro);

  private:
    // Something for every file, the newest last
    struct Dictionary {
        Json::Object all;
        std::set<Text> before;   // the keys that were on the disk
        std::set<Text> changed;  // set in this window
        void set(const Text& key, Json value, size_t limit);
        void remove(const Text& key);
        const Json* find(const Text& key) const;
    };
    void read(const Json& data);
    void merge(const Json& data);

    std::vector<Text> recent_;
    std::array<Dictionary, 3> files_;  // positions, bookmarks, books
    Json::Object history_;
    Json session_;
    Json macro_;
    std::vector<Text> touched_;  // in this window, the newest first
    std::map<Text, std::vector<Text>> added_;
    std::map<Text, std::vector<Text>> private_;
    bool session_changed_ = false;
    bool macro_changed_ = false;
};

}  // namespace ded
