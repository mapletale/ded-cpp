// Damaged files of ded itself: settings, the state, keys, recovery copies, the journal.
#include "../user_folders.h"
#include "autocorrect.h"
#include "config.h"
#include "file_store.h"
#include "fuzz.h"
#include "journal.h"
#include "json.h"
#include "recovery.h"

using namespace ded;
namespace fs = std::filesystem;

namespace {

void check_json(ByteView data) {
    try {
        const Json json = Json::parse(data);
        for (const auto layout : {Json::Layout::lines, Json::Layout::one_line}) {
            REQUIRE(Json::parse(json.dump(layout)) == json);
        }
    } catch (const Json::Error&) {  // NOLINT: the usual end
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    static const UserFolders folders;
    if (size == 0) {
        return 0;
    }
    const ByteView data(reinterpret_cast<const char*>(bytes) + 1, size - 1);
    check_json(data);
    fs::create_directories(config::folder());
    if (bytes[0] % 4 == 0) {
        spill(config::file("config.json"), data);
        config::problem("config.json");
        Config::load().save();
    } else if (bytes[0] % 4 == 1) {
        spill(config::file("state.json"), data);
        State state = State::load();
        state.recent();
        state.position("/a");
        state.bookmarks("/a");
        state.history("find");
        state.touch("/a", Position{1, 2});
        state.save();
        const auto at = State::load().position("/a");
        REQUIRE(at && *at == (Position{1, 2}));
    } else if (bytes[0] % 4 == 2) {
        spill(config::file("keys.json"), data);
        config::load_keys();
        spill(AutoCorrect::file(), data);
        AutoCorrect().load();
        fs::create_directories(config::state_folder() / "journal");
        spill(config::state_folder() / "journal" / "2026-01.jsonl", data);
        journal::entries();
        journal::clear("2026-01-05");
    } else {
        fs::create_directories(recovery::folder());
        spill(recovery::folder() / "untitled@abc-1.txt", data);
        spill(recovery::folder() / "untitled@abc-1.json", data);
        const recovery::Copies copies;
        for (const recovery::Copy& copy : copies.all()) {
            copy.about();
            recovery::unpack(files::read(copy.file()).data);
        }
    }
    return 0;
}
