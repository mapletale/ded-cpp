// Reading and writing files so that a text is never lost: a killed process, a full disk or an
// error at any step leaves either the old content or the new one.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string_view>
#include <system_error>

#include "bytes.h"

namespace ded::files {

// Changes whenever the file does.
struct Stamp {
    int64_t modified = 0;  // in the finest units that the system has
    uint64_t size = 0;
    bool operator==(const Stamp&) const = default;
};

std::optional<Stamp> stamp(const std::filesystem::path& path);  // nothing if there is no file

struct Content {
    Bytes data;
    Stamp stamp;  // taken before reading: a change made in the meantime is noticed later
};

// All functions below throw std::system_error.

Content read(const std::filesystem::path& path);

// Writing has failed, and the old content could not be put back.
class DamagedFile : public std::system_error {
  public:
    using std::system_error::system_error;
};

// Make data the content of a file. If this fails, the old content stays.
//
// Normally a new file is written and swapped in, so even a power cut leaves either the old or the
// new content. That is impossible for a file with a second name (hard link), in a folder that does
// not allow new files, and the like. Such a file is overwritten: before_overwrite() is called first
// and must put the text in a safe place.
//
// Symbolic links are followed. Permissions, the owner, access lists and extended attributes of the
// old file are kept as far as the system allows.
void store(const std::filesystem::path& path, ByteView data,
           const std::function<void()>& before_overwrite = nullptr);

// Windows changes no file that is marked as read-only, not even by replacing it. The person has said
// that this one must be changed: while an object of this class exists, there is no mark on it.
// Elsewhere this does nothing, there the folder decides who may replace a file.
class Unprotected {
  public:
    explicit Unprotected(const std::filesystem::path& path);
    Unprotected(const Unprotected&) = delete;
    Unprotected& operator=(const Unprotected&) = delete;
    ~Unprotected();

  private:
    std::filesystem::path marked_;  // empty: there was no mark
};

// Write a file that only its owner can read (or as mode says, on Linux and macOS). An older file of
// that name stays as it is until the new one is complete.
void write_private(const std::filesystem::path& path, ByteView data, unsigned mode = 0600);

// Copy a file to "name~" next to it. The copy of a private file is private too.
void make_backup(const std::filesystem::path& path);

// Follow symbolic links, also when the last one points to a file that does not exist yet.
std::filesystem::path resolve(const std::filesystem::path& path);

namespace testing {
// Called before and after every call to the system with its name: "create", "write", "sync",
// "chmod", "rename" and so on. An error returned before the call is reported instead of making it.
using Hook = std::function<std::error_code(std::string_view call, bool after)>;
void set_hook(Hook hook);
}  // namespace testing

}  // namespace ded::files
