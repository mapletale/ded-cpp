// Recovery copies: unsaved text kept in the state folder until it is saved or refused.
//
// Every window writes only its own copies. While a window is open it holds a lock on a small file
// named after it, so another window can tell the copy of a text that is being edited right now from
// one left by a crash. Copies are never overwritten or deleted by a window that does not own them,
// unless the person decides so.
//
// The name of a copy is KEY@WINDOW-NUMBER.txt (.age if encrypted), with a .json file beside it that
// says which file it belongs to. KEY depends on the path of the file. The original ded uses the same
// files; its versions before 0.8.2 wrote KEY.txt and untitled-*.txt, and those are read too.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"
#include "shared_file.h"
#include "text_format.h"

namespace ded::recovery {

using std::filesystem::path;

inline constexpr const char* kUntitled = "untitled";

std::string key_of(const path& file);  // an empty path is a new document

// Any text as bytes, also with halves of character pairs in it.
Bytes pack(const std::vector<Text>& lines);
Text unpack(ByteView data);

struct About {
    path file;  // empty: a new document, or not known
    std::optional<Encoding> encoding;
    std::optional<LineEnd> line_end;
};

struct Copy {
    path base;  // without the extension
    std::string key;
    std::string window;

    explicit Copy(path base_name);
    // The file with the text; the newer one if a crash has left two. Empty if it is gone.
    path file() const;
    About about() const;
};

class Copies {
  public:
    // Write the text of a document. old: its previous copy. Throws std::system_error.
    Copy write(const std::optional<Copy>& old, const path& file, ByteView data, bool encrypted,
               const About& about);
    // Is the window that writes this copy still open?
    bool is_alive(const Copy& copy) const;
    bool is_mine(const Copy& copy) const { return !window_.empty() && copy.window == window_; }
    std::vector<Copy> all() const;                         // those with a text, the newest first
    std::vector<Copy> left(const std::string& key) const;  // of one file, by windows closed now
    void drop(const Copy& copy) const;
    // The window is closing. Copies that are left belong to nobody now.
    void close();

  private:
    void open();
    std::string window_;
    std::optional<files::FileLock> lock_;
    int count_ = 0;
};

path folder();

}  // namespace ded::recovery
