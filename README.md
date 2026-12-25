# Dornix Editor (ded) in C++

A rewrite of [Dornix Editor](https://github.com/mapletale/dornix-editor), a console text editor for
Linux, Windows and macOS, from Python to C++.

The rewrite is in progress. The editor itself is not here yet; what works is the ground under it:

- reading and writing text in UTF-8, UTF-16, Windows-1251, KOI8-R, CP866 and other encodings, byte for byte
- saving that leaves either the old file or the new one, whatever goes wrong
- files encrypted with a password in the open [age](https://age-encryption.org) format, the same as in the
  Python version
- all editing commands: selections and column blocks, undo, search with regular expressions, formatting, folding,
  the line filter, line drawing
- the terminal: keys with any modifiers in any keyboard layout, the mouse, pastes, windows of any size, color themes,
  the clipboard of the system; no curses library and no database of terminals

```sh
ded --check diary.txt    # check that an encrypted file can be read in full
```

`ded --check FILE...` returns 1 if any of the files cannot be read and prints the reason: `password`, `damaged`,
`format` (the header is damaged), `version` (a newer age format), `recipient` (encrypted for a key), `work` or
`memory` (checking the password needs too much memory; 256 MB is normal).

## Building

You need CMake 3.25, Ninja and a compiler with C++20: GCC 13, Clang 18, Xcode 16 or Visual Studio 2022.

With [vcpkg](https://github.com/microsoft/vcpkg), which gets the exact versions of the libraries that the tests use:

```sh
export VCPKG_ROOT=/path/to/vcpkg
cmake --preset vcpkg            # on Windows: vcpkg-windows
cmake --build --preset vcpkg
```

With the libraries of the system (libsodium, utf8proc, PCRE2 with 32-bit characters,
doctest, nlohmann-json and pkg-config):

```sh
cmake --preset system
cmake --build --preset system
```

The program is `build/<preset>/ded`.

## Testing

```sh
ctest --test-dir build/system --output-on-failure
```

`tests/interop` compares this program with the original ded and with the `age` program:

```sh
pip install -r tests/interop/requirements.txt
cd tests/interop
DED=$PWD/../../build/system/ded DED_TESTTOOL=$PWD/../../build/system/tests/ded_testtool pytest -n auto
```

Random editing sessions run in both programs, and the documents are compared after every command. `DED_FUZZ=5000`
makes the search longer.

## License

[MIT](LICENSE). The files in `tests/interop/age-testkit.zip` come from
[C2SP/CCTV](https://github.com/C2SP/CCTV/tree/main/age).
