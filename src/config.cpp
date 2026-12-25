#include "config.h"

#include <algorithm>
#include <variant>

#include "file_store.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

constexpr size_t kMaxRecent = 20;
constexpr size_t kMaxPositions = 300;
constexpr size_t kMaxHistory = 30;
constexpr size_t kNoLimit = static_cast<size_t>(-1);

enum Files : size_t { kPositions, kBookmarks, kBooks };
constexpr const char32_t* kFileKeys[] = {U"positions", U"bookmarks", U"books"};

struct Setting {
    const char32_t* key;
    std::variant<bool Config::*, int Config::*, std::string Config::*, std::vector<std::string> Config::*>
        member;
    // A zero tab width typed into config.json must not stop the editor
    int lowest = 0;
    int highest = 0;
};

constexpr Setting kSettings[] = {
    {U"theme", &Config::theme},
    {U"tab_width", &Config::tab_width, 1, 16},
    {U"expand_tabs", &Config::expand_tabs},
    {U"auto_indent", &Config::auto_indent},
    {U"right_margin", &Config::right_margin, 10, 1000},
    {U"auto_wrap", &Config::auto_wrap},
    {U"line_numbers", &Config::line_numbers},
    {U"highlight_line", &Config::highlight_line},
    {U"show_whitespace", &Config::show_whitespace},
    {U"bold", &Config::bold},
    {U"show_margin", &Config::show_margin},
    {U"fkey_bar", &Config::fkey_bar},
    {U"mouse", &Config::mouse},
    {U"backup", &Config::backup},
    {U"cursor", &Config::cursor},
    {U"word_wrap", &Config::word_wrap},
    {U"syntax", &Config::syntax},
    {U"spell_check", &Config::spell_check},
    {U"spell_languages", &Config::spell_languages},
    {U"restore_session", &Config::restore_session},
    {U"autosave", &Config::autosave},
    {U"language", &Config::language},
    {U"autocorrect", &Config::autocorrect},
    {U"ruler", &Config::ruler},
    {U"filter", &Config::filter},
    {U"trash", &Config::trash},
    {U"folding", &Config::folding},
    {U"compare", &Config::compare},
    {U"calc_buttons", &Config::calc_buttons},
    {U"encryption", &Config::encryption},
    {U"journal", &Config::journal},
    {U"journal_exclude", &Config::journal_exclude},
    {U"reader_justify", &Config::reader_justify},
    {U"reader_width", &Config::reader_width, 24, 120},
    {U"reader_pages", &Config::reader_pages},
    {U"date_format", &Config::date_format},
};

template <typename... Cases>
struct Overloaded : Cases... {
    using Cases::operator()...;
};
template <typename... Cases>
Overloaded(Cases...) -> Overloaded<Cases...>;

void take(Config& config, const Setting& setting, const Json& value) {
    std::visit(Overloaded{
                   [&](bool Config::* member) {
                       if (const bool* flag = value.boolean()) {
                           config.*member = *flag;
                       }
                   },
                   [&](int Config::* member) {
                       if (const auto number = value.integer()) {
                           config.*member = static_cast<int>(
                               std::clamp<int64_t>(*number, setting.lowest, setting.highest));
                       }
                   },
                   [&](std::string Config::* member) {
                       if (const Text* text = value.string()) {
                           config.*member = unicode::to_utf8(*text);
                       }
                   },
                   [&](std::vector<std::string> Config::* member) {
                       if (const Json::Array* all = value.array()) {
                           (config.*member).clear();
                           for (const Json& item : *all) {
                               if (const Text* text = item.string()) {
                                   (config.*member).push_back(unicode::to_utf8(*text));
                               }
                           }
                       }
                   },
               },
               setting.member);
}

// A saved [line, column]
std::optional<Position> to_position(const Json* value) {
    const Json::Array* pair = value != nullptr ? value->array() : nullptr;
    if (pair == nullptr || pair->size() != 2 || !(*pair)[0].integer() || !(*pair)[1].integer()) {
        return std::nullopt;
    }
    static constexpr int64_t kFar = int64_t{1} << 40U;
    const auto index = [](const Json& number) {
        return static_cast<Index>(std::clamp<int64_t>(*number.integer(), 0, kFar));
    };
    return Position{index((*pair)[0]), index((*pair)[1])};
}

Json from_position(Position at) {
    return Json::Array{static_cast<int64_t>(at.row), static_cast<int64_t>(at.col)};
}

std::vector<Text> strings_in(const Json* value) {
    std::vector<Text> out;
    if (const Json::Array* all = value != nullptr ? value->array() : nullptr) {
        for (const Json& item : *all) {
            if (const Text* text = item.string()) {
                out.push_back(*text);
            }
        }
    }
    return out;
}

Json to_array(const std::vector<Text>& all) {
    return Json::Array(all.begin(), all.end());
}

void put_first(std::vector<Text>& all, const Text& value, size_t limit) {
    std::erase(all, value);
    all.insert(all.begin(), value);
    all.resize(std::min(all.size(), limit));
}

// The first list, then what only the second has
std::vector<Text> joined(std::vector<Text> first, const std::vector<Text>& second) {
    for (const Text& value : second) {
        if (std::find(first.begin(), first.end(), value) == first.end()) {
            first.push_back(value);
        }
    }
    return first;
}

Json* find_in(Json::Object& all, TextView key) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& item) { return item.first == key; });
    return it == all.end() ? nullptr : &it->second;
}

Text key_of(const std::filesystem::path& file) {
    return paths::to_text(paths::absolute(file));
}

}  // namespace

// ------------------------------------------------------------ files
namespace config {

std::filesystem::path folder() {
#ifdef _WIN32
    return paths::variable("APPDATA").value_or(paths::home()) / "ded";
#else
    return paths::variable("XDG_CONFIG_HOME").value_or(paths::home() / ".config") / "ded";
#endif
}

std::filesystem::path state_folder() {
#ifdef _WIN32
    const auto local = paths::variable("LOCALAPPDATA");
    return (local ? local : paths::variable("APPDATA")).value_or(paths::home()) / "ded";
#else
    return paths::variable("XDG_STATE_HOME").value_or(paths::home() / ".local" / "state") / "ded";
#endif
}

std::filesystem::path file(const char* name) {
    return folder() / name;
}

std::optional<std::string> problem(const char* name) {
    Bytes data;
    try {
        data = files::read(file(name)).data;
    } catch (const std::system_error&) {
        return std::nullopt;  // no file: nothing is wrong
    }
    try {
        return Json::parse(data).object() != nullptr ? std::nullopt : std::optional<std::string>("{ }");
    } catch (const Json::Error& error) {
        return error.what();
    }
}

Json load(const char* name) {
    try {
        Json value = Json::parse(files::read(file(name)).data);
        if (value.object() != nullptr) {
            return value;
        }
    } catch (const std::exception&) {  // NOLINT: no file, or a damaged one
    }
    return Json::Object();
}

void save(const char* name, const Json& value) {
    try {
        std::filesystem::create_directories(folder());
        files::store(file(name), value.dump(Json::Layout::lines));
    } catch (const std::system_error&) {  // NOLINT: see config.h
    }
}

std::vector<std::pair<std::string, std::string>> load_keys() {
    std::vector<std::pair<std::string, std::string>> keys;
    const Json data = load("keys.json");
    for (const auto& [key, value] : *data.object()) {
        if (value.string() != nullptr && !key.starts_with(U'_')) {
            keys.emplace_back(unicode::to_utf8(key), unicode::to_utf8(*value.string()));
        }
    }
    return keys;
}

}  // namespace config

// ------------------------------------------------------------ settings
Config Config::load() {
    return from_json(config::load("config.json"));
}

Config Config::from_json(const Json& data) {
    Config config;
    for (const Setting& setting : kSettings) {
        if (const Json* value = data.find(setting.key)) {
            take(config, setting, *value);
        }
    }
    return config;
}

Json Config::to_json() const {
    Json::Object out;
    for (const Setting& setting : kSettings) {
        out.emplace_back(setting.key,
                         std::visit(Overloaded{
                                        [&](bool Config::* member) { return Json(this->*member); },
                                        [&](int Config::* member) { return Json(this->*member); },
                                        [&](std::string Config::* member) {
                                            return Json(unicode::from_utf8(this->*member));
                                        },
                                        [&](std::vector<std::string> Config::* member) {
                                            Json::Array all;
                                            for (const std::string& item : this->*member) {
                                                all.emplace_back(unicode::from_utf8(item));
                                            }
                                            return Json(std::move(all));
                                        },
                                    },
                                    setting.member));
    }
    return out;
}

void Config::save() const {
    if (config::problem("config.json")) {  // do not throw away what was written by hand
        const auto file = config::file("config.json");
        auto aside = file;
        aside += ".bad";
        std::error_code ignored;
        std::filesystem::rename(file, aside, ignored);
    }
    config::save("config.json", to_json());
}

// ------------------------------------------------------------ state
void State::Dictionary::set(const Text& key, Json value, size_t limit) {
    std::erase_if(all, [&](const auto& item) { return item.first == key; });
    all.emplace_back(key, std::move(value));
    changed.insert(key);
    if (all.size() > limit) {
        all.erase(all.begin(), all.end() - static_cast<Index>(limit));
    }
}

void State::Dictionary::remove(const Text& key) {
    std::erase_if(all, [&](const auto& item) { return item.first == key; });
    changed.erase(key);
}

const Json* State::Dictionary::find(const Text& key) const {
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& item) { return item.first == key; });
    return it == all.end() ? nullptr : &it->second;
}

State State::load() {
    State state;
    state.read(config::load("state.json"));
    return state;
}

void State::read(const Json& data) {
    const auto object = [&](TextView key) {
        const Json* value = data.find(key);
        return value != nullptr && value->object() != nullptr ? *value->object() : Json::Object();
    };
    recent_ = strings_in(data.find(U"recent"));
    history_ = object(U"history");
    session_ = object(U"session");
    const Json* macro = data.find(U"macro");
    macro_ = macro != nullptr && macro->array() != nullptr ? *macro : Json(Json::Array());
    for (size_t i = 0; i < files_.size(); ++i) {
        files_[i] = {};
        files_[i].all = object(kFileKeys[i]);
        for (const auto& item : files_[i].all) {
            files_[i].before.insert(item.first);
        }
    }
    touched_.clear();
    added_.clear();
    session_changed_ = macro_changed_ = false;
}

void State::save() {
    merge(config::load("state.json"));
    config::save("state.json", Json::Object{{U"recent", to_array(recent_)},
                                            {U"positions", files_[kPositions].all},
                                            {U"history", history_},
                                            {U"session", session_},
                                            {U"bookmarks", files_[kBookmarks].all},
                                            {U"macro", macro_},
                                            {U"books", files_[kBooks].all}});
}

void State::merge(const Json& data) {
    if (data.object() == nullptr || data.object()->empty()) {
        return;  // no file yet or a damaged one: write all we have
    }
    const State mine = *this;
    read(data);
    recent_ = joined(mine.touched_, recent_);
    recent_.resize(std::min(recent_.size(), kMaxRecent));
    for (size_t i = 0; i < files_.size(); ++i) {
        Dictionary& theirs = files_[i];
        for (const Text& key : mine.files_[i].before) {
            if (mine.files_[i].find(key) == nullptr) {
                theirs.remove(key);
            }
        }
        for (const auto& [key, value] : mine.files_[i].all) {
            if (mine.files_[i].changed.contains(key)) {
                theirs.set(key, value, i == kBookmarks ? kNoLimit : kMaxPositions);
            }
        }
        theirs.changed.clear();
    }
    for (const auto& [key, values] : mine.added_) {
        auto all = joined(values, strings_in(find_in(history_, key)));
        all.resize(std::min(all.size(), kMaxHistory));
        if (Json* old = find_in(history_, key)) {
            *old = to_array(all);
        } else {
            history_.emplace_back(key, to_array(all));
        }
    }
    session_ = mine.session_changed_ ? mine.session_ : session_;
    macro_ = mine.macro_changed_ ? mine.macro_ : macro_;
}

std::vector<State::Path> State::recent() const {
    std::vector<Path> out;
    for (const Text& name : recent_) {
        out.push_back(paths::from_text(name));
    }
    return out;
}

void State::touch(const Path& file, std::optional<Position> cursor) {
    const Text key = key_of(file);
    put_first(recent_, key, kMaxRecent);
    put_first(touched_, key, kNoLimit);
    if (cursor) {
        files_[kPositions].set(key, from_position(*cursor), kMaxPositions);
    }
}

std::optional<Position> State::position(const Path& file) const {
    return to_position(files_[kPositions].find(key_of(file)));
}

Marks State::bookmarks(const Path& file) const {
    Marks marks;
    const Json* found = files_[kBookmarks].find(key_of(file));
    if (const Json::Array* all = found != nullptr ? found->array() : nullptr) {
        for (const Json& item : *all) {
            if (const auto row = item.integer(); row && *row >= 0) {
                marks.push_back(static_cast<Index>(*row));
            }
        }
    }
    std::sort(marks.begin(), marks.end());
    marks.erase(std::unique(marks.begin(), marks.end()), marks.end());
    return marks;
}

void State::set_bookmarks(const Path& file, const Marks& marks) {
    if (marks.empty()) {
        files_[kBookmarks].remove(key_of(file));
        return;
    }
    Json::Array all;
    for (const Index row : marks) {
        all.emplace_back(static_cast<int64_t>(row));
    }
    files_[kBookmarks].set(key_of(file), std::move(all), kNoLimit);
}

std::optional<Position> State::book_position(const Path& file) const {
    return to_position(files_[kBooks].find(key_of(file)));
}

void State::set_book_position(const Path& file, Position at) {
    files_[kBooks].set(key_of(file), from_position(at), kMaxPositions);
}

std::vector<Text> State::history(const char* key) const {
    const Text name = unicode::from_utf8(key);
    const auto mine = private_.find(name);
    const auto saved =
        std::find_if(history_.begin(), history_.end(), [&](const auto& item) { return item.first == name; });
    return joined(mine == private_.end() ? std::vector<Text>() : mine->second,
                  saved == history_.end() ? std::vector<Text>() : strings_in(&saved->second));
}

void State::add_history(const char* key, const Text& value, bool is_private) {
    if (value.empty()) {
        return;
    }
    const Text name = unicode::from_utf8(key);
    if (is_private) {
        put_first(private_[name], value, kNoLimit);
        return;
    }
    put_first(added_[name], value, kMaxHistory);
    std::vector<Text> all = strings_in(find_in(history_, name));
    put_first(all, value, kMaxHistory);
    if (Json* old = find_in(history_, name)) {
        *old = to_array(all);
    } else {
        history_.emplace_back(name, to_array(all));
    }
}

void State::set_session(Json session) {
    session_ = std::move(session);
    session_changed_ = true;
}

void State::set_macro(Json macro) {
    macro_ = std::move(macro);
    macro_changed_ = true;
}

}  // namespace ded
