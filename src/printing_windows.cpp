#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// must come after windows.h
#include <shellapi.h>

#include <system_error>
#include <thread>

#include "exporting.h"
#include "file_store.h"
#include "file_system.h"
#include "paths.h"
#include "printing.h"
#include "unicode.h"

namespace ded::printing {

std::vector<Text> printers() {
    return {};
}

namespace {

struct Started {
    DWORD problem = ERROR_SUCCESS;
    HANDLE program = nullptr;  // nothing: an open window has taken the file and does not say when it is done
};

Started start_printing(const std::filesystem::path& file) {
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"print";
    info.lpFile = file.c_str();
    info.nShow = SW_HIDE;
    if (::ShellExecuteExW(&info) == 0) {
        return {::GetLastError(), nullptr};
    }
    return {ERROR_SUCCESS, info.hProcess};
}

// One copy after another, and then the file is deleted, if ded still runs.
void go_on_printing(const std::filesystem::path& file, Started copy, int left) {
    while (copy.program != nullptr) {
        ::WaitForSingleObject(copy.program, INFINITE);
        ::CloseHandle(copy.program);
        if (left-- == 0) {
            std::error_code ignored;
            std::filesystem::remove_all(file.parent_path(), ignored);
            return;
        }
        copy = start_printing(file);
    }
    for (; left > 0 && copy.problem == ERROR_SUCCESS; --left) {
        copy = start_printing(file);
    }
}

}  // namespace

// The program for text files prints a temporary one. It may ask for a printer or for the name of a PDF
// first, so nobody waits for it here.
void print(TextView text, const Text& /*printer*/, int copies) {
    const std::filesystem::path folder = files::sys::create_temporary_folder(paths::temporary_folder());
    const std::filesystem::path file = folder / L"ded.txt";
    files::write_private(file, "\xEF\xBB\xBF" + unicode::to_utf8(exporting::without_broken_bytes(text)));
    const Started first = start_printing(file);
    if (first.problem != ERROR_SUCCESS) {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
        if (first.problem == ERROR_NO_ASSOCIATION) {
            throw NoSystem();
        }
        throw std::system_error(static_cast<int>(first.problem), std::system_category());
    }
    std::thread(go_on_printing, file, first, copies - 1).detach();
}

}  // namespace ded::printing
