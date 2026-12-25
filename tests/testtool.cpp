// A command line for the Python tests in tests/interop: they compare this program with the original
// ded. Binary input and output go through files.
//
//   detect FILE                          print the encoding
//   text FILE ENCODING|auto OUT          write the text as UTF-32LE, print its properties
//   save FILE ENCODING|auto OUT          open and save
//   seal IN OUT PASSWORD_FILE WORK [-a]  encrypt
//   open IN OUT PASSWORD_FILE            decrypt, print "success" or the problem
//   script IN OUT                        run editing commands, see script.cpp
//   functions IN OUT                     call functions, see script.cpp
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "crypt.h"
#include "encodings.h"
#include "file_store.h"
#include "script.h"
#include "text_format.h"

using namespace ded;

namespace {

DecodedText load(const Bytes& data, const std::string& encoding) {
    return decode_text(data, encoding == "auto" ? std::nullopt : encodings::from_name(encoding));
}

int run(const std::vector<std::string>& args) {
    const std::string& command = args.at(0);
    const Bytes data = files::read(args.at(1)).data;
    if (command == "detect") {
        std::cout << encodings::codec_name(encodings::detect(data)) << "\n";
    } else if (command == "text") {
        const DecodedText text = load(data, args.at(2));
        Bytes out;
        bool first = true;
        for (const Text& line : text.lines) {
            const Text whole = (first ? Text() : Text(1, U'\n')) + line;
            first = false;
            for (const char32_t ch : whole) {
                for (unsigned shift = 0; shift < 32; shift += 8) {
                    out.push_back(static_cast<char>((ch >> shift) & 0xFFU));
                }
            }
        }
        files::store(args.at(3), out);
        std::cout << encodings::codec_name(text.format.encoding) << " "
                  << static_cast<int>(text.format.line_end) << " " << text.mixed_line_ends << " "
                  << text.lossy << "\n";
    } else if (command == "save") {
        const DecodedText text = load(data, args.at(2));
        files::store(args.at(3), encode_text(text.lines, text.format));
    } else if (command == "script") {
        files::store(args.at(2), run_script(data));
    } else if (command == "functions") {
        files::store(args.at(2), run_functions(data));
    } else if (command == "seal") {
        crypt::testing::set_default_work(std::stoi(args.at(4)));
        crypt::Lock lock(files::read(args.at(3)).data, {.work = 0, .armored = args.size() > 5});
        files::store(args.at(2), lock.seal(data));
    } else if (command == "open") {
        try {
            files::store(args.at(2), crypt::unlock(data, ByteView(files::read(args.at(3)).data)).plain);
            std::cout << "success\n";
        } catch (const crypt::Damaged& damaged) {
            files::store(args.at(2), damaged.plain);
            std::cout << "damaged\n";
        } catch (const crypt::Error& error) {
            std::cout << crypt::to_string(error.problem) << "\n";
        }
    } else {
        return 2;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run({argv + 1, argv + argc});
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
