// Spell checking with Hunspell.
//
// Dictionaries that are installed in the system (by LibreOffice, for example) are used first, then
// the ones inside the program: English, Russian and French.
#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "textutil.h"

namespace ded {

namespace spell {

struct Files {
    std::filesystem::path rules, words;  // .aff and .dic
};
// Where the dictionary of a language is. A built-in one is written into the folder of the user first.
std::optional<Files> find_dictionary(const std::string& language);

// Words of a line: letters, and "'" or "-" between them.
std::vector<textutil::Range> words_of(TextView line);

}  // namespace spell

class Speller {
  public:
    // Loading takes a moment and goes on in the background. own_words: a file, one word in a line.
    Speller(std::vector<std::string> languages, std::filesystem::path own_words);
    ~Speller();
    Speller(const Speller&) = delete;
    Speller& operator=(const Speller&) = delete;

    bool is_ready() const { return ready_.load(std::memory_order_acquire); }
    void wait();
    bool has_dictionaries() const { return is_ready() && !dictionaries_.empty(); }

    // Also true if the word cannot be checked: a short one, an abbreviation, no dictionary.
    bool is_correct(const Text& word);
    std::vector<Text> suggest(const Text& word);  // the best first
    std::vector<textutil::Range> mistakes(TextView line);

    void add(const Text& word);  // to the words of the user
    void ignore(const Text& word);

  private:
    class Dictionary;

    void load(const std::vector<std::string>& languages);
    std::vector<Dictionary*> dictionaries_for(TextView word) const;
    bool check(const Text& word);

    std::filesystem::path own_file_;
    std::set<Text> known_;  // own words and ignored ones, in small letters
    std::vector<std::unique_ptr<Dictionary>> dictionaries_;
    std::unordered_map<Text, bool> checked_;
    std::atomic<bool> ready_ = false;
    std::atomic<bool> stopped_ = false;
    std::thread loader_;
};

}  // namespace ded
