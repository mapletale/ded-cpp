#include "encodings.h"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <utility>

#include "i18n.h"
#include "unicode.h"

namespace ded::encodings {
namespace {

#include "codepages.inc"

constexpr ByteView kBomUtf8 = "\xEF\xBB\xBF";
constexpr ByteView kBomLittle = "\xFF\xFE";
constexpr ByteView kBomBig = "\xFE\xFF";
constexpr char32_t kReplacement = 0xFFFD;
constexpr size_t kSample = 65536;

struct Names {
    Encoding encoding;
    const char* codec;
    const char* shown;
    const char* brief;
};

constexpr std::array<Names, 9> kNames = {{
    {Encoding::utf8, "utf-8", "UTF-8", "UTF-8"},
    {Encoding::utf8_bom, "utf-8-sig", "UTF-8 with BOM", "UTF-8+BOM"},
    {Encoding::cp1251, "cp1251", "Windows-1251", "CP1251"},
    {Encoding::koi8_r, "koi8_r", "KOI8-R", "KOI8-R"},
    {Encoding::cp866, "cp866", "CP866 (DOS)", "CP866"},
    {Encoding::utf16, "utf-16", "UTF-16", "UTF-16"},
    {Encoding::iso8859_5, "iso8859_5", "ISO-8859-5", "ISO-8859-5"},
    {Encoding::cp1252, "cp1252", "Windows-1252", "CP1252"},
    {Encoding::latin1, "latin-1", "Latin-1", "Latin-1"},
}};

const Names& names_of(Encoding encoding) {
    return kNames.at(static_cast<size_t>(encoding));
}

// ---------------------------------------------------------------- encodings with one byte
using Page = std::array<char16_t, 128>;

const Page* page_of(Encoding encoding) {
    switch (encoding) {
        case Encoding::cp1251:
            return &k_cp1251;
        case Encoding::koi8_r:
            return &k_koi8_r;
        case Encoding::cp866:
            return &k_cp866;
        case Encoding::iso8859_5:
            return &k_iso8859_5;
        case Encoding::cp1252:
            return &k_cp1252;
        default:
            return nullptr;  // Latin-1 needs no table
    }
}

Text decode_page(ByteView data, const Page* page) {
    Text out;
    out.reserve(data.size());
    for (const char c : data) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x80 || page == nullptr) {
            out.push_back(byte);
        } else {
            const char16_t ch = (*page)[byte - 0x80U];
            out.push_back(ch != 0 ? static_cast<char32_t>(ch) : 0xDC00U + byte);
        }
    }
    return out;
}

Bytes encode_page(TextView text, const Page* page) {
    std::unordered_map<char32_t, char> back;
    if (page != nullptr) {
        for (size_t i = 0; i < page->size(); ++i) {
            if ((*page)[i] != 0) {
                back.emplace((*page)[i], static_cast<char>(0x80U + i));
            }
        }
    }
    Bytes out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t ch = text[i];
        if (ch < 0x80 || (page == nullptr && ch < 0x100) || (ch >= 0xDC80 && ch <= 0xDCFF)) {
            out.push_back(static_cast<char>(ch & 0xFFU));
        } else if (const auto it = back.find(ch); it != back.end()) {
            out.push_back(it->second);
        } else {
            throw CannotEncode(ch, i);
        }
    }
    return out;
}

// ---------------------------------------------------------------- UTF-16
bool is_high(char32_t unit) {
    return unit >= 0xD800 && unit <= 0xDBFF;
}
bool is_low(char32_t unit) {
    return unit >= 0xDC00 && unit <= 0xDFFF;
}

Text decode_utf16(ByteView data) {
    bool big = false;
    if (data.starts_with(kBomLittle)) {
        data.remove_prefix(2);
    } else if (data.starts_with(kBomBig)) {
        data.remove_prefix(2);
        big = true;
    }
    // A cut-off file cannot be written back exactly in any case: is_lossless() reports it
    const bool cut = data.size() % 2 != 0;
    const auto unit = [&](size_t i) -> char32_t {
        const auto a = static_cast<unsigned char>(data[2 * i]);
        const auto b = static_cast<unsigned char>(data[2 * i + 1]);
        return big ? (static_cast<char32_t>(a) << 8U) | b : (static_cast<char32_t>(b) << 8U) | a;
    };
    const size_t count = data.size() / 2;
    Text out;
    out.reserve(count + 1);
    for (size_t i = 0; i < count; ++i) {
        const char32_t ch = unit(i);
        if (is_high(ch) && i + 1 < count && is_low(unit(i + 1))) {
            out.push_back(0x10000U + ((ch - 0xD800U) << 10U) + (unit(i + 1) - 0xDC00U));
            ++i;
        } else {
            out.push_back(ch);
        }
    }
    if (cut) {
        out.push_back(kReplacement);
    }
    return out;
}

Bytes encode_utf16(TextView text, bool big) {
    Bytes out(big ? kBomBig : kBomLittle);
    out.reserve(text.size() * 2 + 2);
    const auto put = [&](char32_t unit) {
        const char high = static_cast<char>((unit >> 8U) & 0xFFU);
        const char low = static_cast<char>(unit & 0xFFU);
        out.push_back(big ? high : low);
        out.push_back(big ? low : high);
    };
    for (const char32_t ch : text) {
        if (ch >= 0x10000) {
            put(0xD800U + ((ch - 0x10000U) >> 10U));
            put(0xDC00U + ((ch - 0x10000U) & 0x3FFU));
        } else {
            put(ch);
        }
    }
    return out;
}

// ---------------------------------------------------------------- guessing
bool contains(TextView set, char32_t ch) {
    return set.find(ch) != TextView::npos;
}

bool in_word(char32_t ch) {
    if (ch < 0x80) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
    }
    return unicode::is_letter(ch) || unicode::is_other_number(ch);
}

bool is_cyrillic(char32_t ch) {
    return ch >= 0x400 && ch <= 0x4FF;
}

int cyrillic_score(TextView word) {
    static constexpr TextView kFrequent = U"оеаинтсрвлкмдпуяыьгзбчйхжшюцщэфъё";
    int score = 0;
    for (const char32_t ch : word) {
        if (ch < 0x80) {
            continue;
        }
        const char32_t low = unicode::to_lower(ch);
        if (contains(kFrequent, low)) {
            score += ch == low ? 3 : 1;
        } else {
            score -= 4;
        }
    }
    return score;
}

int word_score(TextView word) {
    static constexpr TextView kAccented = U"àâäáãåçéèêëíìîïñóòôöõúùûüýÿœæßÀÂÄÁÃÅÇÉÈÊËÍÌÎÏÑÓÒÔÖÕÚÙÛÜÝŸŒÆ";
    if (std::all_of(word.begin(), word.end(), [](char32_t ch) { return ch < 0x80; })) {
        return 0;
    }
    const auto cyrillic = static_cast<int>(std::count_if(word.begin(), word.end(), is_cyrillic));
    const auto latin = static_cast<int>(std::count_if(
        word.begin(), word.end(), [](char32_t ch) { return ch < 0x250 && unicode::is_letter(ch); }));
    if (cyrillic != 0 && latin != 0) {
        return -6 * std::min(cyrillic, latin);
    }
    if (latin == 0) {
        return cyrillic_score(word);
    }
    int score = 0;
    for (const char32_t ch : word) {
        if (contains(kAccented, ch)) {
            score += 2;
        } else if (ch >= 0x80) {
            score -= 4;
        }
    }
    return score;
}

// How much the text looks like real text: Cyrillic letters in Cyrillic words, accented Latin
// letters in Latin words. Mixed alphabets in one word are bad.
int text_score(TextView text) {
    int score = 0;
    for (size_t i = 0; i < text.size();) {
        if (!in_word(text[i])) {
            ++i;
            continue;
        }
        const size_t start = i;
        while (i < text.size() && in_word(text[i])) {
            ++i;
        }
        score += word_score(text.substr(start, i - start));
    }
    for (const char32_t ch : text) {
        if (ch >= 0x80 && !unicode::is_letter(ch)) {
            score += contains(U"«»—–№“”„’‘…€", ch) ? 1 : -4;
        }
    }
    return score;
}

// Almost UTF-8 with a couple of broken bytes is still UTF-8.
bool is_mostly_utf8(ByteView sample) {
    size_t good = 0;
    const auto tail = [&](size_t i) {
        return i < sample.size() && (static_cast<unsigned char>(sample[i]) & 0xC0U) == 0x80U;
    };
    for (size_t i = 0; i < sample.size();) {
        const auto byte = static_cast<unsigned char>(sample[i]);
        size_t length = 1;
        if (byte >= 0xC2 && byte <= 0xDF && tail(i + 1)) {
            length = 2;
        } else if (byte >= 0xE0 && byte <= 0xEF && tail(i + 1) && tail(i + 2)) {
            length = 3;
        } else if (byte >= 0xF0 && byte <= 0xF4 && tail(i + 1) && tail(i + 2) && tail(i + 3)) {
            length = 4;
        }
        good += length > 1 ? 1 : 0;
        i += length;
    }
    if (good < 8) {
        return false;
    }
    const Text text = unicode::from_utf8(sample);
    const auto bad = static_cast<size_t>(
        std::count_if(text.begin(), text.end(), [](char32_t ch) { return ch >= 0xDC80 && ch <= 0xDCFF; }));
    return bad * 20 <= good;
}

bool is_ascii(ByteView data) {
    return std::all_of(data.begin(), data.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}

bool is_unicode(Encoding encoding) {
    return encoding == Encoding::utf8 || encoding == Encoding::utf8_bom || encoding == Encoding::utf16;
}

}  // namespace

CannotEncode::CannotEncode(char32_t ch, size_t where)
    : std::runtime_error(tr("The text has a character that does not exist in this encoding")),
      character(ch),
      position(where) {}

std::span<const Encoding> all() {
    static constexpr std::array<Encoding, 9> kAll = {
        Encoding::utf8,  Encoding::utf8_bom,  Encoding::cp1251, Encoding::koi8_r, Encoding::cp866,
        Encoding::utf16, Encoding::iso8859_5, Encoding::cp1252, Encoding::latin1};
    return kAll;
}

const char* short_name(Encoding encoding) {
    return names_of(encoding).brief;
}
const char* display_name(Encoding encoding) {
    return tr(names_of(encoding).shown);
}
const char* codec_name(Encoding encoding) {
    return names_of(encoding).codec;
}

std::optional<Encoding> from_name(std::string_view name) {
    static constexpr std::pair<std::string_view, Encoding> kAliases[] = {
        {"utf8", Encoding::utf8},           {"utf-8", Encoding::utf8},
        {"utf-8-bom", Encoding::utf8_bom},  {"utf-8-sig", Encoding::utf8_bom},
        {"cp1251", Encoding::cp1251},       {"windows-1251", Encoding::cp1251},
        {"win1251", Encoding::cp1251},      {"1251", Encoding::cp1251},
        {"koi8-r", Encoding::koi8_r},       {"koi8r", Encoding::koi8_r},
        {"koi8", Encoding::koi8_r},         {"cp866", Encoding::cp866},
        {"866", Encoding::cp866},           {"dos", Encoding::cp866},
        {"ibm866", Encoding::cp866},        {"utf-16", Encoding::utf16},
        {"utf16", Encoding::utf16},         {"iso-8859-5", Encoding::iso8859_5},
        {"iso8859-5", Encoding::iso8859_5}, {"latin-1", Encoding::latin1},
        {"latin1", Encoding::latin1},       {"iso-8859-1", Encoding::latin1},
        {"iso8859-1", Encoding::latin1},    {"cp1252", Encoding::cp1252},
        {"windows-1252", Encoding::cp1252}, {"win1252", Encoding::cp1252},
        {"1252", Encoding::cp1252},
    };
    const size_t first = name.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    std::string plain(name.substr(first, name.find_last_not_of(" \t") - first + 1));
    for (char& c : plain) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        } else if (c == '_') {
            c = '-';
        }
    }
    for (const auto& [alias, encoding] : kAliases) {
        if (plain == alias) {
            return encoding;
        }
    }
    return std::nullopt;
}

Encoding detect(ByteView data) {
    if (data.starts_with(kBomUtf8)) {
        return Encoding::utf8_bom;
    }
    if (data.starts_with(kBomLittle) || data.starts_with(kBomBig)) {
        return Encoding::utf16;
    }
    if (unicode::is_utf8(data)) {
        return Encoding::utf8;
    }
    const ByteView sample = data.substr(0, kSample);
    if (is_mostly_utf8(sample)) {
        return Encoding::utf8;
    }
    Encoding best = Encoding::latin1;
    std::optional<int> best_score;
    for (const Encoding candidate : {Encoding::cp1251, Encoding::koi8_r, Encoding::cp866, Encoding::cp1252}) {
        const Text text = decode_page(sample, page_of(candidate));
        if (std::any_of(text.begin(), text.end(), is_low)) {
            continue;  // has bytes that this encoding does not use
        }
        const int score = text_score(text);
        if (!best_score || score > *best_score) {
            best = candidate;
            best_score = score;
        }
    }
    return best;
}

Encoding detect_again(ByteView data, Encoding old) {
    if (data.starts_with(kBomUtf8) || data.starts_with(kBomLittle) || data.starts_with(kBomBig)) {
        return detect(data);
    }
    if (old == Encoding::utf8_bom) {
        old = Encoding::utf8;  // the BOM is gone
    }
    if (old != Encoding::utf16 && is_ascii(data)) {
        return old;
    }
    // Between the 8-bit ones a guess may be wrong, and the old encoding was right
    const Encoding now = detect(data);
    return is_unicode(old) || is_unicode(now) ? now : old;
}

Text decode(ByteView data, Encoding encoding) {
    switch (encoding) {
        case Encoding::utf8_bom:
            if (data.starts_with(kBomUtf8)) {
                data.remove_prefix(kBomUtf8.size());
            }
            return unicode::from_utf8(data);
        case Encoding::utf8:
            return unicode::from_utf8(data);
        case Encoding::utf16:
            return decode_utf16(data);
        default:
            return decode_page(data, page_of(encoding));
    }
}

Bytes encode(TextView text, Encoding encoding, bool big_endian) {
    switch (encoding) {
        case Encoding::utf16:
            return encode_utf16(text, big_endian);
        case Encoding::utf8:
        case Encoding::utf8_bom:
            for (size_t i = 0; i < text.size(); ++i) {
                const char32_t ch = text[i];
                if ((is_high(ch) || is_low(ch)) && !(ch >= 0xDC80 && ch <= 0xDCFF)) {
                    throw CannotEncode(ch, i);
                }
            }
            return (encoding == Encoding::utf8_bom ? Bytes(kBomUtf8) : Bytes()) + unicode::to_utf8(text);
        default:
            return encode_page(text, page_of(encoding));
    }
}

bool is_lossless(ByteView data, TextView text, Encoding encoding) {
    if (encoding != Encoding::utf16) {
        return true;  // every byte that could not be read is kept in the text
    }
    const Bytes again = encode_utf16(text, has_big_endian_bom(data));
    return again == data || ByteView(again).substr(2) == data;
}

bool has_big_endian_bom(ByteView data) {
    return data.starts_with(kBomBig);
}

}  // namespace ded::encodings
