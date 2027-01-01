#include "crash.h"

#include <windows.h>
#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring logPath, mainExe;
    bool fromCrash = false;
    if (argv) {
        if (argc > 1 && wcscmp(argv[1], L"--crash-report") == 0) fromCrash = true;
        if (argc > 2) logPath = argv[2];
        if (argc > 3) mainExe = argv[3];
        LocalFree(argv);
    }
    // 只允许主程序崩溃时自动拉起；用户手动双击（或仅传普通参数）直接退出，不弹任何窗口
    if (!fromCrash || logPath.empty()) return 0;
    return crashreporter::RunDialog(logPath, "", mainExe);
}
