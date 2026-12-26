// What to tell the person about an error of the system.
#pragma once

#include <exception>
#include <string>
#include <system_error>

namespace ded {

// In UTF-8. On Windows std::error_code::message() is in the old encoding of the system instead: on a
// Russian Windows the words would come out as unreadable bytes.
std::string error_text(const std::error_code& error);
// Without the name of the call that has failed, which std::system_error::what() adds.
std::string error_text(const std::exception& error);

}  // namespace ded
