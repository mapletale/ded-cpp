// The text in formats of other programs.
#pragma once

#include <optional>
#include <stdexcept>

#include "bytes.h"

namespace ded::exporting {

class Error : public std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct NoOffice : Error {
    NoOffice() : Error("LibreOffice is not installed") {}
};

// Bytes that could not be decoded are shown as U+FFFD: other programs do not know our way to keep them.
Text without_broken_bytes(TextView text);

Bytes to_html(TextView text, TextView title);
Bytes to_rtf(TextView text);
Bytes to_docx(TextView text);
// With LibreOffice; takes seconds. Throws Error, NoOffice and std::system_error.
Bytes to_pdf(TextView text);

}  // namespace ded::exporting
