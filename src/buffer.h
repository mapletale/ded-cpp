// The text of one file: lines, edits with undo and redo, loading and saving.
#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "crypt.h"
#include "file_store.h"
#include "line_view.h"
#include "packed_text.h"
#include "text_format.h"
#include "textutil.h"

namespace ded {

// Edits of the first five kinds that follow each other are undone together.
enum class EditKind { type, space, backspace, erase, draw, newline, paste, edit };

// Bookmarks: numbers of lines, sorted, without repeats.
using Marks = std::vector<Index>;

class Buffer {
  public:
    // ------------------------------------------------------------ the text
    // Lines are unpacked when they are taken: keep the text, not a view into it.
    const Lines& lines() const { return lines_; }
    Text line(Index row) const { return lines_[row]; }
    // The same without unpacking a very long line again for every use of it on the way of one key.
    std::shared_ptr<const Text> shared_line(Index row) const;
    char32_t at(Position place) const {
        return packed()[static_cast<size_t>(place.row)][static_cast<size_t>(place.col)];
    }
    Index size() const { return static_cast<Index>(lines_.size()); }
    Index length(Index row) const { return static_cast<Index>(packed()[static_cast<size_t>(row)].size()); }
    Text text() const { return get_text({0, 0}, {size() - 1, length(size() - 1)}); }
    Text get_text(Position a, Position b) const { return packed_text(a, b).text(); }
    PackedText packed_text(Position a, Position b) const;
    // Replace the whole content, without undo history.
    void reset(Lines lines);

    // ------------------------------------------------------------ edits
    // Between begin() and end() all edits are one step of undo. begin() may continue the last step.
    void begin(EditKind kind, Position cursor);
    void end(Position cursor);
    void close_group();

    Position insert(Position at, TextView text);  // returns the place after the text
    void erase(Position a, Position b);
    Position replace(Position a, Position b, TextView text);
    // Lines first..last become the text.
    struct Change {
        Index first, last;
        Text text;
        Index added() const;  // lines; less than zero if there are fewer of them
    };
    // Changes that do not overlap, from the top. The result is the same as of replace() for each of them,
    // but thousands of changes do not move the rest of the text every time.
    void replace_lines(std::vector<Change> changes);

    // They return where the cursor was, or nothing if there is nothing to undo.
    std::optional<Position> undo();
    std::optional<Position> redo();

    bool modified() const { return state_id() != saved_id_; }
    void mark_unsaved() { saved_id_ = kNever; }  // for example, another encoding was chosen
    void mark_saved() {
        close_group();
        saved_id_ = state_id();
    }
    // Changes with every step of undo; the same number is the same text.
    uint64_t state_id() const { return undo_.empty() ? oldest_id_ : undo_.back().id; }
    uint64_t edit_count() const { return edits_; }

    // ------------------------------------------------------------ files
    // Turns an encrypted file into its text; throws crypt::Error.
    using Unlock = std::function<crypt::Unlocked(ByteView data)>;
    using Guess = std::function<Encoding(ByteView data)>;
    struct LoadOptions {
        std::optional<Encoding> encoding;  // chosen by the person
        Guess guess;                       // used if there is no encoding; empty: encodings::detect
        Unlock unlock;                     // empty: read an encrypted file as it is
    };
    void load(const std::filesystem::path& path, const LoadOptions& options);
    void load(const std::filesystem::path& from) { load(from, LoadOptions{}); }
    void set_data(ByteView data, std::optional<Encoding> encoding = std::nullopt);
    Bytes encode() const { return encode_text(lines_, format); }

    struct SaveOptions {
        bool backup = false;                     // keep the old file as "name~"
        std::function<void()> before_overwrite;  // see files::store()
    };
    void save(const std::filesystem::path& path, const SaveOptions& options);
    void save(const std::filesystem::path& to) { save(to, SaveOptions{}); }

    std::filesystem::path path;  // empty: a new document
    TextFormat format;
    bool readonly = false;
    std::optional<files::Stamp> stamp;  // of the file when it was read or saved
    bool lossy = false;                 // the file has bytes that saving cannot write back
    bool mixed_line_ends = false;
    Encoding disk_encoding = Encoding::utf8;  // of the file as it is now
    bool forced_encoding = false;             // chosen by the person, not guessed
    std::string backup_error;                 // why the last save could not make the backup
    std::shared_ptr<crypt::Lock> lock;        // the file is saved encrypted with a password
    std::shared_ptr<crypt::Lock> disk_lock;   // the lock of the file as it is now

    // ------------------------------------------------------------ what moves with the text
    Marks marks;
    std::vector<Position> spots;  // places of the latest edits, the newest last
    std::optional<Filter> filter;
    std::optional<Folds> folds;

    // The time for joining edits; tests set their own.
    using Clock = std::chrono::steady_clock;
    std::function<Clock::time_point()> now = [] { return Clock::now(); };

  private:
    struct Block {  // of lines
        Index first;
        PackedText before, after;
    };
    struct Edit {
        bool inserted;
        Position at;
        PackedText text;
        std::vector<Block> blocks = {};  // many changes at once instead of the three above
    };
    struct Group {
        uint64_t id;
        EditKind kind;
        std::vector<Edit> edits;
        Position before;
        Position after;
        bool closed = false;
        Clock::time_point time;
        std::optional<Marks> marks_before;
        std::optional<Marks> marks_after;
    };

    void record(Edit edit);
    const std::vector<PackedText>& packed() const { return lines_.packed; }
    Position apply_insert(Position at, const PackedText& text);
    void apply_erase(Position a, Position b);
    void apply_blocks(const std::vector<Block>& blocks, bool undo);

    static constexpr uint64_t kNever = static_cast<uint64_t>(-1);
    Lines lines_{std::vector<Text>{Text()}};
    struct Unpacked {
        Index row;
        std::shared_ptr<const Text> text;
    };
    mutable std::optional<Unpacked> unpacked_;  // the line that was asked last; any change drops it
    std::deque<Group> undo_;
    std::vector<Group> redo_;
    bool open_ = false;  // edits go into the last group
    EditKind pending_kind_ = EditKind::edit;
    Position pending_cursor_;
    Marks pending_marks_;
    uint64_t next_id_ = 1;
    uint64_t saved_id_ = 0;
    uint64_t oldest_id_ = 0;  // the state before the first group that can still be undone
    uint64_t edits_ = 0;
};

Position end_of(Position start, TextView text);

}  // namespace ded
