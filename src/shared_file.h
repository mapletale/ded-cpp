// Small files that several ded windows use at the same time.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <utility>

#include "bytes.h"

namespace ded::files {

// A lock on a file, held until it is destroyed. The system takes it away when the process ends,
// however that happens.
class FileLock {
  public:
    enum class Result { locked, busy, missing, unknown };
    // Lock a file without waiting. create: make the file if there is none. busy: another process
    // holds it. unknown: the file cannot be opened. A disk that cannot lock counts as locked.
    static Result take(const std::filesystem::path& name, bool create, std::optional<FileLock>& lock);

    FileLock(FileLock&& other) noexcept : handle_(std::exchange(other.handle_, -1)) {}
    FileLock& operator=(FileLock&& other) noexcept {
        std::swap(handle_, other.handle_);
        return *this;
    }
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    ~FileLock();

  private:
    explicit FileLock(intptr_t handle) : handle_(handle) {}
    intptr_t handle_;
};

// Add a line to the end of a file in one piece; the file is made if there is none, for its owner
// only. A last line that was cut short is ended first. Throws std::system_error.
void append_line(const std::filesystem::path& name, ByteView line);

// Make a folder with all folders above it; only the owner can look into it.
void create_private_folder(const std::filesystem::path& name);

}  // namespace ded::files
