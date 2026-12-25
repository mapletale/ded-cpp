// The text of HTML pages, as browsers and the html module of Python understand them: any text is a
// page, however broken it is.
#pragma once

#include <functional>
#include <vector>

#include "bytes.h"

namespace ded::html {

// "&lt;" and "&#60;" become "<", by the rules of HTML 5.
Text unescape(TextView text);
Text escape(TextView text, bool quotes = true);

struct Attribute {
    Text name, value;
};
struct Handler {
    // is_complete: "<br/>"
    std::function<void(const Text& tag, const std::vector<Attribute>& attributes, bool is_complete)> start;
    std::function<void(const Text& tag)> end;
    std::function<void(Text text)> text;
};
void parse(TextView page, const Handler& handler);

}  // namespace ded::html
