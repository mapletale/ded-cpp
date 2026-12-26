# Dornix Editor (ded) in C++

A console text editor for Linux, Windows and macOS: one program without other files. It is a rewrite in C++ of
[Dornix Editor](https://github.com/mapletale/dornix-editor), which is in Python, with everything that version 0.8.4
of it can do:

- windows, tabs, menus and dialogs in English, Russian and French, with the same keys, colors and settings files as
  in the Python version
- text in UTF-8, UTF-16, Windows-1251, KOI8-R, CP866 and other encodings, byte for byte
- saving that leaves either the old file or the new one, whatever goes wrong
- recovery copies: unsaved text comes back after a crash, also from one version to the other
- files encrypted with a password in the open [age](https://age-encryption.org) format, the same as in the
  Python version
- selections and column blocks, undo, search with regular expressions, formatting, folding, the line filter, line
  drawing, macros, bookmarks, word completion, the journal of saved files
- spelling in English, Russian and French, AutoCorrect, syntax colors
- comparing two texts side by side, a calculator, the sum of the numbers in a block, a hex view
- books in FB2, EPUB, DOCX, ODT, HTML, Markdown and plain text, in pages as in a real book
- export to HTML, RTF, DOCX and (with LibreOffice) PDF, printing

```sh
ded notes.txt todo.txt:12    # open two files, the second one at line 12
ded --diff old.txt new.txt    # compare two files
ded --read book.fb2.zip       # read a book
ded --check diary.txt    # check that an encrypted file can be read in full
```

`ded --check FILE...` returns 1 if any of the files cannot be read and prints the reason: `password`, `damaged`,
`format` (the header is damaged), `version` (a newer age format), `recipient` (encrypted for a key), `work` or
`memory` (checking the password needs too much memory; 256 MB is normal).

## Installing

Take the package for your system from [Releases](https://github.com/mapletale/ded-cpp/releases), unpack it and put `ded`
into a folder from `PATH`.

| Package | Where it runs |
|---|---|
| `linux-x64`, `linux-arm64` | any distribution with glibc 2.28 or later: Debian 10, Ubuntu 20.04, RHEL 8 and newer |
| `macos-arm64`, `macos-x64` | macOS 13.3 or later |
| `windows-x64` | Windows 10 or later, in Windows Terminal or the usual console |

`SHA256SUMS` has the checksums (`sha256sum -c --ignore-missing SHA256SUMS`). To check that a package was built from
this repository: `gh attestation verify ded-0.1.2-linux-x64.tar.gz --repo mapletale/ded-cpp`.

The programs are not signed with a paid certificate, so a system may warn about a file that a browser has downloaded.
On macOS, `xattr -d com.apple.quarantine ded` removes the warning.

The settings, the recovery copies and the journal are the same as those of the Python version.

## Building

You need CMake 3.25, Ninja and a compiler with C++20: GCC 13, Clang 18, Xcode 16 or Visual Studio 2022.

With [vcpkg](https://github.com/microsoft/vcpkg), which gets the exact versions of the libraries that the tests use:

```sh
export VCPKG_ROOT=/path/to/vcpkg
cmake --preset vcpkg            # on Windows: vcpkg-windows
cmake --build --preset vcpkg
```

With the libraries of the system (libsodium, utf8proc, PCRE2 with 32-bit characters, Hunspell,
zlib, doctest, nlohmann-json and pkg-config):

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

`tests/editor` runs the whole program in a pseudo-terminal, on Windows in a console without a window (ConPTY).
`test_same.py` sends the same keys to both programs and compares every screen: the text, the colors and the cursor. On
Windows the texts for it have no wide characters and no marks over letters, because the original cannot show them there.

```sh
cd tests/editor
DED=$PWD/../../build/system/ded pytest -n auto
```

### Long tests

`tests/fuzz` gives endless random input to the parts that read what other programs have made: books, encrypted and
other files, settings, keys from the terminal, and to the editor itself. It needs Clang:

```
cmake --preset fuzz && cmake --build --preset fuzz
python tests/fuzz/run.py build/fuzz --minutes 60
```

`tests/editor/test_interruptions.py` kills the program at random moments and lets the disk fill up: the text must
survive. `DED_FUZZ=200` makes 200 sessions, `DED_FUZZ_FIRST=1000` starts with another random number; both work for all
random sessions.

Actions → long tests does all this every night with other random numbers. What it has found is in its artifacts.

## Releasing

The version is in `CMakeLists.txt` and `vcpkg.json`, and what is new in it is in `docs/releases/<version>.md`. Then
Actions → release → Run workflow: it runs all the tests and publishes the packages that have passed them.

## License

[MIT](LICENSE). The libraries and dictionaries inside the program have their own licenses, see
[THIRD_PARTY.md](THIRD_PARTY.md). The files in `tests/interop/age-testkit.zip` come from
[C2SP/CCTV](https://github.com/C2SP/CCTV/tree/main/age).
