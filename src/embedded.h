// Files that are a part of the program; the source is made by cmake/EmbedFiles.cmake.
#pragma once

#include <span>
#include <string_view>

namespace ded::embedded {

struct File {
    std::string_view name;
    std::span<const unsigned char> data;
};
std::span<const File> files();

}  // namespace ded::embedded
