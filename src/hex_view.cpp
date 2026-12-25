#include "hex_view.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <system_error>

#include "encodings.h"
#include "i18n.h"
#include "layout.h"
#include "unicode.h"

namespace ded::hex {
namespace {

std::optional<uint64_t> number_of(std::string_view digits, unsigned base) {
    uint64_t value = 0;
    if (digits.empty()) {
        return std::nullopt;
    }
    for (const char ch : digits) {
        const unsigned digit = ch >= '0' && ch <= '9'   ? static_cast<unsigned>(ch - '0')
                               : ch >= 'a' && ch <= 'f' ? static_cast<unsigned>(ch - 'a' + 10)
                                                        : 99U;
        if (digit >= base) {
            return std::nullopt;
        }
        value = value > (UINT64_MAX >> 5U) ? UINT64_MAX >> 1U : value * base + digit;
    }
    return value;
}

Text byte_text(char byte) {
    static constexpr TextView kDigits = U"0123456789ABCDEF";
    const auto value = static_cast<unsigned char>(byte);
    return {kDigits[value >> 4U], kDigits[value & 15U]};
}

char32_t shown(char byte) {
    return byte >= 32 && byte < 127 ? static_cast<char32_t>(byte) : U'.';
}

class View {
  public:
    View(Ui& ui, const Text& title, Source source) : ui_(ui), title_(title), source_(std::move(source)) {}
    void run();

  private:
    bool handle(const Event& event);
    void ask_offset();
    void ask_search();
    void find(int64_t from);
    void draw();

    Ui& ui_;
    Text title_;
    Source source_;
    int64_t top_ = 0;   // the offset of the first row
    int64_t last_ = 0;  // the largest top
    int width_ = 16;    // bytes in a row
    int rows_ = 1;
    struct Mark {
        int64_t begin, size;
    };
    std::optional<Mark> mark_;  // what was found
    Bytes wanted_;
};

void View::run() {
    while (true) {
        const ScreenSize size = ui_.screen().size();
        width_ = size.cols >= 80 ? 16 : 8;
        rows_ = std::max(1, size.rows - 4);
        top_ -= top_ % width_;  // also of a negative number, see below
        last_ = std::max<int64_t>(0, (source_.size() - 1) / width_ * width_ - int64_t{rows_ - 1} * width_);
        top_ = std::clamp<int64_t>(top_, 0, last_);
        draw();
        if (!handle(ui_.read())) {
            return;
        }
    }
}

bool View::handle(const Event& event) {
    if (event.kind == Event::Kind::mouse) {
        top_ += event.mouse.action == Mouse::Action::wheel_up     ? -3 * width_
                : event.mouse.action == Mouse::Action::wheel_down ? 3 * width_
                                                                  : 0;
        return true;
    }
    const char32_t letter = event.character != 0 ? layout::to_latin(event.character) : U'\0';
    const auto is = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* name) { return event.key == name; });
    };
    if (is({"Esc", "F3", "F10", "F4"}) || letter == U'q' || letter == U'Q') {
        return false;
    }
    if (is({"Up"})) {
        top_ -= width_;
    } else if (is({"Down"})) {
        top_ += width_;
    } else if (is({"PgUp"})) {
        top_ -= int64_t{width_} * (rows_ - 1);
    } else if (is({"PgDn", " "})) {
        top_ += int64_t{width_} * (rows_ - 1);
    } else if (is({"Home", "C-Home"})) {
        top_ = 0;
    } else if (is({"End", "C-End"})) {
        top_ = last_;
    } else if (is({"F5", "C-g"}) || letter == U'g') {
        ask_offset();
    } else if (is({"F7", "C-f"}) || letter == U'/') {
        ask_search();
    } else if ((is({"S-F7"}) || letter == U'n') && !wanted_.empty()) {
        find(mark_ ? mark_->begin + 1 : top_);
    }
    return true;
}

void View::ask_offset() {
    const auto typed = ui_.prompt(say("Go to offset"), say("&Offset (hex 0x1F0 or decimal):"), {}, {}, 50);
    if (!typed || typed->empty()) {
        return;
    }
    if (const auto offset = parse_offset(*typed, source_.size())) {
        top_ = *offset;
        mark_ = Mark{*offset, 1};
    } else {
        ui_.message(say("Go to offset"), say("There is no such offset: %s", *typed), true);
    }
}

void View::ask_search() {
    const auto typed = ui_.prompt(say("Find"), say("&Text or hex bytes (DE AD BE EF):"), {}, {}, 56);
    if (typed && !typed->empty()) {
        wanted_ = parse_bytes(*typed);
        find(mark_ ? mark_->begin + 1 : top_);
    }
}

void View::find(int64_t from) {
    auto found = source_.find(wanted_, from);
    if (!found && from > 0) {
        found = source_.find(wanted_, 0);
    }
    if (!found) {
        ui_.message(say("Find"), say("Not found"));
        return;
    }
    mark_ = Mark{*found, std::ssize(wanted_)};
    top_ = std::max<int64_t>(0, *found - *found % width_ - 2 * width_);
}

void View::draw() {
    const ScreenSize size = ui_.screen().size();
    Screen& screen = ui_.screen();
    ui_.draw_background();
    const Ui::Box box{1, 0, size.rows - 2, size.cols};
    ui_.draw_frame(box, title_ + U" - " + say("%d bytes", source_.size()));
    const Bytes data = source_.read(top_, int64_t{width_} * rows_);
    const Style& plain = ui_.style(Role::dialog);
    const Style& found = ui_.style(Role::match);
    const int right = box.width - 1;
    for (int i = 0; i < rows_; ++i) {
        const int row = box.row + 1 + i;
        screen.fill(row, 1, box.width - 2, plain);
        const auto start = static_cast<size_t>(i) * static_cast<size_t>(width_);
        if (start >= data.size()) {
            continue;
        }
        const ByteView bytes = ByteView(data).substr(start, static_cast<size_t>(width_));
        const int64_t offset = top_ + static_cast<int64_t>(start);
        const int hex_col = 2 + 10;
        const int text_col = hex_col + width_ * 3 + width_ / 8 - 1 + 1;
        Text line = say("%08X  ", offset);
        Text letters;
        for (int k = 0; k < width_; ++k) {
            const auto at = static_cast<size_t>(k);
            line += (k > 0 && k % 8 == 0 ? U" " : U"") +
                    (at < bytes.size() ? byte_text(bytes[at]) : Text(U"  ")) + U" ";
            letters += at < bytes.size() ? Text(1, shown(bytes[at])) : Text();
        }
        screen.put(row, 2, line + U" " + letters, plain, box.width - 4);
        for (int k = 0; mark_ && k < static_cast<int>(bytes.size()); ++k) {
            if (offset + k < mark_->begin || offset + k >= mark_->begin + mark_->size) {
                continue;
            }
            const char byte = bytes[static_cast<size_t>(k)];
            if (const int col = hex_col + k * 3 + k / 8; col + 2 < right) {
                screen.put(row, col, byte_text(byte), found);
            }
            if (text_col + k < right) {
                screen.put(row, text_col + k, Text(1, shown(byte)), found);
            }
        }
    }
    const int64_t end = std::min(top_ + int64_t{width_} * rows_, source_.size());
    const int64_t percent = source_.size() == 0 ? 100 : end * 100 / source_.size();
    const Text info = say(" %08X  %d%%  F5 %s  F7 %s  Esc ", top_, percent, tr("Goto"), tr("Search"));
    screen.put(box.row + box.height - 1, 2, info, ui_.style(Role::dialog_title), box.width - 4);
    ui_.show();
}

}  // namespace

Source::Source(const std::filesystem::path& file) : file_(file, std::ios::binary) {
    if (!file_) {
        throw std::system_error(errno != 0 ? errno : EIO, std::generic_category());
    }
    file_.seekg(0, std::ios::end);
    size_ = std::max<int64_t>(0, file_.tellg());
}

Source::Source(Bytes data) : data_(std::move(data)), size_(std::ssize(data_)) {}

Bytes Source::read(int64_t at, int64_t count) {
    count = std::clamp<int64_t>(count, 0, std::max<int64_t>(0, size_ - at));
    if (!file_.is_open()) {
        return data_.substr(static_cast<size_t>(std::min(at, size_)), static_cast<size_t>(count));
    }
    Bytes out(static_cast<size_t>(count), '\0');
    file_.clear();
    file_.seekg(at);
    file_.read(out.data(), count);
    out.resize(static_cast<size_t>(std::max<int64_t>(0, file_.gcount())));
    return out;
}

std::optional<int64_t> Source::find(ByteView what, int64_t from) {
    constexpr int64_t kPiece = 1 << 20;
    if (what.empty()) {
        return std::nullopt;
    }
    for (int64_t at = from; at < size_; at += kPiece) {
        const Bytes piece = read(at, kPiece + std::ssize(what) - 1);
        if (const size_t found = piece.find(what); found != Bytes::npos) {
            return at + static_cast<int64_t>(found);
        }
    }
    return std::nullopt;
}

Bytes parse_bytes(const Text& text) {
    std::string typed = unicode::to_utf8(unicode::lower(textutil::strip(text)));
    const bool is_number = typed.starts_with("0x");
    if (is_number) {
        typed.erase(0, 2);
    }
    Bytes out;
    bool spaces = false;
    for (size_t i = 0; i < typed.size();) {
        if (typed[i] == ' ' || typed[i] == '\t') {
            spaces = true;
            ++i;
            continue;
        }
        const auto byte =
            i + 1 < typed.size() ? number_of(std::string_view(typed).substr(i, 2), 16) : std::nullopt;
        if (!byte) {
            return unicode::to_utf8(text);
        }
        out.push_back(static_cast<char>(*byte));
        i += 2;
    }
    return !out.empty() && (spaces || is_number) ? out : unicode::to_utf8(text);
}

std::optional<int64_t> parse_offset(const Text& text, int64_t size) {
    std::string typed = unicode::to_utf8(unicode::lower(textutil::strip(text)));
    std::erase(typed, ' ');
    std::optional<uint64_t> value;
    if (typed.starts_with("0x")) {
        value = number_of(std::string_view(typed).substr(2), 16);
    } else if (typed.ends_with('h')) {
        value = number_of(std::string_view(typed).substr(0, typed.size() - 1), 16);
    } else if (value = number_of(typed, 10); !value) {
        value = number_of(typed, 16);
    }
    if (!value) {
        return std::nullopt;
    }
    return static_cast<int64_t>(std::min(*value, static_cast<uint64_t>(std::max<int64_t>(0, size - 1))));
}

bool is_binary(const std::filesystem::path& file) {
    Bytes start(8192, '\0');
    std::ifstream in(file, std::ios::binary);
    in.read(start.data(), std::ssize(start));
    start.resize(static_cast<size_t>(std::max<std::streamsize>(0, in.gcount())));
    if (start.starts_with("\xFF\xFE") || start.starts_with("\xFE\xFF")) {
        // Zero bytes are normal in UTF-16, zero characters are not
        start.resize(start.size() / 2 * 2);
        for (size_t i = 0; i < start.size(); i += 2) {
            if (start[i] == 0 && start[i + 1] == 0) {
                return true;
            }
        }
        return false;
    }
    return start.find('\0') != Bytes::npos;
}

void show(Ui& ui, const Text& title, Source source) {
    View(ui, title, std::move(source)).run();
}

}  // namespace ded::hex
