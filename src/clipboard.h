// The clipboard of the system: the Windows API, wl-copy, xclip, xsel, pbcopy.
#pragma once

#include <optional>

#include "packed_text.h"

namespace ded::clipboard {

// False: there is no clipboard, or it does not answer.
bool copy(const PackedText& text);
std::optional<Text> paste();

// The command OSC 52 for the terminal, which works in many of them, also over ssh. Empty if the text
// is too long for it.
Bytes terminal_sequence(const PackedText& text, bool inside_tmux);

}  // namespace ded::clipboard
