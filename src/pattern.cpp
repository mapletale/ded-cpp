#include "pattern.h"

#define PCRE2_CODE_UNIT_WIDTH 32
#include <pcre2.h>

#include <array>
#include <new>
#include <string>

#include "i18n.h"
#include "unicode.h"

namespace ded {

struct CompiledPattern {
    explicit CompiledPattern(pcre2_code* compiled) : code(compiled) {}
    CompiledPattern(const CompiledPattern&) = delete;
    CompiledPattern& operator=(const CompiledPattern&) = delete;
    ~CompiledPattern() { pcre2_code_free(code); }
    pcre2_code* code;
};

namespace {

// Against expressions that would run for years, such as (a+)+b
constexpr uint32_t kMatchLimit = 5'000'000;

PCRE2_SPTR to_pcre(TextView text) {
    static constexpr char32_t kNothing = 0;
    return reinterpret_cast<PCRE2_SPTR>(text.data() != nullptr ? text.data() : &kNothing);
}

std::string message_of(int code) {
    std::array<PCRE2_UCHAR, 256> text{};
    pcre2_get_error_message(code, text.data(), text.size());
    std::string out;
    for (const PCRE2_UCHAR ch : text) {
        if (ch == 0) {
            break;
        }
        out.push_back(static_cast<char>(ch));
    }
    return out;
}

bool is_ascii_word(char32_t ch) {
    return ch < 0x80 && unicode::is_word(ch);
}

Text escape(TextView text) {
    Text out;
    for (const char32_t ch : text) {
        if (ch < 0x80 && !is_ascii_word(ch) && ch != 0) {
            out.push_back(U'\\');
        }
        out.push_back(ch);
    }
    return out;
}

}  // namespace

Pattern::Pattern(TextView query, PatternOptions options) {
    Text source = options.regex ? Text(query) : escape(query);
    if (options.whole_word) {
        source = U"(?<![\\p{L}\\p{N}_])(?:" + source + U")(?![\\p{L}\\p{N}_])";
    }
    const std::unique_ptr<pcre2_compile_context, decltype(&pcre2_compile_context_free)> context(
        pcre2_compile_context_create(nullptr), &pcre2_compile_context_free);
    if (!context) {
        throw std::bad_alloc();
    }
    pcre2_set_newline(context.get(), PCRE2_NEWLINE_LF);
    // Not PCRE2_UTF: a text may have bytes that are not characters (see bytes.h). Without it every
    // code point is allowed, and PCRE2_UCP still knows the letters of all alphabets.
    const uint32_t flags = PCRE2_UCP | PCRE2_DOLLAR_ENDONLY | PCRE2_NEVER_BACKSLASH_C |
                           (options.match_case ? 0U : PCRE2_CASELESS);
    int error = 0;
    PCRE2_SIZE where = 0;
    pcre2_code* code = pcre2_compile(to_pcre(source), source.size(), flags, &error, &where, context.get());
    if (code == nullptr) {
        throw Error(message_of(error));
    }
    code_ = std::make_shared<const CompiledPattern>(code);
    pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);  // only faster; not every system allows it
}

std::optional<Pattern::Match> Pattern::run(TextView text, Index from, unsigned options) const {
    if (from > std::ssize(text)) {
        return std::nullopt;
    }
    const std::unique_ptr<pcre2_match_context, decltype(&pcre2_match_context_free)> context(
        pcre2_match_context_create(nullptr), &pcre2_match_context_free);
    const std::unique_ptr<pcre2_match_data, decltype(&pcre2_match_data_free)> data(
        pcre2_match_data_create_from_pattern(code_->code, nullptr), &pcre2_match_data_free);
    if (!context || !data) {
        throw std::bad_alloc();
    }
    pcre2_set_match_limit(context.get(), kMatchLimit);
    const int result = pcre2_match(code_->code, to_pcre(text), text.size(), static_cast<PCRE2_SIZE>(from),
                                   options, data.get(), context.get());
    if (result == PCRE2_ERROR_NOMATCH) {
        return std::nullopt;
    }
    if (result < 0) {
        throw Error(result == PCRE2_ERROR_MATCHLIMIT || result == PCRE2_ERROR_DEPTHLIMIT ||
                            result == PCRE2_ERROR_HEAPLIMIT || result == PCRE2_ERROR_JIT_STACKLIMIT
                        ? std::string(tr("The search takes too long. Try a simpler expression."))
                        : message_of(result));
    }
    const PCRE2_SIZE* offsets = pcre2_get_ovector_pointer(data.get());
    Match match;
    for (int i = 0; i <= group_count(); ++i) {
        const bool found = i < result && offsets[2 * i] != PCRE2_UNSET;
        match.groups.push_back(found ? textutil::Range{static_cast<Index>(offsets[2 * i]),
                                                       static_cast<Index>(offsets[2 * i + 1])}
                                     : textutil::Range{-1, -1});
    }
    match.begin = match.groups[0].begin;
    match.end = match.groups[0].end;
    if (match.begin > match.end) {  // \K inside "look ahead"
        return std::nullopt;
    }
    return match;
}

std::optional<Pattern::Match> Pattern::search(TextView text, Index from) const {
    return run(text, from, 0);
}

std::optional<Pattern::Match> Pattern::match_at(TextView text, Index at) const {
    return run(text, at, PCRE2_ANCHORED);
}

std::vector<Pattern::Match> Pattern::find_all(TextView text, Index from) const {
    std::vector<Match> out;
    unsigned options = 0;
    while (auto match = run(text, from, options)) {
        if (match->end < from) {
            break;
        }
        // After an empty match the next one must not be empty at the same place
        options = match->begin == match->end ? PCRE2_NOTEMPTY_ATSTART : 0;
        from = match->end;
        out.push_back(std::move(*match));
    }
    return out;
}

int Pattern::group_count() const {
    uint32_t count = 0;
    pcre2_pattern_info(code_->code, PCRE2_INFO_CAPTURECOUNT, &count);
    return static_cast<int>(count);
}

int Pattern::group_number(TextView name) const {
    const Text ended(name);
    const int number =
        pcre2_substring_number_from_name(code_->code, reinterpret_cast<PCRE2_SPTR>(ended.c_str()));
    return number > 0 ? number : -1;
}

Replacement::Replacement(TextView text, const Pattern& pattern, bool regex) {
    if (!regex) {
        parts_.push_back({Text(text), -1});
        return;
    }
    const auto bad = [] { throw Pattern::Error(tr("The replacement has a wrong \\ sequence")); };
    const auto digit = [&](size_t i) { return i < text.size() && text[i] >= U'0' && text[i] <= U'9'; };
    const auto add_group = [&](int number) {
        if (number < 0 || number > pattern.group_count()) {
            throw Pattern::Error(tr("The replacement names a group that does not exist"));
        }
        parts_.push_back({{}, number});
    };
    Text plain;
    const auto flush = [&] {
        if (!plain.empty()) {
            parts_.push_back({std::move(plain), -1});
            plain.clear();
        }
    };
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != U'\\') {
            plain.push_back(text[i]);
            continue;
        }
        if (++i == text.size()) {
            bad();
        }
        const char32_t ch = text[i];
        if (ch >= U'1' && ch <= U'9') {
            int number = static_cast<int>(ch - U'0');
            if (digit(i + 1)) {
                number = number * 10 + static_cast<int>(text[++i] - U'0');
            }
            flush();
            add_group(number);
        } else if (ch == U'g') {
            const size_t end = text.find(U'>', i);
            if (i + 1 >= text.size() || text[i + 1] != U'<' || end == TextView::npos || end == i + 2) {
                bad();
            }
            const TextView name = text.substr(i + 2, end - i - 2);
            int number = 0;
            for (const char32_t c : name) {
                number = c >= U'0' && c <= U'9' && number >= 0 && number < 1000
                             ? number * 10 + static_cast<int>(c - U'0')
                             : -1;
            }
            flush();
            add_group(number >= 0 ? number : pattern.group_number(name));
            i = end;
        } else if (ch == U'n') {
            plain.push_back(U'\n');
        } else if (ch == U't') {
            plain.push_back(U'\t');
        } else if (ch == U'\\') {
            plain.push_back(U'\\');
        } else if (is_ascii_word(ch) && ch != U'_') {
            bad();
        } else {
            plain.push_back(U'\\');
            plain.push_back(ch);
        }
    }
    flush();
}

Text Replacement::expand(TextView line, const Pattern::Match& match) const {
    Text out;
    for (const Part& part : parts_) {
        if (part.group < 0) {
            out += part.text;
        } else if (const auto& range = match.groups.at(static_cast<size_t>(part.group)); range.begin >= 0) {
            out +=
                line.substr(static_cast<size_t>(range.begin), static_cast<size_t>(range.end - range.begin));
        }
    }
    return out;
}

}  // namespace ded
