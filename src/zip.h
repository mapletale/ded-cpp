// ZIP archives in memory: books are read from them, DOCX files are written as them.
#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "bytes.h"

namespace ded::zip {

class Error : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline constexpr uint64_t kLargestFile = uint64_t{256} << 20;  // unpacked; protects from "zip bombs"

class Reader {
  public:
    // The data must live as long as the reader. Throws Error if it is not an archive.
    explicit Reader(ByteView data);

    const std::vector<std::string>& names() const { return names_; }
    bool contains(const std::string& name) const { return find(name) != nullptr; }
    // Nothing if there is no such file. Throws Error if it is damaged, encrypted or too large.
    std::optional<Bytes> read(const std::string& name) const;

  private:
    struct Entry {
        std::string name;
        unsigned flags;
        unsigned method;
        uint32_t checksum;
        uint64_t packed;
        uint64_t size;
        uint64_t offset;
    };
    const Entry* find(const std::string& name) const;

    ByteView data_;
    std::vector<Entry> entries_;
    std::vector<std::string> names_;
    uint64_t shift_ = 0;  // of all offsets, if something stands before the archive
};

struct File {
    std::string name;
    Bytes data;
};
Bytes pack(const std::vector<File>& files);

}  // namespace ded::zip
