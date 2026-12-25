// AutoCorrect while typing, as in Word: dashes, «guillemets», typos, capital letters.
//
// Each correction is a step of undo of its own, so Ctrl+Z right after it brings back what was typed.
#pragma once

#include <filesystem>
#include <map>
#include <string>

#include "document.h"

namespace ded {

class AutoCorrect {
  public:
    // Lines "typo=correction", or with a tab between them.
    static std::filesystem::path file();  // of the person: autocorrect.txt
    // Read the file again. The language of the menu decides about quotes where the text does not.
    void load();
    std::string language = "en";

    // The character to type: a capital at the start of a sentence.
    char32_t capitalize(const Document& doc, char32_t ch) const;
    // Call it after the character is typed.
    void after_type(Document& doc, char32_t ch) const;
    // Correct the word that ends at the column of the current line.
    bool fix_word(Document& doc, Index end) const;

  private:
    bool is_cyrillic_around(const Document& doc) const;
    static bool make_dash(Document& doc);

    std::map<Text, Text> table_;  // small letters -> correction
};

}  // namespace ded
