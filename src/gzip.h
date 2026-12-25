// Unpacking what gzip has packed.
#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include "bytes.h"

namespace ded::gzip {

std::optional<Bytes> unpack(std::span<const unsigned char> packed);  // nothing if it is damaged
// Is this the content that was packed? Compares the size and the checksum, without unpacking.
bool is_content(std::span<const unsigned char> packed, ByteView content);

}  // namespace ded::gzip
