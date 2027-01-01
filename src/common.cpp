#include "common.h"

#include <winhttp.h>
#include <shlobj.h>
#include <cstdio>
#include <cwchar>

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

bool HttpDownloadFile(const std::wstring& url, const std::wstring& destPath,
                      std::function<void(uint64_t, uint64_t)> progress,
                      std::string& error, int timeoutMs) {
    WinHttpHandles h;
    std::wstring headers;
    if (!OpenUrl(url, L"GET", h, headers, error)) return false;
    WinHttpSetTimeouts(h.session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    if (!WinHttpSendRequest(h.request, headers.c_str(), static_cast<DWORD>(-1), nullptr, 0, 0, 0) || !WinHttpReceiveResponse(h.request, nullptr)) {
        error = "下载请求失败: " + std::to_string(GetLastError());
        return false;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(h.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) { error = "下载 HTTP 状态码: " + std::to_string(status); return false; }
    uint64_t total = 0;
    wchar_t lenBuf[32] = {};
    DWORD lenSize = sizeof(lenBuf);
    if (WinHttpQueryHeaders(h.request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSize, WINHTTP_NO_HEADER_INDEX)) {
        total = _wcstoui64(lenBuf, nullptr, 10);
    }
    HANDLE f = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { error = "无法创建文件: " + WideToUtf8(destPath); return false; }
    uint64_t done = 0;
    bool ok = true;
    std::vector<char> buf(64 * 1024);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(h.request, &avail)) { error = "查询下载数据失败"; ok = false; break; }
        if (avail == 0) break;
        DWORD chunk = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
        DWORD read = 0;
        if (!WinHttpReadData(h.request, buf.data(), chunk, &read)) { error = "读取下载数据失败"; ok = false; break; }
        if (read > 0) {
            DWORD written = 0;
            if (!WriteFile(f, buf.data(), read, &written, nullptr) || written != read) { error = "写入文件失败"; ok = false; break; }
            done += written;
            if (progress) progress(done, total);
        }
    }
    CloseHandle(f);
    if (!ok) { DeleteFileW(destPath.c_str()); return false; }
    return true;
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
