// Printing with the print system of the computer.
#pragma once

#include <stdexcept>
#include <vector>

#include "bytes.h"

namespace ded::printing {

class Error : public std::runtime_error {  // the words of the print system
    using std::runtime_error::runtime_error;
};
struct NoSystem : Error {
    NoSystem() : Error("no print system") {}
};

// Names of the printers; empty if they are not known. On Windows the system chooses the printer.
std::vector<Text> printers();

// Throws Error, NoSystem and std::system_error. An empty name of the printer is the default one.
void print(TextView text, const Text& printer, int copies);

}  // namespace ded::printing
