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

constexpr Index kManyChanges = 1000;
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

Index line_ends(TextView text) {
    return static_cast<Index>(std::count(text.begin(), text.end(), U'\n'));
}

}  // namespace

Position end_of(Position start, const PackedText& text) {
    const auto lines = static_cast<Index>(text.count(U'\n'));
    if (lines == 0) {
        return {start.row, start.col + static_cast<Index>(text.size())};
    }
    size_t last = text.size();
    while (text[last - 1] != U'\n') {
        --last;
    }
    return {start.row + lines, static_cast<Index>(text.size() - last)};
}

Position end_of(Position start, TextView text) {
    const Index lines = line_ends(text);
    if (lines == 0) {
        return {start.row, start.col + std::ssize(text)};
    }
    return {start.row + lines, std::ssize(text) - static_cast<Index>(text.rfind(U'\n')) - 1};
}

std::shared_ptr<const Text> Buffer::shared_line(Index row) const {
    if (!unpacked_ || unpacked_->row != row) {
        unpacked_ = Unpacked{row, std::make_shared<const Text>(line(row))};
    }
    return unpacked_->text;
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
        if (!edit->blocks.empty()) {
            apply_blocks(edit->blocks, true);
        } else if (edit->inserted) {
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
        if (!edit.blocks.empty()) {
            apply_blocks(edit.blocks, false);
        } else if (edit.inserted) {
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
Position Buffer::apply_insert(Position at, const PackedText& text) {
    unpacked_.reset();
    std::vector<PackedText>& lines = lines_.packed;
    PackedText& line = lines[static_cast<size_t>(at.row)];
    const auto col = static_cast<size_t>(at.col);
    const Position end = end_of(at, text);
    const Index added = end.row - at.row;
    if (added == 0) {
        line = PackedText::join({line.part(0, col), text.part(0), line.part(col)});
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
    std::vector<PackedText> fresh = text.split_lines();
    fresh.back() = PackedText::join({fresh.back().part(0), line.part(col)});
    line = PackedText::join({line.part(0, col), fresh.front().part(0)});
    lines.insert(lines.begin() + at.row + 1, std::make_move_iterator(fresh.begin() + 1),
                 std::make_move_iterator(fresh.end()));
    return end;
}

void Buffer::apply_erase(Position a, Position b) {
    unpacked_.reset();
    std::vector<PackedText>& lines = lines_.packed;
    PackedText& line = lines[static_cast<size_t>(a.row)];
    const PackedText::Part head = line.part(0, static_cast<size_t>(a.col));
    const PackedText::Part tail = lines[static_cast<size_t>(b.row)].part(static_cast<size_t>(b.col));
    if (a.row == b.row) {
        line = PackedText::join({head, tail});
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
    line = PackedText::join({head, tail});
    lines.erase(lines.begin() + a.row + 1, lines.begin() + b.row + 1);
}

Position Buffer::insert(Position at, TextView text) {
    if (text.empty()) {
        return at;
    }
    record({.inserted = true, .at = at, .text = PackedText(text)});
    return apply_insert(at, undo_.back().edits.back().text);
}

void Buffer::erase(Position a, Position b) {
    if (b < a) {
        std::swap(a, b);
    }
    if (a == b) {
        return;
    }
    record({.inserted = false, .at = a, .text = packed_text(a, b)});
    apply_erase(a, b);
}

Position Buffer::replace(Position a, Position b, TextView text) {
    erase(a, b);
    return insert(std::min(a, b), text);
}

Index Buffer::Change::added() const {
    return line_ends(text) - (last - first);
}

void Buffer::replace_lines(std::vector<Change> changes) {
    const auto old_text = [this](const Change& change) {
        return get_text({change.first, 0}, {change.last, length(change.last)});
    };
    std::erase_if(changes, [&](const Change& change) { return old_text(change) == change.text; });
    const auto moving = std::count_if(changes.begin(), changes.end(),
                                      [](const Change& change) { return change.added() != 0; });
    if (moving > kManyChanges) {
        std::vector<Block> blocks;
        for (Change& change : changes) {
            blocks.push_back({change.first,
                              packed_text({change.first, 0}, {change.last, length(change.last)}),
                              PackedText(change.text)});
            change.text = {};
        }
        record({.inserted = true, .at = {}, .text = {}, .blocks = std::move(blocks)});
        apply_blocks(undo_.back().edits.back().blocks, false);
        return;
    }
    // From the bottom: a change may add lines, and those above keep their numbers
    for (auto change = changes.rbegin(); change != changes.rend(); ++change) {
        replace({change->first, 0}, {change->last, length(change->last)}, change->text);
    }
}

// The same as apply_erase() and apply_insert() for every block, but the text is built anew only once.
void Buffer::apply_blocks(const std::vector<Block>& blocks, bool undo) {
    unpacked_.reset();
    // All the memory is taken before the first line is moved: without it the old text stays
    std::vector<std::vector<PackedText>> added;
    size_t count = lines_.size();
    for (const Block& block : blocks) {
        added.push_back((undo ? block.before : block.after).split_lines());
        count += added.back().size();
    }
    std::vector<PackedText> fresh;
    fresh.reserve(count);
    Marks moved;
    moved.reserve(marks.size());
    auto mark = marks.begin();
    Index row = 0;    // in the old text
    Index shift = 0;  // of the lines below, from the old text to the new one
    const auto keep_until = [&](Index end) {
        for (; row < end; ++row) {
            fresh.push_back(std::move(lines_.packed[static_cast<size_t>(row)]));
        }
        for (; mark != marks.end() && *mark < end; ++mark) {
            moved.push_back(*mark + shift);
        }
    };
    struct Move {
        Index first, last, lines;
        Keep keep;
    };
    std::vector<Move> moves;
    moves.reserve(blocks.size());
    for (size_t i = 0; i < blocks.size(); ++i) {
        const Block& block = blocks[i];
        const PackedText& from = undo ? block.after : block.before;
        const Index first = block.first - (undo ? shift : 0);
        const Index last = first + static_cast<Index>(from.count(U'\n'));
        const Keep keep = !from.empty() && from[from.size() - 1] == U'\n' ? Keep::last
                          : !from.empty() && from[0] == U'\n'             ? Keep::first
                                                                          : Keep::neither;
        moves.push_back({first, last, std::ssize(added[i]) - 1, keep});
        keep_until(first);
        std::move(added[i].begin(), added[i].end(), std::back_inserter(fresh));
        row = last + 1;
        if (mark != marks.end() && *mark <= last) {
            moved.push_back(first + shift);
            mark = std::upper_bound(mark, marks.end(), last);
        }
        shift += moves.back().lines - (last - first);
    }
    keep_until(size());
    lines_.packed = std::move(fresh);
    marks = std::move(moved);
    for (auto move = moves.rbegin(); move != moves.rend(); ++move) {  // from the bottom
        const auto [first, last, lines, keep] = *move;
        for (Position& spot : spots) {
            if (spot.row > last) {
                spot.row += lines - (last - first);
            } else if (spot.row >= first) {
                spot = {first + lines, spot.row == first ? spot.col : 0};
            }
        }
        if (filter) {
            filter->replace(first, last, lines, keep);
        }
        if (folds) {
            folds->replace(first, last, lines, keep);
        }
    }
}

PackedText Buffer::packed_text(Position a, Position b) const {
    if (b < a) {
        std::swap(a, b);
    }
    const auto line = [&](Index row) -> const PackedText& { return packed()[static_cast<size_t>(row)]; };
    const auto first = static_cast<size_t>(a.col);
    const auto last = static_cast<size_t>(b.col);
    if (a.row == b.row) {
        return PackedText::join({line(a.row).part(first, last - first)});
    }
    static const PackedText kLineEnd(U"\n");
    return PackedText::join_all([&](const PackedText::Take& take) {
        take(line(a.row).part(first));
        for (Index row = a.row + 1; row <= b.row; ++row) {
            take(kLineEnd.part(0));
            take(line(row).part(0, row == b.row ? last : Text::npos));
        }
    });
}

void Buffer::reset(Lines lines) {
    unpacked_.reset();
    lines_ = std::move(lines);
    if (lines_.empty()) {
        lines_.packed.emplace_back();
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
    const bool is_known = to == path && stamp && files::stamp(to) == stamp;
    try {
        files::store(to, data, options.before_overwrite);
    } catch (...) {
        if (is_known) {  // whatever has happened to the file, it was not another program
            stamp = files::stamp(to);
        }
        throw;
    }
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
