#include "spell.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <hunspell/hunspell.hxx>

#include "embedded.h"
#include "encodings.h"
#include "file_store.h"
#include "gzip.h"
#include "paths.h"
#include "unicode.h"

namespace ded {
namespace {

namespace fs = std::filesystem;

constexpr size_t kMostSuggestions = 8;
constexpr auto kSuggestTime = std::chrono::seconds(2);
constexpr size_t kRemembered = 50'000;  // words

bool is_cyrillic(char32_t ch) {
    return (ch >= U'а' && ch <= U'я') || (ch >= U'А' && ch <= U'Я') || ch == U'ё' || ch == U'Ё';
}
bool is_latin(char32_t ch) {
    return (ch >= U'a' && ch <= U'z') || (ch >= U'A' && ch <= U'Z') || (ch >= U'À' && ch <= U'ÿ');
}
bool has(TextView word, bool (*kind)(char32_t)) {
    return std::any_of(word.begin(), word.end(), kind);
}

bool is_part_of_word(char32_t ch) {
    return ch != U'_' && unicode::is_word(ch) && !unicode::is_digit(ch);
}

bool is_number(char32_t ch) {  // also "₂"
    return unicode::is_digit(ch) || unicode::is_other_number(ch);
}

// There are capital letters and no small ones.
bool is_upper(TextView word) {
    return has(word, unicode::is_upper) && !has(word, unicode::is_lower);
}

std::vector<const char*> names_in_system(const std::string& language) {
    if (language == "ru") {
        return {"ru_RU", "ru"};
    }
    if (language == "en") {
        return {"en_US", "en_GB", "en"};
    }
    return {"fr_FR", "fr"};
}

std::vector<fs::path> folders_of_system() {
    return {"/usr/share/hunspell",
            "/usr/share/myspell",
            "/usr/share/myspell/dicts",
            "/usr/local/share/hunspell",
            "/opt/homebrew/share/hunspell",
            "/Library/Spelling",
            paths::home() / "Library" / "Spelling",
            "/usr/lib/libreoffice/share/extensions"};
}

fs::path data_folder() {
#ifdef _WIN32
    const fs::path base = paths::variable("LOCALAPPDATA").value_or(paths::home());
#else
    const fs::path base = paths::variable("XDG_DATA_HOME").value_or(paths::home() / ".local" / "share");
#endif
    return base / "ded" / "dict";
}

bool is_there(const spell::Files& files) {
    std::error_code error;
    return fs::is_regular_file(files.rules, error) && fs::is_regular_file(files.words, error);
}

// Hunspell opens files by their names, so the built-in ones have to be on the disk.
bool write_builtin(const std::string& name, const fs::path& file) {
    const auto all = embedded::files();
    const auto found =
        std::find_if(all.begin(), all.end(), [&](const embedded::File& one) { return one.name == name; });
    if (found == all.end()) {
        return false;
    }
    try {
        if (files::stamp(file) && gzip::is_content(found->data, files::read(file).data)) {
            return true;
        }
        const std::optional<Bytes> content = gzip::unpack(found->data);
        if (!content) {
            return false;
        }
        fs::create_directories(file.parent_path());
        files::write_private(file, *content);
        return true;
    } catch (const std::system_error&) {
        return false;
    }
}

// The name of a file the way Hunspell wants it
std::string name_for_hunspell(const fs::path& file) {
#ifdef _WIN32
    const std::u8string name = fs::absolute(file).make_preferred().u8string();
    return "\\\\?\\" + std::string(name.begin(), name.end());
#else
    return file.string();
#endif
}

}  // namespace

namespace spell {

std::optional<Files> find_dictionary(const std::string& language) {
    for (const fs::path& folder : folders_of_system()) {
        for (const std::string name : names_in_system(language)) {
            const Files files{folder / (name + ".aff"), folder / (name + ".dic")};
            if (is_there(files)) {
                return files;
            }
        }
    }
    const Files files{data_folder() / (language + ".aff"), data_folder() / (language + ".dic")};
    if (write_builtin(language + ".aff.gz", files.rules) &&
        write_builtin(language + ".dic.gz", files.words)) {
        return files;
    }
    return std::nullopt;
}

std::vector<textutil::Range> words_of(TextView line) {
    std::vector<textutil::Range> out;
    const Index size = std::ssize(line);
    const auto is_part = [&](Index i) { return i < size && is_part_of_word(line[static_cast<size_t>(i)]); };
    for (Index i = 0; i < size; ++i) {
        if (!is_part(i)) {
            continue;
        }
        const Index begin = i;
        while (is_part(i) ||
               (i < size && TextView(U"'’-").find(line[static_cast<size_t>(i)]) != TextView::npos &&
                is_part(i + 1))) {
            ++i;
        }
        out.push_back({begin, i});
    }
    return out;
}

}  // namespace spell

// ------------------------------------------------------------ one dictionary
class Speller::Dictionary {
  public:
    Dictionary(const spell::Files& files, bool cyrillic)
        : is_cyrillic(cyrillic),
          hunspell_(name_for_hunspell(files.rules).c_str(), name_for_hunspell(files.words).c_str()),
          encoding_(encodings::from_name(hunspell_.get_dict_encoding())) {}

    bool is_usable() const { return encoding_.has_value(); }

    bool knows(const Text& word) {
        const std::optional<Bytes> bytes = encode(word);
        return bytes && hunspell_.spell(*bytes);
    }
    std::vector<Text> suggest(const Text& word) {
        std::vector<Text> out;
        if (const std::optional<Bytes> bytes = encode(word)) {
            for (const std::string& suggestion : hunspell_.suggest(*bytes)) {
                out.push_back(encodings::decode(suggestion, *encoding_));
            }
        }
        return out;
    }

    const bool is_cyrillic;

  private:
    std::optional<Bytes> encode(const Text& word) const {
        try {
            return encodings::encode(word, *encoding_);
        } catch (const encodings::CannotEncode&) {
            return std::nullopt;  // no word of this language
        }
    }

    Hunspell hunspell_;
    std::optional<Encoding> encoding_;
};

// ------------------------------------------------------------ all of them
Speller::Speller(std::vector<std::string> languages, fs::path own_words) : own_file_(std::move(own_words)) {
    try {
        if (files::stamp(own_file_)) {
            for (const Text& line :
                 textutil::split_lines(encodings::decode(files::read(own_file_).data, Encoding::utf8_bom))) {
                if (const TextView word = textutil::strip(line); !word.empty()) {
                    known_.insert(unicode::lower(word));
                }
            }
        }
    } catch (const std::system_error&) {
        // Checking goes on without them.
    }
    loader_ = std::thread([this, languages = std::move(languages)] { load(languages); });
}

Speller::~Speller() {
    stopped_ = true;
    wait();
}

void Speller::wait() {
    if (loader_.joinable()) {
        loader_.join();
    }
}

void Speller::load(const std::vector<std::string>& languages) {
    for (const std::string& language : languages) {
        if (stopped_) {
            return;
        }
        try {
            if (const auto files = spell::find_dictionary(language)) {
                auto dictionary = std::make_unique<Dictionary>(*files, language == "ru");
                if (dictionary->is_usable()) {
                    dictionaries_.push_back(std::move(dictionary));
                }
            }
        } catch (const std::exception&) {
            // A dictionary that cannot be read must not end the program.
        }
    }
    ready_.store(true, std::memory_order_release);
}

std::vector<Speller::Dictionary*> Speller::dictionaries_for(TextView word) const {
    const bool cyrillic = has(word, is_cyrillic);
    std::vector<Dictionary*> out;
    if (cyrillic || has(word, is_latin)) {
        for (const auto& dictionary : dictionaries_) {
            if (dictionary->is_cyrillic == cyrillic) {
                out.push_back(dictionary.get());
            }
        }
    }
    return out;
}

bool Speller::is_correct(const Text& word) {
    if (!is_ready()) {
        return true;
    }
    if (const auto found = checked_.find(word); found != checked_.end()) {
        return found->second;
    }
    const bool correct = check(word);
    if (checked_.size() >= kRemembered) {
        checked_.clear();
    }
    checked_.emplace(word, correct);
    return correct;
}

bool Speller::check(const Text& word) {
    if (word.size() < 2 || is_upper(word) || has(word, is_number) || known_.contains(unicode::lower(word)) ||
        (has(word, is_cyrillic) && has(word, is_latin))) {
        return true;
    }
    const std::vector<Dictionary*> dictionaries = dictionaries_for(word);
    if (dictionaries.empty()) {
        return true;
    }
    Text plain = word;
    std::replace(plain.begin(), plain.end(), U'’', U'\'');
    if (std::any_of(dictionaries.begin(), dictionaries.end(),
                    [&](Dictionary* dictionary) { return dictionary->knows(plain); })) {
        return true;
    }
    if (plain.find(U'-') == Text::npos) {
        return false;
    }
    for (size_t begin = 0; begin < plain.size();) {  // "red-green": each part
        const size_t end = std::min(plain.find(U'-', begin), plain.size());
        if (end > begin && !check(plain.substr(begin, end - begin))) {
            return false;
        }
        begin = end + 1;
    }
    return true;
}

std::vector<Text> Speller::suggest(const Text& word) {
    std::vector<Text> out;
    if (!is_ready()) {
        return out;
    }
    const auto start = std::chrono::steady_clock::now();
    for (Dictionary* dictionary : dictionaries_for(word)) {
        for (Text& suggestion : dictionary->suggest(word)) {
            if (out.size() < kMostSuggestions && std::find(out.begin(), out.end(), suggestion) == out.end()) {
                out.push_back(std::move(suggestion));
            }
        }
        if (std::chrono::steady_clock::now() - start > kSuggestTime) {
            break;
        }
    }
    return out;
}

std::vector<textutil::Range> Speller::mistakes(TextView line) {
    std::vector<textutil::Range> out;
    if (has_dictionaries()) {
        for (const textutil::Range& word : spell::words_of(line)) {
            if (!is_correct(Text(line.substr(static_cast<size_t>(word.begin),
                                             static_cast<size_t>(word.end - word.begin))))) {
                out.push_back(word);
            }
        }
    }
    return out;
}

void Speller::add(const Text& word) {
    const Text small = unicode::lower(word);
    known_.insert(small);
    checked_.clear();
    try {
        fs::create_directories(own_file_.parent_path());
        Bytes content = files::stamp(own_file_) ? files::read(own_file_).data : Bytes();
        if (!content.empty() && content.back() != '\n') {
            content += '\n';
        }
        files::store(own_file_, content + unicode::to_utf8(small) + '\n');
    } catch (const std::system_error&) {
        // The word is known until the program ends.
    }
}

void Speller::ignore(const Text& word) {
    known_.insert(unicode::lower(word));
    checked_.clear();
}

}  // namespace ded
