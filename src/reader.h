// The reading mode: a book in pages, one or two side by side.
#pragma once

#include <optional>

#include "books.h"
#include "config.h"
#include "ui.h"

namespace ded {

// Show the book until the person closes it. The place is a chapter (row) and a block in it (col).
// The settings of the look are changed in the config, saving it is up to the caller.
Position read_book(Ui& ui, const books::Book& book, std::optional<Position> place, Config& config);

}  // namespace ded
