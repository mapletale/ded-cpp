// SHA-1, only for the names of recovery copies: the original ded makes them this way. Not for
// protecting anything.
#pragma once

#include <string>

#include "bytes.h"

namespace ded {

std::string sha1_hex(ByteView data);

}  // namespace ded
