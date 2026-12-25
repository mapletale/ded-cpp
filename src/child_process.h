// Running other programs: never through a shell, and never waiting for them longer than asked.
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "bytes.h"

namespace ded::process {

struct Options {
    ByteView input = {};
    bool keep_output = false;  // both are sent to nowhere otherwise
    bool keep_errors = false;
    std::chrono::milliseconds patience{1000};
};
struct Result {
    int exit_code = 0;  // -1: ended by a signal
    Bytes output;
    Bytes errors;
};

// The full name of a program from the folders in PATH.
std::optional<std::filesystem::path> find(const std::string& name);

// Run a program and wait for its end. Nothing if it cannot be started or has not ended in time: then
// it is stopped. The program is not connected to the terminal.
std::optional<Result> run(const std::vector<std::filesystem::path>& command, const Options& options);

}  // namespace ded::process
