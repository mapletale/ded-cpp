// A small XML parser for books: a tree of elements, without namespaces and declarations.
#pragma once

#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "bytes.h"

namespace ded::xml {

class Error : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Element {
    std::string name;  // with the prefix: "w:p"
    std::vector<std::pair<std::string, Text>> attributes;
    Text text;  // before the first child
    std::vector<Element> children;
    Text tail;  // after the end of the element, inside its parent

    std::string_view local_name() const;  // "p"
    const Element* child(std::string_view local) const;
    std::vector<const Element*> all_children(std::string_view local) const;
    // The value, or null. The name is exactly as in the file.
    const Text* attribute(std::string_view full_name) const;
    const Text* local_attribute(std::string_view local) const;  // with any prefix
    Text all_text() const;                                      // of the element and everything in it
    // The element itself and everything in it, in the order of the text.
    void visit(const std::function<void(const Element&)>& action) const;
};

// Throws Error. Namespaces that were not declared and characters that XML does not allow are not errors.
Element parse(TextView text);

}  // namespace ded::xml
