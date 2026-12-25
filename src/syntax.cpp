#include "syntax.h"

#include <algorithm>
#include <array>

#include "paths.h"
#include "pattern.h"
#include "unicode.h"

namespace ded::syntax {
namespace {

using std::filesystem::path;

constexpr size_t kLongestLine = 5000;

struct Rule {
    Syntax kind;
    TextView pattern;
};
#include "syntax_rules.inc"

constexpr std::span<const Rule> kRules[] = {kPythonRules, kShellRules,    kCRules,    kJsonRules, kIniRules,
                                            kYamlRules,   kMarkdownRules, kHtmlRules, kSqlRules};
constexpr const char* kNames[] = {"Python", "Shell",    "C/C++/JS", "JSON", "INI/TOML",
                                  "YAML",   "Markdown", "HTML/XML", "SQL"};
static_assert(std::size(kRules) == kLanguageCount && std::size(kNames) == kLanguageCount);

constexpr std::pair<std::string_view, Language> kExtensions[] = {
    {".py", Language::python},
    {".pyw", Language::python},
    {".sh", Language::shell},
    {".bash", Language::shell},
    {".zsh", Language::shell},
    {".c", Language::c},
    {".h", Language::c},
    {".cpp", Language::c},
    {".hpp", Language::c},
    {".cc", Language::c},
    {".cs", Language::c},
    {".java", Language::c},
    {".js", Language::c},
    {".mjs", Language::c},
    {".ts", Language::c},
    {".tsx", Language::c},
    {".jsx", Language::c},
    {".go", Language::c},
    {".rs", Language::c},
    {".php", Language::c},
    {".kt", Language::c},
    {".swift", Language::c},
    {".css", Language::c},
    {".scss", Language::c},
    {".json", Language::json},
    {".ini", Language::ini},
    {".cfg", Language::ini},
    {".conf", Language::ini},
    {".toml", Language::ini},
    {".properties", Language::ini},
    {".desktop", Language::ini},
    {".service", Language::ini},
    {".env", Language::ini},
    {".yaml", Language::yaml},
    {".yml", Language::yaml},
    {".md", Language::markdown},
    {".markdown", Language::markdown},
    {".html", Language::html},
    {".htm", Language::html},
    {".xml", Language::html},
    {".svg", Language::html},
    {".vue", Language::html},
    {".sql", Language::sql},
};

// Names without an extension that belong to programs, not to people
constexpr std::string_view kNotProse[] = {
    "authorized_keys", "cmakelists", "config",   "crontab",     "fstab",      "gemfile",
    "gnumakefile",     "group",      "hosts",    "jenkinsfile", "justfile",   "known_hosts",
    "passwd",          "procfile",   "rakefile", "sudoers",     "vagrantfile"};

Pattern compile(std::span<const Rule> rules) {
    Text source;
    for (const Rule& rule : rules) {
        source += (source.empty() ? U"(" : U"|(") + Text(rule.pattern) + U")";
    }
    return {source, {.match_case = true, .whole_word = false, .regex = true}};
}

const Pattern& pattern_of(Language language) {
    static std::array<std::optional<Pattern>, kLanguageCount> compiled;
    const auto i = static_cast<size_t>(language);
    if (!compiled[i]) {
        compiled[i] = compile(kRules[i]);
    }
    return *compiled[i];
}

std::string lower_name(const path& name) {
    return unicode::to_utf8(unicode::lower(paths::to_text(name)));
}

}  // namespace

const char* name_of(Language language) {
    return kNames[static_cast<size_t>(language)];
}

path without_age(const path& file) {
    return lower_name(file.extension()) == ".age" ? path(file).replace_extension() : file;
}

std::optional<Language> detect(const path& file, TextView first_line) {
    const path base = without_age(file).filename();
    const std::string name = lower_name(base);
    for (const std::string_view shell :
         {"makefile", "dockerfile", ".bashrc", ".profile", ".zshrc", ".bash_profile"}) {
        if (name == shell) {
            return Language::shell;
        }
    }
    const std::string extension = lower_name(base.extension());
    for (const auto& [known, language] : kExtensions) {
        if (extension == known) {
            return language;
        }
    }
    if (first_line.starts_with(U"#!")) {
        if (first_line.find(U"python") != TextView::npos) {
            return Language::python;
        }
        if (first_line.find(U"sh") != TextView::npos) {
            return Language::shell;
        }
    }
    return std::nullopt;
}

bool is_prose(const path& file) {
    if (file.empty()) {
        return true;
    }
    const path full = paths::absolute(without_age(file));
    const std::string extension = lower_name(full.extension());
    // Not "letter of 12.05"
    const auto allowed = [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '+' || ch == '~' ||
               ch == '-';
    };
    if (extension.size() >= 2 && extension.size() <= 13 &&
        std::all_of(extension.begin() + 1, extension.end(), allowed) &&
        std::any_of(extension.begin() + 1, extension.end(), [](char ch) { return ch >= 'a' && ch <= 'z'; })) {
        return extension == ".txt" || extension == ".text" || extension == ".log";
    }
    const std::string stem = lower_name(full.stem());
    const path folder = full.parent_path().relative_path();
    return !stem.starts_with(".") &&
           std::find(std::begin(kNotProse), std::end(kNotProse), stem) == std::end(kNotProse) &&
           (folder.empty() || *folder.begin() != "etc");
}

const std::vector<Piece>& Highlighter::highlight(TextView line, Language language) {
    static const std::vector<Piece> kNothing;
    if (line.empty() || line.size() > kLongestLine) {
        return kNothing;
    }
    Text key(line);
    key.push_back(static_cast<char32_t>(language));
    if (const auto found = known_.find(key); found != known_.end()) {
        return found->second;
    }
    if (known_.size() >= 8192) {
        known_.clear();
    }
    std::vector<Piece> pieces;
    const std::span<const Rule> rules = kRules[static_cast<size_t>(language)];
    try {
        for (const Pattern::Match& match : pattern_of(language).find_all(line)) {
            for (size_t i = 0; i < rules.size() && match.end > match.begin; ++i) {
                if (i + 1 < match.groups.size() && match.groups[i + 1].begin >= 0) {
                    pieces.push_back({match.begin, match.end, rules[i].kind});
                    break;
                }
            }
        }
    } catch (const Pattern::Error&) {  // a line that takes too long stays without colors
        pieces.clear();
    }
    return known_.emplace(std::move(key), std::move(pieces)).first->second;
}

}  // namespace ded::syntax
