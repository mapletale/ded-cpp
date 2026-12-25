// Asking for a password on the command line, before the editor itself is running.
#pragma once

#include <optional>
#include <string>

namespace ded::console {

// Show the question and read a line without showing it. Nothing: the input has ended or was
// interrupted. Without a terminal the line is read from the standard input.
std::optional<std::string> ask_password(const std::string& question);

// Print UTF-8 text to the standard output and end the line.
void print_line(const std::string& text);
void print_error(const std::string& text);

}  // namespace ded::console
