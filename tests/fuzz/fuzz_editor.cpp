// The whole editor with random keys, mouse clicks, pastes, sizes of the window and failing disks.
//
// It writes files wherever a random name leads, so run it as a user who may not change anything else.
#include <algorithm>

#include "../user_folders.h"
#include "config.h"
#include "crypt.h"
#include "editor.h"
#include "file_store.h"
#include "fuzz.h"
#include "sysinfo.h"

using namespace ded;
namespace fs = std::filesystem;

namespace {

constexpr char32_t kFirstCommand = 0x2800;  // characters bound to all commands, one after another

std::vector<std::string> command_names() {
    std::vector<std::string> out;
    for (const auto& [name, action] : Editor::commands()) {
        if (name != "quit") {
            out.push_back(name);
        }
    }
    return out;
}

constexpr const char* kKeys[] = {"\r",
                                 "\r",
                                 "\r",
                                 "\x1b",
                                 "\x1b",
                                 "\t",
                                 "\x7f",
                                 " ",
                                 "y",
                                 "n",
                                 "a",
                                 "\x1b[A",
                                 "\x1b[B",
                                 "\x1b[C",
                                 "\x1b[D",
                                 "\x1b[H",
                                 "\x1b[F",
                                 "\x1b[5~",
                                 "\x1b[6~",
                                 "\x1b[3~",
                                 "\x1b[2~",
                                 "\x1b[Z",
                                 "\x1b[21~",
                                 "\x1b[1;2A",
                                 "\x1b[1;2B",
                                 "\x1b[1;2C",
                                 "\x1b[1;2D",
                                 "\x1b[1;2F",
                                 "\x1b[1;2H",
                                 "\x1b[1;4A",
                                 "\x1b[1;4B",
                                 "\x1b[1;4C",
                                 "\x1b[1;4D",
                                 "\x1b[1;5A",
                                 "\x1b[1;5B",
                                 "\x1b[1;5C",
                                 "\x1b[1;5D",
                                 "\x1b[1;5F",
                                 "\x1b[1;5H",
                                 "\x1b"
                                 "2",
                                 "\x1b"
                                 "0",
                                 "\x01",
                                 "\x1a",
                                 "\x1a",
                                 "\x19",
                                 "\x13",
                                 "\x0e",
                                 "\x17",
                                 "\x15",
                                 "\x0c"};
constexpr const char* kWords[] = {
    "a.txt",    "b.fb2",  "c.age",   "d.bin",  "new.txt", "e.cpp",   "nofolder/x", ".",
    "..",       "\\w+",   "(a)|b",   "\\1x",   "12",      "0",       "-1",         "99999999999999999999",
    "Слово ",   "日本語", "e\u0301", "\u202E", "2+2=",    "# Title", "password",   "utf-8",
    "\xff\xfe", "teh ",   "\"",      " -- ",   "{",       ")"};

class FakeTerminal final : public Terminal {
  public:
    FakeTerminal(FuzzedDataProvider& input, size_t commands) : input_(input), commands_(commands) {
        kind_.colors = input.PickValueInArray({ColorDepth::mono, ColorDepth::basic, ColorDepth::full});
        size_ = {input.ConsumeIntegralInRange(1, 40), input.ConsumeIntegralInRange(1, 100)};
    }

    Input read(std::chrono::milliseconds timeout) override {
        Input out;
        if (input_.remaining_bytes() == 0 || ++reads_ > 3000) {
            out.stop = true;
            return out;
        }
        const int kind = input_.ConsumeIntegralInRange(0, 255);
        if (kind < 110) {
            const auto command =
                static_cast<char32_t>(input_.ConsumeIntegralInRange<size_t>(0, commands_ - 1));
            unicode::append_utf8(out.data, kFirstCommand + command);
        } else if (kind < 200) {
            out.data = input_.PickValueInArray(kKeys);
        } else if (kind < 222) {
            out.data = input_.PickValueInArray(kWords);
        } else if (kind < 234) {
            const int button = input_.PickValueInArray({0, 0, 0, 1, 2, 32, 64, 65, 4});
            const int row = input_.ConsumeIntegralInRange(1, size_.rows + 1);
            const int col = input_.ConsumeIntegralInRange(1, size_.cols + 1);
            const char* end = input_.ConsumeBool() ? "M" : "m";
            out.data = "\x1b[<" + std::to_string(button) + ";" + std::to_string(col) + ";" +
                       std::to_string(row) + end;
        } else if (kind < 240) {
            out.data = "\x1b[200~" + input_.ConsumeRandomLengthString(200) + "\x1b[201~";
        } else if (kind < 244) {
            size_ = {input_.ConsumeIntegralInRange(1, 60), input_.ConsumeIntegralInRange(1, 200)};
            out.resized = true;
        } else if (kind < 248) {
            out.data = input_.ConsumeRandomLengthString(20);
        } else if (kind == 248) {  // another program changes a file
            spill("a.txt", input_.ConsumeRandomLengthString(100));
        } else if (kind == 249) {
            std::error_code ignored;
            fs::remove("a.txt", ignored);
        } else if (timeout.count() < 0) {
            out.data = "\x1b";
        }
        return out;  // possibly nothing: the time is over
    }
    void write(ByteView data) override { REQUIRE(data.size() < 10'000'000); }
    ScreenSize size() const override { return size_; }

  private:
    FuzzedDataProvider& input_;
    size_t commands_;
    ScreenSize size_;
    int reads_ = 0;
};

// The settings that decide what is drawn and how
void write_settings(FuzzedDataProvider& input, const std::vector<std::string>& names) {
    Config config;
    for (bool Config::* setting :
         {&Config::expand_tabs, &Config::auto_wrap, &Config::line_numbers, &Config::show_whitespace,
          &Config::show_margin, &Config::fkey_bar, &Config::backup, &Config::word_wrap, &Config::syntax,
          &Config::autocorrect, &Config::ruler, &Config::folding, &Config::journal}) {
        config.*setting = input.ConsumeBool();
    }
    config.spell_check = false;  // loading the dictionaries takes longer than everything else
    config.spell_languages = {};
    config.language = input.PickValueInArray({"en", "ru", "fr"});
    config.theme = input.PickValueInArray({"modern", "lexicon", "light", "terminal"});
    config.tab_width = input.ConsumeIntegralInRange(1, 8);
    fs::create_directories(config::folder());
    config.save();
    Json::Object keys;
    for (size_t i = 0; i < names.size(); ++i) {
        keys.emplace_back(Text(1, kFirstCommand + static_cast<char32_t>(i)), unicode::from_utf8(names[i]));
    }
    config::save("keys.json", Json(std::move(keys)));
}

void clean(const fs::path& folder) {
    for (const auto& entry : fs::directory_iterator(folder)) {
        fs::remove_all(entry.path());
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    static const UserFolders folders;
    static const std::vector<std::string> names = command_names();
    static const bool prepared = [] {
        ::setenv("PATH", "/nowhere", 1);  // no printing, clipboard and LibreOffice
        ::unsetenv("DISPLAY");
        ::unsetenv("WAYLAND_DISPLAY");
        crypt::testing::set_default_work(1);
        return true;
    }();
    static_cast<void>(prepared);
    for (const char* folder : {"home", "config", "state", "data", "work"}) {
        clean(folders.root / folder);
    }
    fs::current_path(folders.root / "work");

    FuzzedDataProvider input(bytes, size);
    write_settings(input, names);
    spill("a.txt", input.ConsumeRandomLengthString(600));
    spill("b.fb2",
          "<FictionBook><body><section><title><p>One</p></title><p>Some text</p></section>"
          "<section><p>More of the text</p></section></body></FictionBook>");
    static const Bytes sealed = crypt::Lock("password").seal("secret text\n");
    spill("c.age", sealed);
    spill("d.bin", Bytes("\0\1\2text", 7));
    spill("e.cpp", "int main() {\n    return 0;  // end\n}\n");
    EditorOptions options;
    for (const char* name : {"a.txt", "e.cpp", "c.age"}) {
        if (input.ConsumeBool()) {
            options.files.emplace_back(name);
        }
    }
    const int failing = input.ConsumeIntegralInRange(-200, 200);  // the disk fails from this call on
    const bool for_ever = input.ConsumeBool();
    int calls = 0;
    files::testing::set_hook([&](std::string_view, bool after) -> std::error_code {
        if (!after && failing > 0 && (++calls == failing || (for_ever && calls > failing))) {
            return std::make_error_code(std::errc::no_space_on_device);
        }
        return {};
    });
    for (int run = 0; run < 2; ++run) {  // the second one finds what the first one has left
        FakeTerminal terminal(input, names.size());
        Editor editor(options, terminal);
        try {
            editor.run();
        } catch (const Stopped&) {  // NOLINT: the end of the input
        }
        editor.finish();
        options.files.clear();
        if (input.remaining_bytes() == 0) {
            break;
        }
    }
    files::testing::set_hook(nullptr);
    return 0;
}
