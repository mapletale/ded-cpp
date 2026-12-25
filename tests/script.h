#pragma once

#include "bytes.h"

// Runs editing commands from a JSON file and returns the state of the document after every one.
ded::Bytes run_script(ded::ByteView json);
// The same for functions of textutil and unicode over many texts.
ded::Bytes run_functions(ded::ByteView json);
