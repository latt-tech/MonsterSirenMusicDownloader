#pragma once
#include <string>

namespace crashreporter {

// 注册 SEH / std::terminate 未处理异常钩子
void Install();

// 生成并保存崩溃日志，然后启动同目录下的 CrashRpt.exe（调用后当前进程退出）
[[noreturn]] void FatalReport(const std::wstring& exceptionInfo, unsigned long sehCode = 0);

// 发送崩溃报告（beacon 上传格式），供 CrashRpt 界面和测试使用
bool SendToBeacon(const std::string& crashInfo, const std::string& userDesc, std::string& error);

// 启动崩溃报告窗口；mainExePath 用于“重启软件”
int RunDialog(const std::wstring& logFilePath, const std::string& initialCrashInfo, const std::wstring& mainExePath);

} // namespace crashreporter
