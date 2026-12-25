#include "zip.h"

#include <zlib.h>

#include <algorithm>

namespace ded::zip {
namespace {

constexpr ByteView kFileMark("PK\3\4", 4);
constexpr ByteView kEntryMark("PK\1\2", 4);
constexpr ByteView kEndMark("PK\5\6", 4);
constexpr size_t kFileHeader = 30;
constexpr size_t kEntryHeader = 46;
constexpr size_t kEndHeader = 22;
constexpr size_t kLongestComment = 65535;

enum Method : unsigned { stored = 0, deflated = 8 };

uint64_t number(ByteView data, size_t at, size_t bytes) {
    uint64_t out = 0;
    for (size_t i = 0; i < bytes; ++i) {
        out |= static_cast<uint64_t>(static_cast<unsigned char>(data[at + i])) << (8 * i);
    }
    return out;
}

void add_number(Bytes& out, uint64_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) {
        out += static_cast<char>((value >> (8 * i)) & 0xFF);
    }
}

uint32_t checksum_of(ByteView data) {
    return static_cast<uint32_t>(
        crc32(0, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
}

Bytes inflate_all(ByteView packed, uint64_t size) {
    Bytes out(static_cast<size_t>(size), '\0');
    char nothing = 0;
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        throw std::bad_alloc();
    }
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(packed.data()));  // zlib does not write there
    stream.avail_in = static_cast<uInt>(packed.size());
    stream.next_out = reinterpret_cast<Bytef*>(out.empty() ? &nothing : out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    const int result = inflate(&stream, Z_FINISH);
    const bool complete = stream.total_out == size;
    inflateEnd(&stream);
    if (result != Z_STREAM_END || !complete) {
        throw Error("the archive is damaged");
    }
    return out;
}

Bytes deflate_all(ByteView data) {
    z_stream stream{};
    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw std::bad_alloc();
    }
    Bytes out(deflateBound(&stream, static_cast<uLong>(data.size())), '\0');
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef*>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    deflate(&stream, Z_FINISH);
    out.resize(stream.total_out);
    deflateEnd(&stream);
    return out;
}

}  // namespace

Reader::Reader(ByteView data) : data_(data) {
    if (data.size() < kEndHeader) {
        throw Error("the archive is damaged");
    }
    const size_t from = data.size() - std::min(data.size(), kEndHeader + kLongestComment);
    const size_t end = data.rfind(kEndMark, data.size() - kEndHeader);
    if (end == ByteView::npos || end < from) {
        throw Error("the archive is damaged");
    }
    const uint64_t length = number(data, end + 12, 4);
    const uint64_t start = number(data, end + 16, 4);
    if (length > end || start > end - length) {
        throw Error("the archive is damaged");
    }
    shift_ = end - length - start;
    size_t at = end - static_cast<size_t>(length);
    while (at + kEntryHeader <= end && data.substr(at, 4) == kEntryMark) {
        const size_t name = static_cast<size_t>(number(data, at + 28, 2));
        const size_t rest = static_cast<size_t>(number(data, at + 30, 2) + number(data, at + 32, 2));
        if (at + kEntryHeader + name > end) {
            throw Error("the archive is damaged");
        }
        entries_.push_back({std::string(data.substr(at + kEntryHeader, name)),
                            static_cast<unsigned>(number(data, at + 8, 2)),
                            static_cast<unsigned>(number(data, at + 10, 2)),
                            static_cast<uint32_t>(number(data, at + 16, 4)), number(data, at + 20, 4),
                            number(data, at + 24, 4), number(data, at + 42, 4)});
        names_.push_back(entries_.back().name);
        at += kEntryHeader + name + rest;
    }
}

const Reader::Entry* Reader::find(const std::string& name) const {
    const auto found = std::find_if(entries_.rbegin(), entries_.rend(),
                                    [&](const Entry& entry) { return entry.name == name; });
    return found == entries_.rend() ? nullptr : &*found;
}

std::optional<Bytes> Reader::read(const std::string& name) const {
    const Entry* entry = find(name);
    if (entry == nullptr) {
        return std::nullopt;
    }
    if ((entry->flags & 1U) != 0) {
        throw Error("the archive is encrypted");
    }
    if (entry->size > left_) {
        throw Error("the file in the archive is too large");
    }
    const uint64_t at = entry->offset + shift_;
    if (at + kFileHeader > data_.size() || data_.substr(static_cast<size_t>(at), 4) != kFileMark) {
        throw Error("the archive is damaged");
    }
    const auto header = static_cast<size_t>(at);
    const uint64_t start = at + kFileHeader + number(data_, header + 26, 2) + number(data_, header + 28, 2);
    if (start > data_.size() || entry->packed > data_.size() - start) {
        throw Error("the archive is damaged");
    }
    const ByteView packed = data_.substr(static_cast<size_t>(start), static_cast<size_t>(entry->packed));
    Bytes out;
    if (entry->method == stored) {
        out = packed;
    } else if (entry->method == deflated) {
        out = inflate_all(packed, entry->size);
    } else {
        throw Error("the archive is packed in an unknown way");
    }
    if (checksum_of(out) != entry->checksum) {
        throw Error("the archive is damaged");
    }
    left_ -= std::min<uint64_t>(left_, out.size());
    return out;
}

Bytes pack(const std::vector<File>& files) {
    Bytes out;
    Bytes directory;
    for (const File& file : files) {
        const Bytes packed = deflate_all(file.data);
        Bytes common;  // the same part of both headers
        add_number(common, 20, 2);
        add_number(common, 0x800, 2);  // the name is in UTF-8
        add_number(common, deflated, 2);
        add_number(common, 0, 2);
        add_number(common, 0x21, 2);  // January 1, 1980: the same text gives the same file
        add_number(common, checksum_of(file.data), 4);
        add_number(common, packed.size(), 4);
        add_number(common, file.data.size(), 4);
        add_number(common, file.name.size(), 2);
        add_number(common, 0, 2);
        directory += kEntryMark;
        add_number(directory, 20, 2);
        directory += common;
        add_number(directory, 0, 6);  // no comment, the first disk, no attributes
        add_number(directory, 0, 4);
        add_number(directory, out.size(), 4);
        directory += file.name;
        out += kFileMark;
        out += common;
        out += file.name;
        out += packed;
    }
    const size_t start = out.size();
    out += directory;
    out += kEndMark;
    add_number(out, 0, 4);
    add_number(out, files.size(), 2);
    add_number(out, files.size(), 2);
    add_number(out, directory.size(), 4);
    add_number(out, start, 4);
    add_number(out, 0, 2);
    return out;
}

}  // namespace ded::zip
