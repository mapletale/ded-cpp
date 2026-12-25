#include "buffer.h"

#include <algorithm>
#include <iterator>
#include <utility>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace ded {
namespace {

constexpr size_t kUndoLimit = 5000;
constexpr std::chrono::seconds kPause{3};  // typing after a longer pause is another step

bool is_mergeable(EditKind kind) {
    return kind <= EditKind::draw;
}

bool is_writable(const std::filesystem::path& path) {
#ifdef _WIN32
    return ::_waccess(path.c_str(), 2) == 0;
#else
    return ::access(path.c_str(), W_OK) == 0;
#endif
}

template <typename Move>
void move_marks(Marks& marks, Move move) {
    for (Index& mark : marks) {
        mark = move(mark);
    }
    std::sort(marks.begin(), marks.end());
    marks.erase(std::unique(marks.begin(), marks.end()), marks.end());
}

}  // namespace

Position end_of(Position start, TextView text) {
    const auto lines = static_cast<Index>(std::count(text.begin(), text.end(), U'\n'));
    if (lines == 0) {
        return {start.row, start.col + std::ssize(text)};
    }
    return {start.row + lines, std::ssize(text) - static_cast<Index>(text.rfind(U'\n')) - 1};
}

// ---------------------------------------------------------------- undo
void Buffer::begin(EditKind kind, Position cursor) {
    if (!undo_.empty()) {
        Group& last = undo_.back();
        if (!last.closed && last.kind == kind && is_mergeable(kind) && last.after == cursor &&
            now() - last.time < kPause) {
            open_ = true;
            return;
        }
        last.closed = true;
    }
    open_ = false;
    pending_kind_ = kind;
    pending_cursor_ = cursor;
    pending_marks_ = marks;
}

void Buffer::end(Position cursor) {
    if (open_) {
        Group& group = undo_.back();
        group.after = cursor;
        group.marks_after = marks;
        group.time = now();
    }
}

void Buffer::close_group() {
    if (!undo_.empty()) {
        undo_.back().closed = true;
    }
    open_ = false;
}

void Buffer::record(Edit edit) {
    if (!open_) {
        Group group{};
        group.id = next_id_++;
        group.kind = pending_kind_;
        group.before = group.after = pending_cursor_;
        group.time = now();
        group.marks_before = pending_marks_;
        undo_.push_back(std::move(group));
        if (undo_.size() > kUndoLimit) {
            oldest_id_ = undo_.front().id;
            undo_.pop_front();
        }
        redo_.clear();
        open_ = true;
    }
    undo_.back().edits.push_back(std::move(edit));
    ++edits_;
}

std::optional<Position> Buffer::undo() {
    close_group();
    if (undo_.empty()) {
        return std::nullopt;
    }
    Group group = std::move(undo_.back());
    undo_.pop_back();
    const bool exact = group.marks_after == marks;  // not if bookmarks were changed since
    for (auto edit = group.edits.rbegin(); edit != group.edits.rend(); ++edit) {
        if (edit->inserted) {
            apply_erase(edit->at, end_of(edit->at, edit->text));
        } else {
            apply_insert(edit->at, edit->text);
        }
    }
    if (exact) {
        marks = *group.marks_before;
    }
    const Position cursor = group.before;
    redo_.push_back(std::move(group));
    return cursor;
}

std::optional<Position> Buffer::redo() {
    close_group();
    if (redo_.empty()) {
        return std::nullopt;
    }
    Group group = std::move(redo_.back());
    redo_.pop_back();
    const bool exact = group.marks_before == marks;
    for (const Edit& edit : group.edits) {
        if (edit.inserted) {
            apply_insert(edit.at, edit.text);
        } else {
            apply_erase(edit.at, end_of(edit.at, edit.text));
        }
    }
    if (exact && group.marks_after) {
        marks = *group.marks_after;
    }
    group.closed = true;
    const Position cursor = group.after;
    undo_.push_back(std::move(group));
    return cursor;
}

// ---------------------------------------------------------------- edits
Position Buffer::apply_insert(Position at, TextView text) {
    Text& line = lines_[at.row];
    const Position end = end_of(at, text);
    const Index added = end.row - at.row;
    if (added == 0) {
        line.insert(static_cast<size_t>(at.col), text);
        return end;
    }
    const bool before = at.col == 0 && !line.empty();
    if (filter) {
        filter->insert(at.row, added, before);
    }
    if (folds) {
        folds->insert(at.row, added, before);
    }
    move_marks(marks, [&](Index m) { return m > at.row || (m == at.row && before) ? m + added : m; });
    for (Position& spot : spots) {
        if (spot >= at) {
            spot.row += added;
        }
    }
    std::vector<Text> fresh = textutil::split_lines(text);
    fresh.back() += TextView(line).substr(static_cast<size_t>(at.col));
    line.resize(static_cast<size_t>(at.col));
    line += fresh.front();
    lines_.insert(lines_.begin() + at.row + 1, std::make_move_iterator(fresh.begin() + 1),
                  std::make_move_iterator(fresh.end()));
    return end;
}

void Buffer::apply_erase(Position a, Position b) {
    Text& line = lines_[a.row];
    if (a.row == b.row) {
        line.erase(static_cast<size_t>(a.col), static_cast<size_t>(b.col - a.col));
        return;
    }
    Keep keep = Keep::neither;
    if (a.col == 0 && b.col == 0) {
        keep = Keep::last;
    } else if (a.col == length(a.row) && b.col == length(b.row)) {
        keep = Keep::first;
    }
    if (filter) {
        filter->erase(a.row, b.row, keep);
    }
    if (folds) {
        folds->erase(a.row, b.row, keep);
    }
    const Index gone = b.row - a.row;
    move_marks(marks, [&](Index m) { return m > b.row ? m - gone : std::min(m, a.row); });
    for (Position& spot : spots) {
        if (spot.row > b.row) {
            spot.row -= gone;
        } else if (spot.row > a.row) {
            spot = a;
        }
    }
    line.resize(static_cast<size_t>(a.col));
    line += TextView(lines_[b.row]).substr(static_cast<size_t>(b.col));
    lines_.erase(lines_.begin() + a.row + 1, lines_.begin() + b.row + 1);
}

Position Buffer::insert(Position at, TextView text) {
    if (text.empty()) {
        return at;
    }
    record({true, at, Text(text)});
    return apply_insert(at, text);
}

Text Buffer::erase(Position a, Position b) {
    if (b < a) {
        std::swap(a, b);
    }
    if (a == b) {
        return {};
    }
    Text text = get_text(a, b);
    record({false, a, text});
    apply_erase(a, b);
    return text;
}

Position Buffer::replace(Position a, Position b, TextView text) {
    erase(a, b);
    return insert(std::min(a, b), text);
}

Text Buffer::get_text(Position a, Position b) const {
    if (b < a) {
        std::swap(a, b);
    }
    const TextView first = lines_[a.row];
    if (a.row == b.row) {
        return Text(first.substr(static_cast<size_t>(a.col), static_cast<size_t>(b.col - a.col)));
    }
    Text out(first.substr(static_cast<size_t>(a.col)));
    for (Index row = a.row + 1; row < b.row; ++row) {
        out += U'\n';
        out += lines_[row];
    }
    out += U'\n';
    out += TextView(lines_[b.row]).substr(0, static_cast<size_t>(b.col));
    return out;
}

void Buffer::reset(std::vector<Text> lines) {
    lines_ = std::move(lines);
    if (lines_.empty()) {
        lines_.emplace_back();
    }
    marks.clear();
    spots.clear();
    filter.reset();
    folds.reset();
    undo_.clear();
    redo_.clear();
    open_ = false;
    saved_id_ = oldest_id_ = 0;
}

// ---------------------------------------------------------------- files
void Buffer::set_data(ByteView data, std::optional<Encoding> encoding) {
    DecodedText decoded = decode_text(data, encoding);
    format = decoded.format;
    disk_encoding = format.encoding;
    mixed_line_ends = decoded.mixed_line_ends;
    lossy = decoded.lossy;
    reset(std::move(decoded.lines));
}

void Buffer::load(const std::filesystem::path& from, const LoadOptions& options) {
    files::Content content = files::read(from);
    std::shared_ptr<crypt::Lock> found;
    if (options.unlock && crypt::is_encrypted(content.data)) {
        crypt::Unlocked open = options.unlock(content.data);
        content.data = std::move(open.plain);
        found = std::move(open.lock);
    }
    std::optional<Encoding> encoding = options.encoding;
    if (!encoding && options.guess) {
        encoding = options.guess(content.data);
    }
    set_data(content.data, encoding);
    forced_encoding = options.encoding.has_value();
    lock = disk_lock = std::move(found);
    path = from;
    readonly = !is_writable(from);
    stamp = content.stamp;
}

void Buffer::save(const std::filesystem::path& to, const SaveOptions& options) {
    Bytes data = encode();
    bool backup = options.backup;
    if (lock) {
        data = lock->seal(data);
        if (to == path && disk_lock != lock) {
            backup = false;  // the old file is open text or has another password
        }
    }
    backup_error.clear();
    std::error_code ignored;
    if (backup && std::filesystem::is_regular_file(to, ignored)) {
        try {
            files::make_backup(to);
        } catch (const std::system_error& error) {
            backup_error = error.code().message();
        }
    }
    files::store(to, data, options.before_overwrite);
    path = to;
    disk_lock = lock;
    forced_encoding = forced_encoding || format.encoding != disk_encoding;
    disk_encoding = format.encoding;
    readonly = lossy = false;
    close_group();
    saved_id_ = state_id();
    stamp = files::stamp(to);
}

}  // namespace ded
