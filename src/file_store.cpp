#include "file_store.h"

#include <utility>

#include "file_system.h"
#include "i18n.h"

namespace ded::files {
namespace {

testing::Hook g_hook;  // NOLINT: only tests set it

std::filesystem::path folder_of(const std::filesystem::path& path) {
    return path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
}

// Removes the temporary file unless it was swapped in.
class Temporary {
  public:
    explicit Temporary(std::filesystem::path path) : path_(std::move(path)) {}
    Temporary(const Temporary&) = delete;
    Temporary& operator=(const Temporary&) = delete;
    ~Temporary() {
        if (!path_.empty()) {
            sys::remove(path_);
        }
    }
    const std::filesystem::path& path() const { return path_; }
    void keep() { path_.clear(); }

  private:
    std::filesystem::path path_;
};

// Write a temporary file next to the target and swap it in, so a crash cannot leave half a file.
// Returns false if the folder does not allow it for an existing file.
bool replace_file(const std::filesystem::path& real, ByteView data, const std::optional<sys::Info>& old,
                  std::optional<unsigned> mode) {
    const std::filesystem::path folder = folder_of(real);
    std::optional<std::pair<sys::File, std::filesystem::path>> created;
    try {
        created.emplace(sys::create_temporary(folder));
    } catch (const std::system_error& error) {
        if (old && sys::is_replace_refused(error.code())) {
            return false;
        }
        throw;
    }
    // Destroyed after the file is closed: Windows does not delete open files
    Temporary temporary(created->second);
    {
        sys::File file = std::move(created->first);
        file.write_all(data);
        if (file.info().stamp.size != data.size()) {
            sys::fail(std::make_error_code(std::errc::io_error), "write");
        }
        file.sync();
        file.close();
    }
    if (mode) {
        sys::set_mode(temporary.path(), *mode);
    } else if (old) {
        sys::copy_attributes(real, temporary.path());
        sys::set_mode(temporary.path(), old->mode);
    } else {
        sys::set_mode(temporary.path(), sys::mode_of_new_files());
    }
    try {
        sys::rename(temporary.path(), real);
    } catch (const std::system_error& error) {
        if (old && sys::is_replace_refused(error.code())) {
            return false;
        }
        throw;
    }
    temporary.keep();
    sys::sync_folder(folder);
    return true;
}

void rewrite(const std::filesystem::path& real, ByteView data) {
    sys::File file = sys::open_to_change(real);
    file.truncate(data.size());
    file.write_all(data);
    if (file.info().stamp.size != data.size()) {
        sys::fail(std::make_error_code(std::errc::io_error), "write");
    }
    file.sync();
    file.close();
}

// Write into the existing file; if this fails (a full disk), put the old content back.
void overwrite_file(const std::filesystem::path& real, ByteView data) {
    const Bytes old = sys::open_to_change(real).read_all();
    try {
        rewrite(real, data);
    } catch (const std::system_error& error) {
        try {
            rewrite(real, old);
        } catch (const std::system_error&) {
            throw DamagedFile(error.code(),
                              tr("Writing has failed, and the old content could not be put back"));
        }
        throw;
    }
}

}  // namespace

std::optional<Stamp> stamp(const std::filesystem::path& path) {
    try {
        const auto info = sys::info(path);
        return info ? std::optional(info->stamp) : std::nullopt;
    } catch (const std::system_error&) {
        return std::nullopt;
    }
}

Content read(const std::filesystem::path& path) {
    const sys::File file = sys::open_to_read(path);
    const Stamp before = file.info().stamp;
    return {file.read_all(), before};
}

void store(const std::filesystem::path& path, ByteView data, const std::function<void()>& before_overwrite) {
    const std::filesystem::path real = resolve(path);
    const std::optional<sys::Info> old = sys::info(real);
    if (old && !old->regular) {
        throw std::system_error(std::make_error_code(std::errc::invalid_argument),
                                tr("This is not an ordinary file"));
    }
    if ((old && old->links > 1) || !replace_file(real, data, old, std::nullopt)) {
        if (before_overwrite) {
            before_overwrite();
        }
        overwrite_file(real, data);
    }
}

Unprotected::Unprotected(const std::filesystem::path& path) {
    std::filesystem::path real = resolve(path);
    if (sys::set_read_only(real, false)) {
        marked_ = std::move(real);
    }
}

Unprotected::~Unprotected() {
    if (!marked_.empty()) {
        sys::set_read_only(marked_, true);
    }
}

void write_private(const std::filesystem::path& path, ByteView data, unsigned mode) {
    replace_file(path, data, std::nullopt, mode);
}

void make_backup(const std::filesystem::path& path) {
    const std::filesystem::path real = resolve(path);
    std::filesystem::path backup = real;
    backup += "~";
    const sys::File file = sys::open_to_read(real);
    write_private(backup, file.read_all(), file.info().mode & 0777U);
}

std::filesystem::path resolve(const std::filesystem::path& path) {
    std::filesystem::path current = std::filesystem::absolute(path);
    for (int depth = 0; depth < 40; ++depth) {
        std::error_code error;
        if (!std::filesystem::is_symlink(std::filesystem::symlink_status(current, error))) {
            const std::filesystem::path folder =
                std::filesystem::weakly_canonical(current.parent_path(), error);
            return error ? current : folder / current.filename();
        }
        const std::filesystem::path target = std::filesystem::read_symlink(current);
        current = target.is_absolute() ? target : current.parent_path() / target;
    }
    throw std::system_error(std::make_error_code(std::errc::too_many_symbolic_link_levels), path.string());
}

namespace sys {

void step(const char* call) {
    if (g_hook) {
        if (const std::error_code error = g_hook(call, false)) {
            fail(error, call);
        }
    }
}

void done(const char* call) {
    if (g_hook) {
        g_hook(call, true);
    }
}

bool is_tested() {
    return static_cast<bool>(g_hook);
}

void fail(const std::error_code& error, const char* call) {
    throw std::system_error(error, call);
}

}  // namespace sys

namespace testing {
void set_hook(Hook hook) {
    g_hook = std::move(hook);
}
}  // namespace testing

}  // namespace ded::files
