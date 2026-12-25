// Simple line-by-line syntax highlighting, and what kind of text a file holds.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include "textutil.h"
#include "themes.h"

namespace ded {

enum class Language : uint8_t { python, shell, c, json, ini, yaml, markdown, html, sql };
inline constexpr int kLanguageCount = 9;

namespace syntax {

const char* name_of(Language language);  // "C/C++/JS"

// notes.txt.age is an encrypted notes.txt.
std::filesystem::path without_age(const std::filesystem::path& file);

// By the name of the file, or by "#!" in the first line. Nothing for ordinary text.
std::optional<Language> detect(const std::filesystem::path& file, TextView first_line);

// May the file be text for people? AutoCorrect must not bend quotes in a program, a table or a
// settings file only because its type is not known here.
bool is_prose(const std::filesystem::path& file);

struct Piece {
    Index begin, end;
    Syntax kind;
    bool operator==(const Piece&) const = default;
};

// Remembers the lines that are on the screen, so drawing them again takes no time.
class Highlighter {
  public:
    const std::vector<Piece>& highlight(TextView line, Language language);

  private:
    std::unordered_map<Text, std::vector<Piece>> known_;
};

}  // namespace syntax
}  // namespace ded
