#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// must come after windows.h
#include <shellapi.h>

#include <system_error>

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

// The program for text files prints a temporary one.
void print(TextView text, const Text& /*printer*/, int copies) {
    constexpr DWORD kPatience = 30000;
    const std::filesystem::path folder = files::sys::create_temporary_folder(paths::temporary_folder());
    const std::filesystem::path file = folder / L"ded.txt";
    files::write_private(file, "\xEF\xBB\xBF" + unicode::to_utf8(exporting::without_broken_bytes(text)));
    bool finished = true;
    DWORD problem = ERROR_SUCCESS;
    for (int i = 0; i < copies && problem == ERROR_SUCCESS; ++i) {
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.lpVerb = L"print";
        info.lpFile = file.c_str();
        info.nShow = SW_HIDE;
        if (::ShellExecuteExW(&info) == 0) {
            problem = ::GetLastError();
        } else if (info.hProcess != nullptr) {
            finished = ::WaitForSingleObject(info.hProcess, kPatience) == WAIT_OBJECT_0 && finished;
            ::CloseHandle(info.hProcess);
        } else {
            finished = false;  // an open window has taken the file and does not say when it is done
        }
    }
    if (finished) {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
    }
    if (problem == ERROR_NO_ASSOCIATION) {
        throw NoSystem();
    }
    if (problem != ERROR_SUCCESS) {
        throw std::system_error(static_cast<int>(problem), std::system_category());
    }
}

}  // namespace ded::printing
