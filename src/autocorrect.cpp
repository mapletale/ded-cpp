#include "autocorrect.h"

#include <algorithm>

#include "config.h"
#include "file_store.h"
#include "unicode.h"

namespace ded {
namespace {

// clang-format off
constexpr std::pair<TextView, TextView> kTypos[] = {
    {U"teh", U"the"},
    {U"hte", U"the"},
    {U"adn", U"and"},
    {U"taht", U"that"},
    {U"wiht", U"with"},
    {U"recieve", U"receive"},
    {U"beleive", U"believe"},
    {U"seperate", U"separate"},
    {U"occured", U"occurred"},
    {U"untill", U"until"},
    {U"wich", U"which"},
    {U"becuase", U"because"},
    {U"definately", U"definitely"},
    {U"alot", U"a lot"},
    {U"accomodate", U"accommodate"},
    {U"thier", U"their"},
    {U"freind", U"friend"},
    {U"goverment", U"government"},
    {U"tommorow", U"tomorrow"},
    {U"tomorow", U"tomorrow"},
    {U"enviroment", U"environment"},
    {U"existance", U"existence"},
    {U"neccessary", U"necessary"},
    {U"necesary", U"necessary"},
    {U"publically", U"publicly"},
    {U"truely", U"truly"},
    {U"wierd", U"weird"},
    {U"dont", U"don't"},
    {U"doesnt", U"doesn't"},
    {U"didnt", U"didn't"},
    {U"isnt", U"isn't"},
    {U"wasnt", U"wasn't"},
    {U"couldnt", U"couldn't"},
    {U"shouldnt", U"shouldn't"},
    {U"wouldnt", U"wouldn't"},
    {U"havent", U"haven't"},
    {U"i", U"I"},
    {U"сдесь", U"здесь"},
    {U"извените", U"извините"},
    {U"вообщем", U"в общем"},
    {U"вобщем", U"в общем"},
    {U"впринципе", U"в принципе"},
    {U"зделать", U"сделать"},
    {U"зделал", U"сделал"},
    {U"чуствовать", U"чувствовать"},
    {U"чуство", U"чувство"},
    {U"учавствовать", U"участвовать"},
    {U"агенство", U"агентство"},
    {U"расчитать", U"рассчитать"},
    {U"будующий", U"будущий"},
    {U"будующем", U"будущем"},
    {U"тоесть", U"то есть"},
    {U"незнаю", U"не знаю"},
    {U"немогу", U"не могу"},
    {U"нехочу", U"не хочу"},
    {U"координально", U"кардинально"},
    {U"прийдти", U"прийти"},
    {U"подскользнуться", U"поскользнуться"},
    {U"экспрессо", U"эспрессо"},
    {U"щитаю", U"считаю"},
    {U"parmis", U"parmi"},
    {U"malgrés", U"malgré"},
    {U"appeller", U"appeler"},
    {U"dévelopement", U"développement"},
};

// Abbreviations whose period does not end a sentence
constexpr TextView kAbbreviations[] = {
    U"cf", U"dr", U"e.g", U"env", U"etc", U"fig", U"i.e", U"m", U"mlle", U"mme", U"mr", U"mrs", U"ms", U"p", U"st", U"vs", U"акад", U"г", U"гг", U"д", U"др", U"и.о", U"им", U"коп", U"млн", U"млрд", U"пр", U"проф", U"руб", U"см", U"стр", U"т.д", U"т.е", U"т.к", U"т.н", U"т.п", U"тыс", U"ул",
};
// clang-format on

constexpr TextView kTriggers = U" .,;:!?)]}»";
constexpr TextView kBeforeOpening = U" \t([{«„“‘-—–/";

bool contains(TextView set, char32_t ch) {
    return set.find(ch) != TextView::npos;
}

bool is_letter_or_digit(char32_t ch) {
    return unicode::is_word(ch) && ch != U'_';
}

// Replace a part of the current line as a step of undo of its own.
void replace(Document& doc, Index begin, Index end, const Text& text) {
    const Position cursor = doc.cursor();
    doc.buffer.close_group();
    doc.replace_range({cursor.row, begin}, {cursor.row, end}, text);
    const Index change = std::ssize(text) - (end - begin);
    doc.set_cursor({cursor.row, cursor.col >= end ? cursor.col + change : cursor.col});
    doc.buffer.close_group();
}

}  // namespace

std::filesystem::path AutoCorrect::file() {
    return config::file("autocorrect.txt");
}

void AutoCorrect::load() {
    table_.clear();
    for (const auto& [wrong, right] : kTypos) {
        table_.emplace(wrong, right);
    }
    Text text;
    try {
        text = unicode::from_utf8(files::read(file()).data);
    } catch (const std::system_error&) {  // there is no such file
        return;
    }
    if (text.starts_with(U'\uFEFF')) {
        text.erase(0, 1);
    }
    for (Text line : textutil::split_lines(text)) {
        if (line.ends_with(U'\r')) {
            line.pop_back();
        }
        const Text content(textutil::strip(line));
        const size_t middle = line.find(line.find(U'\t') != Text::npos ? U'\t' : U'=');
        if (content.empty() || content.starts_with(U'#') || middle == Text::npos) {
            continue;
        }
        const TextView wrong = textutil::strip(TextView(line).substr(0, middle));
        if (!wrong.empty()) {
            table_[unicode::lower(wrong)] = Text(textutil::strip(TextView(line).substr(middle + 1)));
        }
    }
}

// Is the last letter before the cursor, in this line and the two above it, Cyrillic?
bool AutoCorrect::is_cyrillic_around(const Document& doc) const {
    const auto [row, col] = doc.cursor();
    for (Index r = row; r >= 0 && r > row - 3; --r) {
        const Text& line = doc.buffer.line(r);
        for (Index i = r == row ? col : std::ssize(line); i > 0; --i) {
            const char32_t ch = line[static_cast<size_t>(i) - 1];
            if (unicode::is_letter(ch)) {
                return ch >= 0x400 && ch <= 0x4FF;
            }
        }
    }
    return language == "ru";
}

char32_t AutoCorrect::capitalize(const Document& doc, char32_t ch) const {
    if (!unicode::is_letter(ch) || !unicode::is_lower(ch)) {
        return ch;
    }
    const auto [row, col] = doc.cursor();
    const TextView before = TextView(doc.line()).substr(0, static_cast<size_t>(col));
    const char32_t capital = unicode::to_upper(ch);
    const auto ends_sentence = [](TextView text) { return contains(U".!?", text.back()); };
    if (textutil::is_blank(before)) {
        if (row == 0) {
            return capital;
        }
        const Text& previous = doc.buffer.line(row - 1);
        const TextView above = TextView(previous).substr(
            0, static_cast<size_t>(
                   std::find_if_not(previous.rbegin(), previous.rend(), unicode::is_space).base() -
                   previous.begin()));
        return above.empty() || ends_sentence(above) ? capital : ch;
    }
    if (!unicode::is_space(before.back())) {
        return ch;
    }
    TextView sentence = before;
    while (unicode::is_space(sentence.back())) {
        sentence.remove_suffix(1);
    }
    if (!ends_sentence(sentence)) {
        return ch;
    }
    if (sentence.ends_with(U'.') && !sentence.ends_with(U"..")) {
        TextView word = sentence.substr(0, sentence.size() - 1);
        while (!word.empty() && unicode::is_space(word.back())) {
            word.remove_suffix(1);
        }
        const auto space = std::find_if(word.rbegin(), word.rend(), unicode::is_space);
        word.remove_prefix(static_cast<size_t>(space.base() - word.begin()));
        while (!word.empty() && contains(U"([{«\"'“„", word.front())) {
            word.remove_prefix(1);
        }
        const Text lower = unicode::lower(word);
        if ((word.size() == 1 && unicode::is_letter(word[0])) ||
            std::find(std::begin(kAbbreviations), std::end(kAbbreviations), lower) !=
                std::end(kAbbreviations)) {
            return ch;
        }
    }
    return capital;
}

void AutoCorrect::after_type(Document& doc, char32_t ch) const {
    const Text& line = doc.line();
    const Index col = doc.cursor().col;
    if (col == 0 || line[static_cast<size_t>(col) - 1] != ch) {
        return;
    }
    if (ch == U'"' || ch == U'\'') {
        const bool opening = contains(kBeforeOpening, col >= 2 ? line[static_cast<size_t>(col) - 2] : U' ');
        const TextView quotes = ch == U'\''                                   ? U"‘’"
                                : is_cyrillic_around(doc) || language == "fr" ? U"«»"
                                                                              : U"“”";
        replace(doc, col - 1, col, Text(1, quotes[opening ? 0 : 1]));
    } else if (contains(kTriggers, ch) && !(ch == U' ' && make_dash(doc))) {
        fix_word(doc, col - 1);
    }
}

bool AutoCorrect::make_dash(Document& doc) {
    const Index col = doc.cursor().col;
    const TextView before = TextView(doc.line()).substr(0, static_cast<size_t>(col) - 1);
    const size_t size = before.size();
    if (before.ends_with(U"--") && (size == 2 || before[size - 3] != U'-')) {
        replace(doc, col - 3, col - 1, U"—");
        return true;
    }
    if (before.ends_with(U" -") && size >= 3 && !unicode::is_space(before[size - 3])) {
        replace(doc, col - 2, col - 1, U"—");
        return true;
    }
    return false;
}

bool AutoCorrect::fix_word(Document& doc, Index end) const {
    const TextView line = doc.line();
    const auto last = static_cast<size_t>(end);
    size_t start = last;
    while (start > 0 && is_letter_or_digit(line[start - 1])) {
        --start;
    }
    const TextView word = line.substr(start, last - start);
    if (word.empty() || (start > 0 && contains(U"'’-/\\.@", line[start - 1])) ||
        (last < line.size() && contains(U"'’", line[last]))) {
        return false;
    }
    if (word == U"i" && last < line.size() && contains(U".)", line[last])) {
        return false;  // "i.e.", "i)"
    }
    const Text lower = unicode::lower(word);
    const auto found = table_.find(lower);
    if (found == table_.end() || found->second == word) {
        return false;
    }
    Text right = found->second;
    if (lower != U"i") {
        if (word.size() > 1 && unicode::upper(word) == word && lower != word) {
            right = unicode::upper(right);
        } else if (unicode::is_upper(word[0]) && !right.empty()) {
            right = unicode::upper(right.substr(0, 1)) + right.substr(1);
        }
    }
    replace(doc, static_cast<Index>(start), end, right);
    return true;
}

}  // namespace ded
