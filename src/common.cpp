#include "common.h"

#include <winhttp.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <mutex>
#include <thread>

namespace common {

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string JsonEscape(const std::string& s) {
    std::string out;
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    const char* hex = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[ch >> 4];
                    out += hex[ch & 0x0F];
                } else {
                    out += static_cast<char>(ch);
                }
        }
    }
    return out;
}

std::string Base64Encode(const std::string& data) {
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        unsigned int v = static_cast<unsigned char>(data[i]) << 16;
        if (i + 1 < data.size()) v |= static_cast<unsigned char>(data[i + 1]) << 8;
        if (i + 2 < data.size()) v |= static_cast<unsigned char>(data[i + 2]);
        out += table[(v >> 18) & 0x3F];
        out += table[(v >> 12) & 0x3F];
        out += (i + 1 < data.size()) ? table[(v >> 6) & 0x3F] : '=';
        out += (i + 2 < data.size()) ? table[v & 0x3F] : '=';
    }
    return out;
}

std::wstring GetEnvVar(const wchar_t* name) {
    wchar_t buf[4096];
    DWORD n = GetEnvironmentVariableW(name, buf, ARRAYSIZE(buf));
    return (n > 0 && n < ARRAYSIZE(buf)) ? std::wstring(buf, n) : L"";
}

std::wstring GetAppDataDir() {
    std::wstring base = GetEnvVar(L"APPDATA");
    if (base.empty()) base = L".";
    std::wstring dir = JoinPath(base, L"monster-siren-downloader");
    EnsureDir(dir);
    return dir;
}

std::wstring GetExeDir() {
    std::wstring p = GetModulePath();
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : p.substr(0, pos);
}

std::wstring GetModulePath(HMODULE module) {
    wchar_t buf[32768];
    DWORD n = GetModuleFileNameW(module, buf, ARRAYSIZE(buf));
    return std::wstring(buf, n);
}

void EnsureDir(const std::wstring& path) {
    if (path.empty()) return;
    std::wstring cur;
    for (size_t i = 0; i < path.size(); ++i) {
        wchar_t c = path[i];
        cur += c;
        if ((c == L'\\' || c == L'/') && cur.size() > 3) {
            CreateDirectoryW(cur.c_str(), nullptr);
        }
    }
    CreateDirectoryW(path.c_str(), nullptr);
}

bool ReadFileBytes(const std::wstring& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 0 || size.QuadPart > 512LL * 1024 * 1024) {
        CloseHandle(f);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    bool ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size());
    CloseHandle(f);
    return ok;
}

bool WriteFileBytes(const std::wstring& path, const std::string& data) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    size_t offset = 0;
    bool ok = true;
    while (offset < data.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - offset, 4 * 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(f, data.data() + offset, chunk, &written, nullptr) || written == 0) { ok = false; break; }
        offset += written;
    }
    CloseHandle(f);
    return ok;
}

std::wstring SanitizeFileName(const std::wstring& name) {
    std::wstring out;
    const wchar_t* bad = L"\\/:*?\"<>|";
    for (wchar_t c : name) {
        if (wcschr(bad, c) || c < 32) continue;
        out += c;
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    return out.empty() ? L"untitled" : out;
}

std::wstring CurrentTimeString(const wchar_t* format) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[64];
    // 支持 beacon 使用的时间格式
    if (wcscmp(format, L"yy-MM-dd HH-mm-SS") == 0) {
        swprintf(buf, ARRAYSIZE(buf), L"%02d-%02d-%02d %02d-%02d-%02d",
                 st.wYear % 100, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    } else {
        swprintf(buf, ARRAYSIZE(buf), L"%04d-%02d-%02d %02d:%02d:%02d",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    }
    return buf;
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}

// 按 CPU 核心数自动推算下载线程数：核心数的一半，最少 2
int RecommendedThreadCount() {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    int cores = static_cast<int>(si.dwNumberOfProcessors);
    if (cores < 1) cores = 2;
    int threads = cores / 2;
    if (threads < 2) threads = 2;
    return threads;
}

// 读取安装程序写入注册表的下载目录（HKLM 优先，其次 HKCU）
std::wstring GetConfiguredDownloadDir() {
    HKEY roots[] = {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER};
    for (HKEY root : roots) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(root, L"SOFTWARE\\MonsterSirenDownloader", 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS &&
            RegOpenKeyExW(root, L"SOFTWARE\\MonsterSirenDownloader", 0, KEY_READ, &key) != ERROR_SUCCESS) {
            continue;
        }
        wchar_t buf[32768] = {};
        DWORD size = sizeof(buf), type = 0;
        LONG rc = RegQueryValueExW(key, L"DownloadDir", nullptr, &type, reinterpret_cast<LPBYTE>(buf), &size);
        RegCloseKey(key);
        if (rc == ERROR_SUCCESS && type == REG_SZ && buf[0] != L'\0') return buf;
    }
    return {};
}

std::string UrlEncodeUtf8(const std::string& s) {
    const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

const Json* Json::Find(const std::string& key) const {
    if (type != Object) return nullptr;
    auto it = obj.find(key);
    return it == obj.end() ? nullptr : &it->second;
}

std::string Json::AsString() const {
    if (type == String) return str;
    if (type == Number) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%.0f", number);
        return buf;
    }
    return {};
}

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}
    bool Parse(Json& out) {
        SkipWs();
        if (!ParseValue(out, 0)) return false;
        SkipWs();
        return pos_ == s_.size();
    }
private:
    const std::string& s_;
    size_t pos_ = 0;

    void SkipWs() { while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\n' || s_[pos_] == '\r' || s_[pos_] == '\t')) ++pos_; }
    bool Consume(char c) { SkipWs(); if (pos_ < s_.size() && s_[pos_] == c) { ++pos_; return true; } return false; }
    static void AppendUtf8(std::string& out, unsigned int cp) {
        if (cp <= 0x7F) out += static_cast<char>(cp);
        else if (cp <= 0x7FF) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp <= 0xFFFF) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    }
    bool ParseHex4(unsigned int& v) {
        if (pos_ + 4 > s_.size()) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool ParseString(std::string& out) {
        if (!Consume('"')) return false;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c != '\\') { out += c; continue; }
            if (pos_ >= s_.size()) return false;
            char e = s_[pos_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned int cp = 0;
                    if (!ParseHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 6 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        pos_ += 2;
                        unsigned int low = 0;
                        if (!ParseHex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool ParseValue(Json& v, int depth) {
        if (depth > 128) return false;
        SkipWs();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == '"') { v.type = Json::String; return ParseString(v.str); }
        if (c == '{') {
            ++pos_; v.type = Json::Object; v.obj.clear();
            if (Consume('}')) return true;
            do {
                std::string key;
                if (!ParseString(key) || !Consume(':')) return false;
                Json child;
                if (!ParseValue(child, depth + 1)) return false;
                v.obj[key] = std::move(child);
                if (Consume('}')) return true;
            } while (Consume(','));
            return false;
        }
        if (c == '[') {
            ++pos_; v.type = Json::Array; v.arr.clear();
            if (Consume(']')) return true;
            do {
                Json child;
                if (!ParseValue(child, depth + 1)) return false;
                v.arr.push_back(std::move(child));
                if (Consume(']')) return true;
            } while (Consume(','));
            return false;
        }
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; v.type = Json::Null; return true; }
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; v.type = Json::Bool; v.boolean = true; return true; }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; v.type = Json::Bool; v.boolean = false; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = pos_++;
            while (pos_ < s_.size() && ((s_[pos_] >= '0' && s_[pos_] <= '9') || s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E' || s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            std::string num = s_.substr(start, pos_ - start);
            char* end = nullptr;
            v.number = strtod(num.c_str(), &end);
            v.type = Json::Number;
            return end && *end == '\0';
        }
        return false;
    }
};

bool ParseJson(const std::string& text, Json& out) {
    return JsonParser(text).Parse(out);
}

static const wchar_t kUserAgent[] = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/91.0.4472.124 Safari/537.36";

struct WinHttpHandles {
    HINTERNET session = nullptr, connect = nullptr, request = nullptr;
    ~WinHttpHandles() {
        if (request) WinHttpCloseHandle(request);
        if (connect) WinHttpCloseHandle(connect);
        if (session) WinHttpCloseHandle(session);
    }
};

static bool OpenUrl(const std::wstring& url, const wchar_t* method, WinHttpHandles& h, std::wstring& extraHeaders, std::string& error) {
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[8192] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = ARRAYSIZE(host);
    uc.lpszUrlPath = path; uc.dwUrlPathLength = ARRAYSIZE(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) { error = "URL 解析失败"; return false; }
    std::wstring fullPath(path, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength) fullPath.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);

    h.session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h.session) { error = "WinHttpOpen 失败"; return false; }
    WinHttpSetTimeouts(h.session, 15000, 15000, 30000, 60000);
    h.connect = WinHttpConnect(h.session, host, uc.nPort, 0);
    if (!h.connect) { error = "WinHttpConnect 失败"; return false; }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    h.request = WinHttpOpenRequest(h.connect, method, fullPath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!h.request) { error = "WinHttpOpenRequest 失败"; return false; }
    extraHeaders = L"Accept: application/json, text/plain, */*\r\nAccept-Language: zh-CN,zh;q=0.9,en;q=0.8\r\nReferer: https://monster-siren.hypergryph.com/\r\n";
    return true;
}

HttpResult HttpGet(const std::wstring& url, int timeoutMs) {
    HttpResult r;
    WinHttpHandles h;
    std::wstring headers;
    if (!OpenUrl(url, L"GET", h, headers, r.error)) return r;
    WinHttpSetTimeouts(h.session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    if (!WinHttpSendRequest(h.request, headers.c_str(), static_cast<DWORD>(-1), nullptr, 0, 0, 0) || !WinHttpReceiveResponse(h.request, nullptr)) {
        r.error = "GET 请求失败: " + std::to_string(GetLastError());
        return r;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(h.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    r.status = status;
    if (status < 200 || status >= 300) { r.error = "HTTP 状态码: " + std::to_string(status); return r; }
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(h.request, &avail)) { r.error = "读取响应失败"; return r; }
        if (avail == 0) break;
        size_t old = r.body.size();
        r.body.resize(old + avail);
        DWORD read = 0;
        if (!WinHttpReadData(h.request, &r.body[old], avail, &read)) { r.error = "WinHttpReadData 失败"; return r; }
        r.body.resize(old + read);
        if (r.body.size() > 64 * 1024 * 1024) { r.error = "响应过大"; return r; }
    }
    r.ok = true;
    return r;
}

// ---- 断点续传 / 多线程分片下载 ----

static uint64_t FileSizeOf(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
}

static bool ParseContentRangeTotal(HINTERNET req, uint64_t& total) {
    wchar_t buf[160] = {};
    DWORD size = sizeof(buf);
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, L"Content-Range", buf, &size, WINHTTP_NO_HEADER_INDEX)) return false;
    std::wstring s(buf);
    size_t slash = s.find(L'/');
    if (slash == std::wstring::npos) return false;
    uint64_t v = _wcstoui64(s.c_str() + slash + 1, nullptr, 10);
    if (v == 0) return false;
    total = v;
    return true;
}

struct RemoteInfo {
    bool ok = false;
    bool ranges = false;   // 服务器是否支持 Range 分段
    uint64_t total = 0;    // 文件总长度，0 表示未知
    std::string error;
};

static RemoteInfo ProbeRemote(const std::wstring& url, int timeoutMs) {
    RemoteInfo info;
    WinHttpHandles h;
    std::wstring headers;
    if (!OpenUrl(url, L"GET", h, headers, info.error)) return info;
    WinHttpSetTimeouts(h.session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    headers += L"Range: bytes=0-0\r\n";
    if (!WinHttpSendRequest(h.request, headers.c_str(), static_cast<DWORD>(-1), nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(h.request, nullptr)) {
        info.error = "探测远端文件失败: " + std::to_string(GetLastError());
        return info;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(h.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status == 206) {
        info.ranges = true;
        ParseContentRangeTotal(h.request, info.total);
    } else if (status >= 200 && status < 300) {
        info.ranges = false;
        wchar_t lenBuf[64] = {};
        DWORD lenSize = sizeof(lenBuf);
        if (WinHttpQueryHeaders(h.request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSize, WINHTTP_NO_HEADER_INDEX))
            info.total = _wcstoui64(lenBuf, nullptr, 10);
    } else {
        info.error = "HTTP 状态码: " + std::to_string(status);
        return info;
    }
    info.ok = true;
    return info;
}

// 将一段数据写入文件（append=true 追加，否则覆盖）；done 为跨线程共享的已完成字节数
static bool StreamToFile(const std::wstring& url, bool sendRange, uint64_t start, uint64_t end,
                         const std::wstring& path, bool append, std::atomic<uint64_t>& done, uint64_t total,
                         const std::function<void(uint64_t, uint64_t)>& progress,
                         std::string& error, int timeoutMs, bool& rangeUnsupported) {
    WinHttpHandles h;
    std::wstring headers;
    if (!OpenUrl(url, L"GET", h, headers, error)) return false;
    WinHttpSetTimeouts(h.session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    if (sendRange) {
        wchar_t rb[96];
        if (end == UINT64_MAX) swprintf(rb, ARRAYSIZE(rb), L"bytes=%llu-", static_cast<unsigned long long>(start));
        else swprintf(rb, ARRAYSIZE(rb), L"bytes=%llu-%llu", static_cast<unsigned long long>(start), static_cast<unsigned long long>(end));
        headers += L"Range: ";
        headers += rb;
        headers += L"\r\n";
    }
    if (!WinHttpSendRequest(h.request, headers.c_str(), static_cast<DWORD>(-1), nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(h.request, nullptr)) {
        error = "下载请求失败: " + std::to_string(GetLastError());
        return false;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(h.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (sendRange && status != 206) {
        if (status >= 200 && status < 300) {
            rangeUnsupported = true;
            error = "服务器不支持分段下载";
            return false;
        }
    }
    if (status < 200 || status >= 300) {
        error = "下载 HTTP 状态码: " + std::to_string(status);
        return false;
    }

    HANDLE f = CreateFileW(path.c_str(), append ? FILE_APPEND_DATA : GENERIC_WRITE, 0, nullptr,
                           append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        error = "无法创建文件: " + WideToUtf8(path);
        return false;
    }
    if (append) SetFilePointer(f, 0, nullptr, FILE_END);

    const uint64_t expect = (end == UINT64_MAX) ? 0 : (end - start + 1);
    uint64_t got = 0;
    bool ok = true;
    std::vector<char> buf(64 * 1024);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(h.request, &avail)) { error = "查询下载数据失败"; ok = false; break; }
        if (avail == 0) break;
        DWORD chunk = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
        DWORD read = 0;
        if (!WinHttpReadData(h.request, buf.data(), chunk, &read)) { error = "读取下载数据失败"; ok = false; break; }
        if (read == 0) continue;
        DWORD written = 0;
        if (!WriteFile(f, buf.data(), read, &written, nullptr) || written != read) { error = "写入文件失败"; ok = false; break; }
        got += written;
        uint64_t now = done.fetch_add(written) + written;
        if (progress) progress(now, total);
        if (expect && got >= expect) break;
    }
    CloseHandle(f);
    if (!ok) return false;
    if (expect && got < expect) { error = "分片下载不完整"; return false; }
    return true;
}

static bool DownloadSingleStream(const std::wstring& url, const std::wstring& destPath, const RemoteInfo& info,
                                 const std::function<void(uint64_t, uint64_t)>& progress,
                                 std::string& error, int timeoutMs, bool resume) {
    std::wstring partPath = destPath + L".part";
    uint64_t total = info.total;
    uint64_t existing = resume ? FileSizeOf(partPath) : 0;
    if (existing > 0 && total > 0 && existing >= total) {
        DeleteFileW(partPath.c_str());
        existing = 0;
    }
    bool useResume = resume && existing > 0 && info.ranges;
    std::atomic<uint64_t> done{useResume ? existing : 0};
    bool rangeUnsupported = false;
    bool ok = StreamToFile(url, useResume, useResume ? existing : 0, UINT64_MAX, partPath, useResume,
                           done, total, progress, error, timeoutMs, rangeUnsupported);
    if (!ok && rangeUnsupported) {
        DeleteFileW(partPath.c_str());
        done.store(0);
        ok = StreamToFile(url, false, 0, UINT64_MAX, partPath, false, done, total, progress, error, timeoutMs, rangeUnsupported);
    }
    if (!ok) return false;
    if (total > 0 && done.load() < total) { error = "下载不完整"; return false; }
    DeleteFileW(destPath.c_str());
    if (!MoveFileExW(partPath.c_str(), destPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = "重命名下载文件失败";
        return false;
    }
    return true;
}

static bool DownloadMultiSegment(const std::wstring& url, const std::wstring& destPath, const RemoteInfo& info,
                                 int threads, const std::function<void(uint64_t, uint64_t)>& progress,
                                 std::string& error, int timeoutMs, bool resume, bool& rangeUnsupported) {
    const uint64_t total = info.total;
    size_t n = static_cast<size_t>(std::max(1, threads));
    uint64_t per = (total + n - 1) / n;

    struct Seg { uint64_t start; uint64_t end; uint64_t expected; std::wstring path; };
    std::vector<Seg> segs;
    for (size_t i = 0; i < n; ++i) {
        uint64_t s = i * per;
        if (s >= total) break;
        uint64_t e = std::min<uint64_t>(total, s + per) - 1;
        Seg seg{s, e, e - s + 1, {}};
        wchar_t suffix[32];
        swprintf(suffix, ARRAYSIZE(suffix), L".part%zu", i);
        seg.path = destPath + suffix;
        segs.push_back(std::move(seg));
    }
    if (segs.empty()) { error = "分片参数无效"; return false; }

    // 统计可复用的断点字节数
    std::atomic<uint64_t> done{0};
    std::vector<uint64_t> have(segs.size(), 0);
    for (size_t i = 0; i < segs.size(); ++i) {
        uint64_t h = resume ? FileSizeOf(segs[i].path) : 0;
        if (h > segs[i].expected) { DeleteFileW(segs[i].path.c_str()); h = 0; }
        have[i] = h;
        done.fetch_add(h);
    }

    std::atomic<bool> failed{false};
    std::mutex errMtx;
    std::string firstError;
    std::atomic<bool> unsupported{false};

    std::vector<std::thread> pool;
    for (size_t i = 0; i < segs.size(); ++i) {
        pool.emplace_back([&, i] {
            if (failed.load()) return;
            const Seg& seg = segs[i];
            if (have[i] == seg.expected) return;  // 该分片已完整
            bool localUnsupported = false;
            std::string localError;
            bool ok = StreamToFile(url, true, seg.start + have[i], seg.end, seg.path, have[i] > 0,
                                   done, total, progress, localError, timeoutMs, localUnsupported);
            if (!ok) {
                if (localUnsupported) unsupported.store(true);
                std::lock_guard<std::mutex> lock(errMtx);
                if (firstError.empty()) firstError = localError;
                failed.store(true);
            }
        });
    }
    for (auto& t : pool) t.join();

    if (unsupported.load()) {
        for (const auto& seg : segs) DeleteFileW(seg.path.c_str());
        rangeUnsupported = true;
        error = "服务器不支持分段下载";
        return false;
    }
    if (failed.load()) {
        error = firstError.empty() ? "分片下载失败" : firstError;
        return false;
    }

    HANDLE out = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) { error = "无法创建目标文件: " + WideToUtf8(destPath); return false; }
    bool ok = true;
    std::vector<char> buf(1024 * 1024);
    for (const auto& seg : segs) {
        HANDLE in = CreateFileW(seg.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (in == INVALID_HANDLE_VALUE) { error = "缺少分片文件"; ok = false; break; }
        for (;;) {
            DWORD read = 0;
            if (!ReadFile(in, buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr) || read == 0) break;
            DWORD written = 0;
            if (!WriteFile(out, buf.data(), read, &written, nullptr) || written != read) { error = "合并分片失败"; ok = false; break; }
        }
        CloseHandle(in);
        if (!ok) break;
    }
    CloseHandle(out);
    if (!ok) return false;
    for (const auto& seg : segs) DeleteFileW(seg.path.c_str());
    if (FileSizeOf(destPath) != total) { error = "合并后文件大小不符"; return false; }
    return true;
}

bool HttpDownloadFileEx(const std::wstring& url, const std::wstring& destPath,
                        const DownloadOptions& options,
                        std::function<void(uint64_t, uint64_t)> progress,
                        std::string& error, int timeoutMs) {
    RemoteInfo info = ProbeRemote(url, timeoutMs);
    if (!info.ok) { error = info.error; return false; }

    uint64_t existingDest = FileSizeOf(destPath);
    if (info.total > 0 && existingDest == info.total) {
        if (progress) progress(info.total, info.total);
        return true;
    }

    const uint64_t kMinSegment = 2ull * 1024 * 1024;
    if (info.ranges && info.total >= kMinSegment && options.threads > 1) {
        bool rangeUnsupported = false;
        if (DownloadMultiSegment(url, destPath, info, options.threads, progress, error, timeoutMs,
                                 options.resume, rangeUnsupported))
            return true;
        if (!rangeUnsupported) return false;
        error.clear();
    }
    return DownloadSingleStream(url, destPath, info, progress, error, timeoutMs, options.resume);
}

bool HttpDownloadFile(const std::wstring& url, const std::wstring& destPath,
                      std::function<void(uint64_t, uint64_t)> progress,
                      std::string& error, int timeoutMs) {
    DownloadOptions options;
    options.threads = 1;
    options.resume = true;
    return HttpDownloadFileEx(url, destPath, options, progress, error, timeoutMs);
}

bool HttpPostJson(const std::wstring& url, const std::string& body, std::string& error,
                  const std::wstring& userAgent, int timeoutMs) {
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = ARRAYSIZE(host);
    uc.lpszUrlPath = path; uc.dwUrlPathLength = ARRAYSIZE(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) { error = "URL 解析失败"; return false; }
    std::wstring fullPath(path, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength) fullPath.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);

    HINTERNET session = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { error = "WinHttpOpen 失败"; return false; }
    WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    bool ok = false;
    HINTERNET connect = WinHttpConnect(session, host, uc.nPort, 0);
    if (connect) {
        HINTERNET req = WinHttpOpenRequest(connect, L"POST", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
        if (req) {
            const wchar_t hdr[] = L"Content-Type: application/json; charset=utf-8\r\n";
            if (WinHttpSendRequest(req, hdr, static_cast<DWORD>(-1), const_cast<char*>(body.data()), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) &&
                WinHttpReceiveResponse(req, nullptr)) {
                DWORD status = 0, sz = sizeof(status);
                WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
                ok = (status >= 200 && status < 300);
                if (!ok) error = "HTTP 状态码: " + std::to_string(status);
            } else {
                error = "WinHTTP POST 失败: " + std::to_string(GetLastError());
            }
            WinHttpCloseHandle(req);
        }
        WinHttpCloseHandle(connect);
    }
    WinHttpCloseHandle(session);
    return ok;
}

} // namespace common
