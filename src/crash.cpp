#include "crash.h"
#include "common.h"
#include "ui.h"

#include <windows.h>
#include <commctrl.h>
#include <winternl.h>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <atomic>
#include <sstream>

namespace crashreporter {

static std::atomic_flag g_reporting = ATOMIC_FLAG_INIT;

static std::wstring LogDirectory() {
    std::wstring dir = common::JoinPath(common::GetAppDataDir(), L"logs");
    common::EnsureDir(dir);
    return dir;
}

static std::wstring MakeLogFilePath() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t name[64];
    swprintf(name, ARRAYSIZE(name), L"crash_%04d%02d%02d_%02d%02d%02d.log",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return common::JoinPath(LogDirectory(), name);
}

static std::wstring BuildSystemInfo() {
    wchar_t computer[256] = {};
    DWORD computerLen = ARRAYSIZE(computer);
    GetComputerNameW(computer, &computerLen);
    std::wstring ver = L"Windows";
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        typedef LONG (WINAPI *RtlGetVersionFn)(PRTL_OSVERSIONINFOW);
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            RTL_OSVERSIONINFOW os{};
            os.dwOSVersionInfoSize = sizeof(os);
            if (fn(&os) == 0) ver = L"Windows " + std::to_wstring(os.dwMajorVersion) + L"." + std::to_wstring(os.dwMinorVersion) + L" (Build " + std::to_wstring(os.dwBuildNumber) + L")";
        }
    }
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);
    std::wstring s = L"操作系统: " + ver;
    s += L"\n计算机名: " + std::wstring(computer);
    s += L"\n物理内存: " + std::to_wstring(mem.ullTotalPhys / (1024 * 1024)) + L" MB";
    s += L"\n应用路径: " + common::GetModulePath();
    wchar_t cwd[4096];
    GetCurrentDirectoryW(ARRAYSIZE(cwd), cwd);
    s += L"\n当前目录: " + std::wstring(cwd);
    return s;
}

static std::string GenerateCrashText(const std::wstring& exceptionInfo, unsigned long sehCode) {
    std::wstring text = L"===============================================\n崩溃报告\n===============================================\n崩溃时间: ";
    text += common::CurrentTimeString() + L"\n\n系统信息:\n" + BuildSystemInfo() + L"\n\n异常信息:\n";
    if (sehCode != 0) {
        wchar_t buf[64];
        swprintf(buf, ARRAYSIZE(buf), L"SEH 异常代码: 0x%08lX\n", sehCode);
        text += buf;
    }
    text += exceptionInfo.empty() ? L"未提供异常信息" : exceptionInfo;
    text += L"\n===============================================\n";
    return common::WideToUtf8(text);
}

static void LaunchCrashReporter(const std::wstring& logPath) {
    std::wstring crashExe = common::JoinPath(common::GetExeDir(), L"CrashRpt.exe");
    if (GetFileAttributesW(crashExe.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::wstring cmd = L"\"" + crashExe + L"\" --crash-report \"" + logPath + L"\" \"" + common::GetModulePath() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

[[noreturn]] void FatalReport(const std::wstring& exceptionInfo, unsigned long sehCode) {
    if (g_reporting.test_and_set()) ExitProcess(1);
    std::string text = GenerateCrashText(exceptionInfo, sehCode);
    std::wstring logPath = MakeLogFilePath();
    common::WriteFileBytes(logPath, text);
    LaunchCrashReporter(logPath);
    ExitProcess(1);
}

static LONG WINAPI SehHandler(EXCEPTION_POINTERS* info) {
    std::wstring msg;
    if (info && info->ExceptionRecord) {
        msg = L"未处理的结构化异常 (SEH)，异常地址: " + std::to_wstring(reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress));
        void* frames[32];
        USHORT count = CaptureStackBackTrace(0, 32, frames, nullptr);
        msg += L"\n调用栈返回地址:\n";
        for (USHORT i = 0; i < count; ++i) {
            wchar_t abuf[32];
            swprintf(abuf, ARRAYSIZE(abuf), L"  0x%llX\n", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frames[i])));
            msg += abuf;
        }
        FatalReport(msg, info->ExceptionRecord->ExceptionCode);
    }
    FatalReport(L"未知 SEH 异常");
}

static void TerminateHandler() {
    FatalReport(L"std::terminate 被调用（未捕获的 C++ 异常或线程异常）");
}

void Install() {
    SetUnhandledExceptionFilter(SehHandler);
    std::set_terminate(TerminateHandler);
}

bool SendToBeacon(const std::string& crashInfo, const std::string& userDesc, std::string& error) {
    // 与 beacon-upload/main.cpp 一致的 WinHTTP POST 结构和接口地址
    std::string payload = crashInfo;
    if (!userDesc.empty()) payload += "\n用户描述:\n" + userDesc + "\n";
    std::string body = "{\"time\":\"" + common::WideToUtf8(common::CurrentTimeString(L"yy-MM-dd HH-mm-SS")) +
        "\",\"content\":[{\"application\":\"crash_report\",\"ver\":1,\"text\":\"monster-siren-downloader 崩溃报告：";
    body += common::Base64Encode(payload);
    body += "\"}]}";
    return common::HttpPostJson(L"https://api.griffinkruyher.cv/beacon-statistics/up.php", body, error);
}

struct DialogState {
    std::string crashInfo;
    std::wstring logPath;
    std::wstring mainExe;
    HWND descEdit = nullptr;
    HWND logEdit = nullptr;
    HWND restartCheck = nullptr;
    HWND sendCheck = nullptr;
};

static const wchar_t kCrashClass[] = L"MsrCrashReporterWindowClass";
static HFONT g_font = nullptr;

static std::wstring GetEditText(HWND h) {
    int len = GetWindowTextLengthW(h);
    std::wstring s(len + 1, L'\0');
    int copied = GetWindowTextW(h, s.data(), len + 1);
    s.resize(copied > 0 ? copied : 0);
    return s;
}

static LRESULT CALLBACK CrashWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DialogState* st = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<DialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) -> HWND {
                if (wcscmp(cls, L"BUTTON") == 0 && !(style & BS_AUTOCHECKBOX)) {
                    HWND b = ui::MakeButton(hwnd, text, id, id == 2002);
                    MoveWindow(b, x, y, w, h, TRUE);
                    return b;
                }
                HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), nullptr, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
                return c;
            };
            HWND titleLabel = make(L"STATIC", L"很抱歉，塞壬唱片下载器发生问题。给您带来的不便，我们深表歉意。", 0, 24, 20, 660, 28, 0);
            SendMessageW(titleLabel, WM_SETFONT, reinterpret_cast<WPARAM>(ui::BoldFont()), TRUE);
            make(L"STATIC", L"在问题出现的时候您正在做什么:", 0, 24, 58, 360, 24, 0);
            st->descEdit = make(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | WS_BORDER | WS_VSCROLL, 24, 86, 664, 76, 101);
            HWND logTitle = make(L"STATIC", L"崩溃日志", 0, 24, 172, 200, 26, 0);
            SendMessageW(logTitle, WM_SETFONT, reinterpret_cast<WPARAM>(ui::BoldFont()), TRUE);
            make(L"BUTTON", L"保存日志", 0, 588, 170, 100, 30, 2001);
            st->logEdit = make(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY | WS_BORDER | WS_VSCROLL, 24, 204, 664, 272, 102);
            std::wstring rawLog = common::Utf8ToWide(st->crashInfo);
            std::wstring logW;
            for (size_t i = 0; i < rawLog.size(); ++i) {
                if (rawLog[i] == L'\n' && (i == 0 || rawLog[i - 1] != L'\r')) logW += L'\r';
                logW += rawLog[i];
            }
            SetWindowTextW(st->logEdit, logW.c_str());
            st->restartCheck = make(L"BUTTON", L"重启软件", BS_AUTOCHECKBOX, 24, 494, 130, 26, 2004);
            SendMessageW(st->restartCheck, BM_SETCHECK, BST_CHECKED, 0);
            st->sendCheck = make(L"BUTTON", L"发送错误报告（附带崩溃日志，帮助我们修复问题）", BS_AUTOCHECKBOX, 160, 494, 440, 26, 2005);
            SendMessageW(st->sendCheck, BM_SETCHECK, BST_CHECKED, 0);
            make(L"BUTTON", L"提交报告并关闭", 0, 464, 534, 152, 36, 2002);
            make(L"BUTTON", L"关闭", 0, 626, 534, 62, 36, 2003);
            return 0;
        }
        case WM_DRAWITEM:
            if (lp) { ui::DrawButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp)); return TRUE; }
            break;
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, ui::Text());
            SetBkColor(dc, ui::Bg());
            return reinterpret_cast<LRESULT>(ui::BgBrush());
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, ui::Text());
            SetBkColor(dc, ui::Surface());
            return reinterpret_cast<LRESULT>(ui::SurfaceBrush());
        }
        case WM_COMMAND:
            if (LOWORD(wp) == 2001 && st) {
                wchar_t fileBuf[MAX_PATH] = L"crash.log";
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"日志文件 (*.log)\0*.log\0所有文件 (*.*)\0*.*\0";
                ofn.lpstrFile = fileBuf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_OVERWRITEPROMPT;
                ofn.lpstrDefExt = L"log";
                if (GetSaveFileNameW(&ofn)) {
                    if (common::WriteFileBytes(fileBuf, st->crashInfo)) MessageBoxW(hwnd, L"日志已保存。", L"成功", MB_OK | MB_ICONINFORMATION);
                    else MessageBoxW(hwnd, L"日志保存失败。", L"错误", MB_OK | MB_ICONERROR);
                }
                return 0;
            }
            if (LOWORD(wp) == 2002 && st) {
                std::wstring descW = GetEditText(st->descEdit);
                std::string desc = common::WideToUtf8(descW);
                std::string fullInfo = st->crashInfo + "\n用户描述:\n" + desc + "\n";
                common::WriteFileBytes(st->logPath.empty() ? MakeLogFilePath() : st->logPath, fullInfo);
                if (SendMessageW(st->sendCheck, BM_GETCHECK, 0, 0) == BST_CHECKED) {
                    HCURSOR oldCursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
                    std::string error;
                    bool ok = SendToBeacon(st->crashInfo, desc, error);
                    SetCursor(oldCursor);
                    if (!ok) MessageBoxW(hwnd, (L"错误报告发送失败：\n" + common::Utf8ToWide(error) + L"\n本地日志已保存。").c_str(), L"崩溃报告", MB_OK | MB_ICONWARNING);
                }
                bool restart = SendMessageW(st->restartCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                std::wstring mainExe = st->mainExe;
                DestroyWindow(hwnd);
                if (restart && !mainExe.empty()) {
                    STARTUPINFOW si{}; si.cb = sizeof(si);
                    PROCESS_INFORMATION pi{};
                    std::wstring cmd = L"\"" + mainExe + L"\"";
                    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                        CloseHandle(pi.hThread);
                        CloseHandle(pi.hProcess);
                    }
                }
                return 0;
            }
            if (LOWORD(wp) == 2003 && st) {
                bool restart = SendMessageW(st->restartCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                std::wstring mainExe = st->mainExe;
                DestroyWindow(hwnd);
                if (restart && !mainExe.empty()) {
                    STARTUPINFOW si{}; si.cb = sizeof(si);
                    PROCESS_INFORMATION pi{};
                    std::wstring cmd = L"\"" + mainExe + L"\"";
                    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                        CloseHandle(pi.hThread);
                        CloseHandle(pi.hProcess);
                    }
                }
                return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int RunDialog(const std::wstring& logFilePath, const std::string& initialCrashInfo, const std::wstring& mainExePath) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    ui::InitFonts();
    g_font = ui::BodyFont();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = CrashWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = ui::BgBrush();
    wc.lpszClassName = kCrashClass;
    if (!RegisterClassExW(&wc)) return 1;

    std::string crashText = initialCrashInfo;
    std::wstring logPath = logFilePath;
    if (!logPath.empty() && crashText.empty()) {
        std::string bytes;
        if (common::ReadFileBytes(logPath, bytes)) crashText = bytes;
    }
    if (crashText.empty()) crashText = GenerateCrashText(L"未提供异常信息", 0);
    if (logPath.empty()) {
        logPath = MakeLogFilePath();
        common::WriteFileBytes(logPath, crashText);
    }

    DialogState state{crashText, logPath, mainExePath, nullptr, nullptr, nullptr, nullptr};
    HWND hwnd = CreateWindowExW(0, kCrashClass, L"程序崩溃 - 崩溃报告",
                               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                               CW_USEDEFAULT, CW_USEDEFAULT, 728, 616, nullptr, nullptr, wc.hInstance, &state);
    if (!hwnd) return 1;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnregisterClassW(kCrashClass, wc.hInstance);
    return 0;
}

} // namespace crashreporter
