#include "gzip.h"

#include <zlib.h>

#include <array>

namespace ded::gzip {
namespace {

constexpr size_t kTrailer = 8;  // the checksum and the size of the content

uint32_t number_at(std::span<const unsigned char> data, size_t at) {
    uint32_t out = 0;
    for (size_t i = 0; i < 4; ++i) {
        out |= static_cast<uint32_t>(data[at + i]) << (8 * i);
    }
    return out;
}

}  // namespace

std::optional<Bytes> unpack(std::span<const unsigned char> packed) {
    z_stream stream{};
    if (inflateInit2(&stream, 15 + 16) != Z_OK) {  // 16: gzip and nothing else
        return std::nullopt;
    }
    stream.next_in = const_cast<unsigned char*>(packed.data());  // zlib does not write there
    stream.avail_in = static_cast<uInt>(packed.size());
    Bytes out;
    std::array<unsigned char, 65536> piece;
    int result = Z_OK;
    while (result == Z_OK) {
        stream.next_out = piece.data();
        stream.avail_out = static_cast<uInt>(piece.size());
        result = inflate(&stream, Z_NO_FLUSH);
        out.append(reinterpret_cast<const char*>(piece.data()), piece.size() - stream.avail_out);
    }
    inflateEnd(&stream);
    return result == Z_STREAM_END ? std::optional(std::move(out)) : std::nullopt;
}

bool is_content(std::span<const unsigned char> packed, ByteView content) {
    if (packed.size() < kTrailer || number_at(packed, packed.size() - 4) != (content.size() & 0xFFFFFFFF)) {
        return false;
    }
    const uLong sum =
        crc32(0, reinterpret_cast<const unsigned char*>(content.data()), static_cast<uInt>(content.size()));
    return sum == number_at(packed, packed.size() - kTrailer);
}

}  // namespace ded::gzip
