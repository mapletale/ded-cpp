// The folders of the user are moved to a temporary one for the time of a test.
#pragma once

#include <cstdlib>

#include "helpers.h"

class UserFolders {
  public:
    UserFolders() {
        for (const char* folder : {"home", "config", "state", "data", "work"}) {
            std::filesystem::create_directory(root / folder);
        }
        set("HOME", root / "home");
        set("USERPROFILE", root / "home");
        set("XDG_CONFIG_HOME", root / "config");
        set("APPDATA", root / "config");
        set("XDG_STATE_HOME", root / "state");
        set("XDG_DATA_HOME", root / "data");
        set("LOCALAPPDATA", root / "state");
        // The journal skips temporary files, and all of this is in the temporary folder
        set("TMPDIR", root / "tmp");
        set("TEMP", root / "tmp");
        set("TMP", root / "tmp");
        std::filesystem::create_directory(root / "tmp");
    }
    UserFolders(const UserFolders&) = delete;
    UserFolders& operator=(const UserFolders&) = delete;
    ~UserFolders() {
        for (const auto& [name, value] : before_) {
            put(name, value);
        }
    }
    std::filesystem::path work(const std::filesystem::path& name) const { return root / "work" / name; }

    const TempFolder root;

  private:
    static void put(const std::string& name, const std::string& value) {
#ifdef _WIN32
        ::_putenv_s(name.c_str(), value.c_str());
#else
        value.empty() ? ::unsetenv(name.c_str()) : ::setenv(name.c_str(), value.c_str(), 1);
#endif
    }
    void set(const std::string& name, const std::filesystem::path& value) {
        const char* old = std::getenv(name.c_str());  // NOLINT
        before_.emplace_back(name, old != nullptr ? old : "");
        put(name, value.string());
    }

    std::vector<std::pair<std::string, std::string>> before_;
};
