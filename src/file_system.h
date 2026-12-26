// Thin wrappers around the calls to the system that file_store.cpp needs. Each of them can be made
// to fail by the tests. There is one implementation for POSIX and one for Windows.
#pragma once

#include <filesystem>
#include <memory>
#include <optional>

#include "bytes.h"
#include "file_store.h"

namespace ded::files::sys {

using std::filesystem::path;

struct Info {
    bool regular = false;
    uint64_t links = 1;
    Stamp stamp;
    unsigned mode = 0;   // POSIX permissions
    unsigned owner = 0;  // POSIX
    unsigned group = 0;
};

// An open file, closed by the destructor.
class File {
  public:
    explicit File(intptr_t handle) : handle_(handle) {}
    File(File&& other) noexcept;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File& operator=(File&&) = delete;
    ~File();

    Info info() const;
    Bytes read_all() const;
    void write_all(ByteView data) const;
    void truncate(uint64_t size) const;
    // Wait until the data has reached the disk. Disks that do not know this command are accepted.
    void sync() const;
    // Close and report errors that show up only now (network disks).
    void close();

  private:
    intptr_t handle_;
};

std::optional<Info> info(const path& name);  // nothing if there is no such file
File open_to_read(const path& name);
File open_to_change(const path& name);
// A new empty file with a name of its own that only the owner can read.
std::pair<File, path> create_temporary(const path& folder);
path create_temporary_folder(const path& folder);  // also only for the owner

void set_mode(const path& name, unsigned mode);          // ignores disks without permissions
void copy_attributes(const path& from, const path& to);  // owner, access lists and so on; best effort
unsigned mode_of_new_files();
// The mark of a file on Windows. Returns whether it has changed; never elsewhere.
bool set_read_only(const path& name, bool wanted) noexcept;
void rename(const path& from, const path& to);
void remove(const path& name) noexcept;
void sync_folder(const path& folder) noexcept;

// The folder does not let us create or swap files, but the file itself may still be writable.
bool is_replace_refused(const std::error_code& error);

// For the implementations: let the tests see a call. Throws what they want to happen.
void step(const char* call);
void done(const char* call);
// Is there a hook? Then data is written in halves, so that a process can be stopped between them.
bool is_tested();

[[noreturn]] void fail(const std::error_code& error, const char* call);

}  // namespace ded::files::sys
