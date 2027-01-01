#pragma once
#include <windows.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace common {

std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);
std::string JsonEscape(const std::string& s);
std::string Base64Encode(const std::string& data);
std::wstring GetEnvVar(const wchar_t* name);
std::wstring GetAppDataDir();
std::wstring GetExeDir();
std::wstring GetModulePath(HMODULE module = nullptr);
void EnsureDir(const std::wstring& path);
bool ReadFileBytes(const std::wstring& path, std::string& out);
bool WriteFileBytes(const std::wstring& path, const std::string& data);
std::wstring SanitizeFileName(const std::wstring& name);
std::wstring CurrentTimeString(const wchar_t* format = L"%Y-%m-%d %H:%M:%S");
std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::string UrlEncodeUtf8(const std::string& s);

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool boolean = false;
    double number = 0;
    std::string str;
    std::vector<Json> arr;
    std::map<std::string, Json> obj;

    const Json* Find(const std::string& key) const;
    std::string AsString() const;
};

bool ParseJson(const std::string& text, Json& out);

struct HttpResult {
    bool ok = false;
    DWORD status = 0;
    std::string body;
    std::string error;
};

HttpResult HttpGet(const std::wstring& url, int timeoutMs = 30000);
bool HttpDownloadFile(const std::wstring& url, const std::wstring& destPath,
                      std::function<void(uint64_t, uint64_t)> progress,
                      std::string& error, int timeoutMs = 60000);
bool HttpPostJson(const std::wstring& url, const std::string& body, std::string& error,
                  const std::wstring& userAgent = L"BeaconStatistics/1.0", int timeoutMs = 10000);

} // namespace common
