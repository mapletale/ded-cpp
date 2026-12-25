#include "xml.h"

#include "textutil.h"

#include <algorithm>

#include "unicode.h"

namespace ded::xml {
namespace {

constexpr size_t kDeepest = 500;  // the tree is walked with recursion

std::string_view local(std::string_view name) {
    return name.substr(name.find(':') + 1);
}

bool is_space(char32_t ch) {
    return ch == U' ' || ch == U'\t' || ch == U'\n' || ch == U'\r';
}

bool is_name_start(char32_t ch) {
    return (ch >= U'a' && ch <= U'z') || (ch >= U'A' && ch <= U'Z') || ch == U'_' || ch == U':' || ch >= 0xC0;
}
bool is_name_part(char32_t ch) {
    return is_name_start(ch) || (ch >= U'0' && ch <= U'9') || ch == U'-' || ch == U'.' || ch == 0xB7;
}

bool is_allowed(char32_t ch) {
    return ch >= 0x20 ? ch < 0xD800 || (ch > 0xDFFF && ch != 0xFFFE && ch != 0xFFFF && ch <= 0x10FFFF)
                      : ch == U'\t' || ch == U'\n' || ch == U'\r';
}

class Parser {
  public:
    explicit Parser(TextView text) : text_(text) {}
    Element parse();

  private:
    [[noreturn]] void fail(const char* why) const {
        const auto line = std::count(text_.begin(), text_.begin() + static_cast<Index>(at_), U'\n') + 1;
        throw Error(std::string(why) + ", line " + std::to_string(line));
    }
    bool at_end() const { return at_ >= text_.size(); }
    bool starts(TextView what) const { return text_.substr(at_).starts_with(what); }
    void skip_spaces() {
        while (!at_end() && is_space(text_[at_])) {
            ++at_;
        }
    }
    // To the place after `end`
    TextView take_until(TextView end) {
        const size_t found = text_.find(end, at_);
        if (found == TextView::npos) {
            fail("no end of a tag or a comment");
        }
        const TextView out = text_.substr(at_, found - at_);
        at_ = found + end.size();
        return out;
    }
    void skip_doctype();
    std::string name();
    void reference(Text& out);
    void start_tag();
    void end_tag();
    void add_text(TextView text);
    void content(Text& out, char32_t end);

    TextView text_;
    size_t at_ = 0;
    Element root_;
    bool started_ = false;
    std::vector<Element*> open_;
    Text* target_ = nullptr;  // where text goes now
};

void Parser::skip_doctype() {
    int depth = 0;
    while (!at_end()) {
        const char32_t ch = text_[at_++];
        if (ch == U'"' || ch == U'\'') {
            take_until(TextView(&ch, 1));
        } else if (ch == U'[') {
            ++depth;
        } else if (ch == U']') {
            --depth;
        } else if (ch == U'<' && starts(U"!--")) {
            take_until(U"-->");
        } else if (ch == U'>' && depth <= 0) {
            return;
        }
    }
    fail("no end of the document type");
}

std::string Parser::name() {
    const size_t start = at_;
    if (at_end() || !is_name_start(text_[at_])) {
        fail("wrong character in a tag");
    }
    while (!at_end() && is_name_part(text_[at_])) {
        ++at_;
    }
    return unicode::to_utf8(text_.substr(start, at_ - start));
}

void Parser::reference(Text& out) {
    const size_t end = text_.find(U';', ++at_);
    if (end == TextView::npos || end == at_ || end - at_ > 12) {
        fail("wrong entity");
    }
    const std::string name = unicode::to_utf8(text_.substr(at_, end - at_));
    at_ = end + 1;
    if (name[0] == '#') {
        const bool hex = name.size() > 1 && name[1] == 'x';
        const std::string digits = name.substr(hex ? 2 : 1);
        if (digits.empty() ||
            digits.find_first_not_of(hex ? "0123456789abcdefABCDEF" : "0123456789") != std::string::npos) {
            fail("wrong entity");
        }
        if (const auto ch =
                static_cast<char32_t>(std::min(std::stoull(digits, nullptr, hex ? 16 : 10), 0x110000ULL));
            is_allowed(ch)) {
            out += ch;
        }
        return;
    }
    static constexpr std::pair<std::string_view, char32_t> kKnown[] = {
        {"amp", U'&'}, {"lt", U'<'}, {"gt", U'>'}, {"quot", U'"'}, {"apos", U'\''}};
    const auto* const found = std::find_if(std::begin(kKnown), std::end(kKnown),
                                           [&](const auto& known) { return known.first == name; });
    if (found == std::end(kKnown)) {
        fail("unknown entity");
    }
    out += found->second;
}

// Text up to a character that must be there
void Parser::content(Text& out, char32_t end) {
    while (!at_end() && text_[at_] != end) {
        const char32_t ch = text_[at_];
        if (ch == U'&') {
            reference(out);
            continue;
        }
        ++at_;
        if (ch == U'\r') {  // line ends become "\n"
            if (at_end() || text_[at_] != U'\n') {
                out += U'\n';
            }
        } else if (is_allowed(ch)) {
            out += ch;
        }
    }
}

void Parser::start_tag() {
    if (open_.empty() && started_) {
        fail("text after the end");
    }
    if (open_.size() >= kDeepest) {
        fail("too many tags inside each other");
    }
    started_ = true;
    Element& element = open_.empty() ? root_ : open_.back()->children.emplace_back();
    element.name = name();
    while (true) {
        const size_t before = at_;
        skip_spaces();
        if (starts(U"/>")) {
            at_ += 2;
            target_ = &element.tail;
            return;
        }
        if (starts(U">")) {
            ++at_;
            open_.push_back(&element);
            target_ = &element.text;
            return;
        }
        if (before == at_) {
            fail("wrong character in a tag");
        }
        std::string key = name();
        skip_spaces();
        if (!starts(U"=")) {
            fail("an attribute without a value");
        }
        ++at_;
        skip_spaces();
        if (at_end() || (text_[at_] != U'"' && text_[at_] != U'\'')) {
            fail("an attribute without quotes");
        }
        const char32_t quote = text_[at_++];
        Text value;
        content(value, quote);
        if (at_end()) {
            fail("no end of an attribute");
        }
        ++at_;
        std::replace_if(value.begin(), value.end(), is_space, U' ');
        element.attributes.emplace_back(std::move(key), std::move(value));
    }
}

void Parser::end_tag() {
    const std::string closed = name();
    skip_spaces();
    if (open_.empty() || open_.back()->name != closed || !starts(U">")) {
        fail("the tags do not match");
    }
    ++at_;
    target_ = &open_.back()->tail;
    open_.pop_back();
}

void Parser::add_text(TextView text) {
    if (!open_.empty()) {
        *target_ += text;
    } else if (!std::all_of(text.begin(), text.end(), is_space)) {
        fail("text outside of the document");
    }
}

Element Parser::parse() {
    if (starts(U"\uFEFF")) {
        ++at_;
    }
    while (!at_end()) {
        if (text_[at_] != U'<') {
            Text text;
            content(text, U'<');
            add_text(text);
        } else if (starts(U"<!--")) {
            at_ += 4;
            take_until(U"-->");
        } else if (starts(U"<![CDATA[")) {
            at_ += 9;
            add_text(take_until(U"]]>"));
        } else if (starts(U"<?")) {
            take_until(U"?>");
        } else if (starts(U"<!DOCTYPE") && !started_) {
            skip_doctype();
        } else if (starts(U"</")) {
            at_ += 2;
            end_tag();
        } else {
            ++at_;
            start_tag();
        }
    }
    if (!started_ || !open_.empty()) {
        fail("the document has no end");
    }
    return std::move(root_);
}

}  // namespace

std::string_view Element::local_name() const {
    return local(name);
}

const Element* Element::child(std::string_view local) const {
    const auto found = std::find_if(children.begin(), children.end(),
                                    [&](const Element& element) { return element.local_name() == local; });
    return found == children.end() ? nullptr : &*found;
}

std::vector<const Element*> Element::all_children(std::string_view local) const {
    std::vector<const Element*> out;
    for (const Element& element : children) {
        if (element.local_name() == local) {
            out.push_back(&element);
        }
    }
    return out;
}

const Text* Element::attribute(std::string_view full_name) const {
    const auto found = std::find_if(attributes.begin(), attributes.end(),
                                    [&](const auto& attribute) { return attribute.first == full_name; });
    return found == attributes.end() ? nullptr : &found->second;
}

const Text* Element::local_attribute(std::string_view name_) const {
    const auto found = std::find_if(attributes.begin(), attributes.end(),
                                    [&](const auto& attribute) { return local(attribute.first) == name_; });
    return found == attributes.end() ? nullptr : &found->second;
}

Text Element::all_text() const {
    Text out = text;
    for (const Element& element : children) {
        out += element.all_text();
        out += element.tail;
    }
    return out;
}

void Element::visit(const std::function<void(const Element&)>& action) const {
    action(*this);
    for (const Element& element : children) {
        element.visit(action);
    }
}

Element parse(TextView text) {
    return Parser(text).parse();
}

}  // namespace ded::xml
