#include "downloader.h"
#include "common.h"
#include "metadata.h"

#include <cwctype>
#include <algorithm>
#include <cstdio>

namespace dl {

static const std::wstring kBaseUrl = L"https://monster-siren.hypergryph.com/api";

std::wstring Song::ArtistsText() const {
    std::wstring out;
    for (size_t i = 0; i < artists.size(); ++i) {
        if (i) out += L", ";
        out += common::Utf8ToWide(artists[i]);
    }
    return out;
}

// ---- 动态加载 libvlc（无需 VLC 开发头文件）----
struct VlcPlayer::Impl {
    HMODULE dll = nullptr;
    void* instance = nullptr;
    void* player = nullptr;
    void* media = nullptr;
    std::mutex mtx;

    using NewFn = void* (*)(int, const char* const*);
    using ReleaseInstFn = void (*)(void*);
    using MediaNewLocationFn = void* (*)(void*, const char*);
    using MediaReleaseFn = void (*)(void*);
    using MediaPlayerNewFromMediaFn = void* (*)(void*);
    using MediaPlayerReleaseFn = void (*)(void*);
    using PlayFn = int (*)(void*);
    using StopFn = void (*)(void*);
    using GetTimeFn = long long (*)(void*);
    using SetTimeFn = void (*)(void*, long long);
    using GetDurationFn = long long (*)(void*);
    using ParseFn = void (*)(void*);

    ReleaseInstFn releaseInst = nullptr;
    MediaReleaseFn releaseMedia = nullptr;
    MediaPlayerReleaseFn releasePlayer = nullptr;
    StopFn stop = nullptr;
    GetTimeFn getTime = nullptr;
    SetTimeFn setTime = nullptr;
    GetDurationFn getDuration = nullptr;
    MediaNewLocationFn mediaNewLocation = nullptr;
    MediaPlayerNewFromMediaFn playerNewFromMedia = nullptr;
    PlayFn play = nullptr;

    ~Impl() { Release(); if (dll) FreeLibrary(dll); }

    static std::wstring FindVlcDir() {
        HKEY roots[] = {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER};
        for (HKEY root : roots) {
            HKEY key = nullptr;
            if (RegOpenKeyExW(root, L"SOFTWARE\\VideoLAN\\VLC", 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS ||
                RegOpenKeyExW(root, L"SOFTWARE\\VideoLAN\\VLC", 0, KEY_READ, &key) == ERROR_SUCCESS) {
                wchar_t buf[MAX_PATH] = {};
                DWORD size = sizeof(buf), type = 0;
                if (RegQueryValueExW(key, L"InstallDir", nullptr, &type, reinterpret_cast<LPBYTE>(buf), &size) == ERROR_SUCCESS && type == REG_SZ) {
                    RegCloseKey(key);
                    return buf;
                }
                RegCloseKey(key);
            }
        }
        const wchar_t* candidates[] = {L"D:\\Program Files\\VideoLAN\\VLC", L"C:\\Program Files\\VideoLAN\\VLC", L"C:\\Program Files (x86)\\VideoLAN\\VLC"};
        for (auto c : candidates) {
            if (GetFileAttributesW(c) != INVALID_FILE_ATTRIBUTES) return c;
        }
        return {};
    }

    bool Load(std::string& error) {
        if (player) return true;
        std::wstring dir = FindVlcDir();
        if (dir.empty()) { error = "未找到 VLC 安装目录（需要 libvlc.dll）"; return false; }
        dll = LoadLibraryExW(common::JoinPath(dir, L"libvlc.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!dll) { error = "加载 libvlc.dll 失败: " + std::to_string(GetLastError()); return false; }
        auto newInst = reinterpret_cast<NewFn>(GetProcAddress(dll, "libvlc_new"));
        releaseInst = reinterpret_cast<ReleaseInstFn>(GetProcAddress(dll, "libvlc_release"));
        mediaNewLocation = reinterpret_cast<MediaNewLocationFn>(GetProcAddress(dll, "libvlc_media_new_location"));
        releaseMedia = reinterpret_cast<MediaReleaseFn>(GetProcAddress(dll, "libvlc_media_release"));
        playerNewFromMedia = reinterpret_cast<MediaPlayerNewFromMediaFn>(GetProcAddress(dll, "libvlc_media_player_new_from_media"));
        releasePlayer = reinterpret_cast<MediaPlayerReleaseFn>(GetProcAddress(dll, "libvlc_media_player_release"));
        play = reinterpret_cast<PlayFn>(GetProcAddress(dll, "libvlc_media_player_play"));
        stop = reinterpret_cast<StopFn>(GetProcAddress(dll, "libvlc_media_player_stop"));
        getTime = reinterpret_cast<GetTimeFn>(GetProcAddress(dll, "libvlc_media_player_get_time"));
        setTime = reinterpret_cast<SetTimeFn>(GetProcAddress(dll, "libvlc_media_player_set_time"));
        getDuration = reinterpret_cast<GetDurationFn>(GetProcAddress(dll, "libvlc_media_get_duration"));
        auto parse = reinterpret_cast<ParseFn>(GetProcAddress(dll, "libvlc_media_parse"));
        if (!newInst || !releaseInst || !mediaNewLocation || !releaseMedia || !playerNewFromMedia || !releasePlayer || !play || !stop || !getTime || !setTime || !getDuration) {
            error = "libvlc.dll 接口不完整";
            return false;
        }
        instance = newInst(0, nullptr);
        if (!instance) { error = "libvlc_new 失败（请检查 VLC 安装）"; return false; }
        (void)parse;
        return true;
    }

    void Release() {
        if (player && stop) stop(player);
        if (player && releasePlayer) releasePlayer(player);
        if (media && releaseMedia) releaseMedia(media);
        if (instance && releaseInst) releaseInst(instance);
        player = nullptr;
        media = nullptr;
        instance = nullptr;
    }

    bool PlayPath(const std::wstring& path, std::string& error) {
        std::lock_guard<std::mutex> lock(mtx);
        if (!Load(error)) return false;
        if (player && stop) stop(player);
        if (player && releasePlayer) releasePlayer(player);
        if (media && releaseMedia) releaseMedia(media);
        player = nullptr;
        media = nullptr;

        std::string uri = "file:///";
        std::string utf8 = common::WideToUtf8(path);
        std::replace(utf8.begin(), utf8.end(), '\\', '/');
        const char* hex = "0123456789ABCDEF";
        for (unsigned char c : utf8) {
            if (c == '/' || c == ':' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') uri += static_cast<char>(c);
            else { uri += '%'; uri += hex[c >> 4]; uri += hex[c & 0xF]; }
        }
        media = mediaNewLocation(instance, uri.c_str());
        if (!media) { error = "VLC 无法创建媒体对象"; return false; }
        auto parse = reinterpret_cast<ParseFn>(GetProcAddress(dll, "libvlc_media_parse"));
        if (parse) parse(media);
        player = playerNewFromMedia(media);
        if (!player) { error = "VLC 无法创建播放器"; return false; }
        if (play(player) != 0) { error = "VLC 播放失败"; return false; }
        return true;
    }
};

VlcPlayer::VlcPlayer() : impl_(new Impl()) {}
VlcPlayer::~VlcPlayer() = default;
bool VlcPlayer::PlayFile(const std::wstring& path, std::string& error) { return impl_->PlayPath(path, error); }
void VlcPlayer::Stop() { std::lock_guard<std::mutex> lock(impl_->mtx); if (impl_->player && impl_->stop) impl_->stop(impl_->player); }
long long VlcPlayer::GetTimeMs() { std::lock_guard<std::mutex> lock(impl_->mtx); return (impl_->player && impl_->getTime) ? impl_->getTime(impl_->player) : 0; }
long long VlcPlayer::GetDurationMs() { std::lock_guard<std::mutex> lock(impl_->mtx); return (impl_->media && impl_->getDuration) ? impl_->getDuration(impl_->media) : 0; }
void VlcPlayer::SetTimeMs(long long ms) { std::lock_guard<std::mutex> lock(impl_->mtx); if (impl_->player && impl_->setTime) impl_->setTime(impl_->player, ms); }
void VlcPlayer::CleanupFiles() { Stop(); }

// ---- Downloader ----
Downloader::Downloader() {
    common::EnsureDir(OutputDir());
}

std::wstring Downloader::OutputDir() const {
    std::wstring configured = common::GetConfiguredDownloadDir();
    if (!configured.empty()) return configured;
    return L"downloads";
}

std::vector<Song> Downloader::GetSongs(std::string& error) {
    std::string raw;
    auto res = common::HttpGet(kBaseUrl + L"/songs", 30000);
    if (res.ok) {
        raw = res.body;
        common::WriteFileBytes(common::JoinPath(common::GetAppDataDir(), L"songs.json"), raw);
    } else if (!common::ReadFileBytes(common::JoinPath(common::GetAppDataDir(), L"songs.json"), raw)) {
        error = res.error;
        return {};
    }
    common::Json root;
    std::vector<Song> songs;
    if (!common::ParseJson(raw, root)) { error = "歌曲列表 JSON 解析失败"; return {}; }
    const common::Json* data = root.Find("data");
    const common::Json* list = data ? data->Find("list") : nullptr;
    if (!list || list->type != common::Json::Array) { error = "歌曲列表格式不正确"; return {}; }
    for (const auto& item : list->arr) {
        Song s;
        if (const auto* c = item.Find("cid")) s.cid = c->AsString();
        if (const auto* n = item.Find("name")) s.name = n->AsString();
        if (const auto* a = item.Find("albumCid")) s.albumCid = a->AsString();
        if (const auto* an = item.Find("albumName")) s.albumName = an->AsString();
        if (const auto* ar = item.Find("artists"); ar && ar->type == common::Json::Array) {
            for (const auto& a : ar->arr) s.artists.push_back(a.AsString());
        }
        if (!s.cid.empty()) songs.push_back(std::move(s));
    }
    return songs;
}

bool Downloader::GetSongDetail(const std::string& cid, std::string& sourceUrl, std::string& coverUrl, std::string& error) {
    std::string lyricUrl;
    return GetSongDetailEx(cid, sourceUrl, coverUrl, lyricUrl, error);
}

bool Downloader::GetSongDetailEx(const std::string& cid, std::string& sourceUrl, std::string& coverUrl,
                                 std::string& lyricUrl, std::string& error) {
    std::wstring url = kBaseUrl + L"/song/" + common::Utf8ToWide(common::UrlEncodeUtf8(cid));
    auto res = common::HttpGet(url, 30000);
    if (!res.ok) { error = res.error; return false; }
    common::Json root;
    if (!common::ParseJson(res.body, root)) { error = "歌曲详情 JSON 解析失败"; return false; }
    const common::Json* code = root.Find("code");
    if (code && code->type == common::Json::Number && code->number != 0) { error = "歌曲详情接口返回错误码"; return false; }
    const common::Json* data = root.Find("data");
    if (!data) { error = "歌曲详情缺少 data 字段"; return false; }
    if (const auto* s = data->Find("sourceUrl")) sourceUrl = s->AsString();
    if (const auto* c = data->Find("coverUrl")) coverUrl = c->AsString();
    if (coverUrl.empty()) if (const auto* c = data->Find("albumCover")) coverUrl = c->AsString();
    if (coverUrl.empty()) if (const auto* c = data->Find("mvCoverUrl")) coverUrl = c->AsString();
    if (const auto* l = data->Find("lyricUrl")) lyricUrl = l->AsString();
    if (sourceUrl.empty()) { error = "未找到无损音质链接"; return false; }
    return true;
}

static std::string ExtensionFromUrl(const std::string& url, const std::string& fallback) {
    std::string clean = url.substr(0, url.find_first_of("?#"));
    size_t slash = clean.find_last_of('/');
    size_t dot = clean.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return fallback;
    std::string ext = clean.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext.size() < 2 || ext.size() > 6) return fallback;
    return ext;
}

bool Downloader::DownloadSong(const Song& song, std::function<void(int)> progress, std::string& error) {
    isDownloading_ = true;
    struct Guard { std::atomic<bool>& flag; ~Guard() { flag = false; } } guard{isDownloading_};

    DownloadSettings settings;
    {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        settings = settings_;
    }

    // 已经下载过则直接复用，避免重复下载
    std::wstring existing = FindLocalDownload(song);
    if (!existing.empty()) {
        if (settings.downloadLyrics) {
            size_t dot = existing.find_last_of(L'.');
            std::wstring lrc = (dot == std::wstring::npos) ? existing + L".lrc" : existing.substr(0, dot) + L".lrc";
            if (GetFileAttributesW(lrc.c_str()) == INVALID_FILE_ATTRIBUTES) {
                std::string lyricUrl, src, cover;
                if (GetSongDetailEx(song.cid, src, cover, lyricUrl, error) && !lyricUrl.empty()) {
                    auto lres = common::HttpGet(common::Utf8ToWide(lyricUrl), 20000);
                    if (lres.ok && !lres.body.empty()) common::WriteFileBytes(lrc, lres.body);
                }
            }
        }
        return true;
    }

    std::string sourceUrl, coverUrl, lyricUrl;
    if (!GetSongDetailEx(song.cid, sourceUrl, coverUrl, lyricUrl, error)) return false;
    std::string ext = ExtensionFromUrl(sourceUrl, ".flac");
    common::EnsureDir(OutputDir());
    std::wstring title = common::Utf8ToWide(song.name);
    std::wstring baseName = common::SanitizeFileName(title + L" - " + song.ArtistsText());
    std::wstring filepath = common::JoinPath(OutputDir(), baseName + common::Utf8ToWide(ext));

    common::DownloadOptions options;
    options.threads = settings.threads;
    options.resume = settings.resume;

    int lastPct = -1;
    if (!common::HttpDownloadFileEx(common::Utf8ToWide(sourceUrl), filepath, options,
            [&](uint64_t done, uint64_t total) {
                if (progress && total > 0) {
                    int pct = static_cast<int>(done * 100 / total);
                    if (pct != lastPct) { lastPct = pct; progress(pct); }
                }
            }, error, 180000)) {
        return false;
    }

    RememberDownload(song.cid, filepath);

    if (settings.downloadLyrics && !lyricUrl.empty()) {
        auto lres = common::HttpGet(common::Utf8ToWide(lyricUrl), 20000);
        if (lres.ok && !lres.body.empty()) {
            common::WriteFileBytes(common::JoinPath(OutputDir(), baseName + L".lrc"), lres.body);
        }
    }

    if (coverUrl.empty()) {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        auto it = albumCovers_.find(song.albumCid);
        if (it != albumCovers_.end()) coverUrl = it->second;
    }
    std::string coverData;
    if (!coverUrl.empty()) {
        auto cover = common::HttpGet(common::Utf8ToWide(coverUrl), 30000);
        if (cover.ok) coverData = cover.body;
    }
    std::string tagError;
    metadata::WriteMetadata(filepath, ext, title, song.ArtistsText(), common::Utf8ToWide(song.albumName), coverData, tagError);
    return true;
}

void Downloader::SetDownloadSettings(const DownloadSettings& settings) {
    std::lock_guard<std::mutex> lock(cacheMutex_);
    settings_ = settings;
}

DownloadSettings Downloader::GetDownloadSettings() const {
    std::lock_guard<std::mutex> lock(cacheMutex_);
    return settings_;
}

std::wstring Downloader::Find7zaPath() {
    std::wstring local = common::JoinPath(common::GetExeDir(), L"7za.exe");
    if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES) return local;
    std::wstring appdata = common::JoinPath(common::GetAppDataDir(), L"7za.exe");
    if (GetFileAttributesW(appdata.c_str()) != INVALID_FILE_ATTRIBUTES) return appdata;
    wchar_t found[32768] = {};
    if (SearchPathW(nullptr, L"7za.exe", nullptr, ARRAYSIZE(found), found, nullptr)) return found;
    return {};
}

bool Downloader::CreateArchive(const std::wstring& zipPath, const std::vector<std::wstring>& files, std::string& error) {
    if (files.empty()) { error = "没有需要打包的文件"; return false; }
    std::wstring tool = Find7zaPath();
    if (tool.empty()) { error = "未找到内置的 7za.exe"; return false; }

    wchar_t full[32768] = {};
    std::wstring absZip = zipPath;
    if (GetFullPathNameW(zipPath.c_str(), ARRAYSIZE(full), full, nullptr)) absZip = full;

    std::vector<std::wstring> absFiles;
    absFiles.reserve(files.size());
    for (const auto& f : files) {
        wchar_t fbuf[32768] = {};
        if (GetFullPathNameW(f.c_str(), ARRAYSIZE(fbuf), fbuf, nullptr)) absFiles.emplace_back(fbuf);
        else absFiles.push_back(f);
    }

    size_t slash = absZip.find_last_of(L"\\/");
    std::wstring workdir = (slash == std::wstring::npos) ? common::GetExeDir() : absZip.substr(0, slash);
    common::EnsureDir(workdir);

    // 极限压缩 + 由 7za 按 CPU 核心数自动分配线程
    std::wstring cmd = L"\"" + tool + L"\" a -tzip -mx=9 -mmt=on -y \"" + absZip + L"\"";
    for (const auto& f : absFiles) cmd += L" \"" + f + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        workdir.c_str(), &si, &pi)) {
        error = "启动 7za.exe 失败: " + std::to_string(GetLastError());
        return false;
    }
    WaitForSingleObject(pi.hProcess, 600000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) { error = "7za.exe 返回错误码 " + std::to_string(code); return false; }
    if (GetFileAttributesW(absZip.c_str()) == INVALID_FILE_ATTRIBUTES) { error = "压缩包未生成"; return false; }
    return true;
}

static bool FileNonEmpty(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 0;
    CloseHandle(f);
    return ok;
}

static bool IsAudioFile(const std::wstring& name) {
    std::wstring lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return lower.size() >= 4 && ((lower.size() > 5 && lower.rfind(L".flac") == lower.size() - 5) || lower.rfind(L".mp3") == lower.size() - 4 ||
                                lower.rfind(L".wav") == lower.size() - 4 || lower.rfind(L".ogg") == lower.size() - 4 ||
                                lower.rfind(L".m4a") == lower.size() - 4);
}

void Downloader::RememberDownload(const std::string& cid, const std::wstring& path) {
    std::lock_guard<std::mutex> lock(cacheMutex_);
    localFiles_[cid] = path;
}

std::wstring Downloader::FindLocalDownload(const Song& song) {
    {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        auto it = localFiles_.find(song.cid);
        if (it != localFiles_.end() && FileNonEmpty(it->second)) return it->second;
    }
    const std::wstring prefix = common::SanitizeFileName(common::Utf8ToWide(song.name) + L" - " + song.ArtistsText());
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(common::JoinPath(OutputDir(), L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        std::wstring found;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring fn = fd.cFileName;
            if (!IsAudioFile(fn)) continue;
            if (fn.size() >= prefix.size() && _wcsnicmp(fn.c_str(), prefix.c_str(), prefix.size()) == 0) {
                found = common::JoinPath(OutputDir(), fn);
                break;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (!found.empty()) RememberDownload(song.cid, found);
        return found;
    }
    return {};
}

bool Downloader::EnsurePreviewFile(const Song& song, std::wstring& outPath, bool& fromDownload, bool& fromCache, std::string& error) {
    fromDownload = false;
    fromCache = false;
    std::wstring downloaded = FindLocalDownload(song);
    if (!downloaded.empty()) {
        outPath = downloaded;
        fromDownload = true;
        return true;
    }
    std::wstring dir = common::JoinPath(common::GetAppDataDir(), L"preview");
    common::EnsureDir(dir);
    std::wstring prefix = common::Utf8ToWide(song.cid) + L".";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(common::JoinPath(dir, prefix + L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring fn = fd.cFileName;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && IsAudioFile(fn) && fn.rfind(prefix, 0) == 0) {
                std::wstring p = common::JoinPath(dir, fn);
                if (FileNonEmpty(p)) {
                    FindClose(h);
                    outPath = p;
                    fromCache = true;
                    return true;
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::string sourceUrl, coverUrl;
    if (!GetSongDetail(song.cid, sourceUrl, coverUrl, error)) return false;
    std::string ext = ExtensionFromUrl(sourceUrl, ".wav");
    std::wstring target = common::JoinPath(dir, prefix.substr(0, prefix.size() - 1) + common::Utf8ToWide(ext));
    if (!common::HttpDownloadFile(common::Utf8ToWide(sourceUrl), target, nullptr, error, 180000)) return false;
    outPath = target;
    return true;
}

bool Downloader::PreviewSong(const Song& song, std::string& error) {
    StopPreview();
    std::wstring path;
    bool fromDownload = false, fromCache = false;
    if (!EnsurePreviewFile(song, path, fromDownload, fromCache, error)) return false;
    return player_.PlayFile(path, error);
}

std::wstring AlbumInfo::ArtistsText() const {
    std::wstring out;
    for (size_t i = 0; i < artistes.size(); ++i) {
        if (i) out += L", ";
        out += common::Utf8ToWide(artistes[i]);
    }
    return out;
}

bool Downloader::GetAlbums(std::vector<AlbumInfo>& out, std::string& error) {
    std::wstring cachePath = common::JoinPath(common::GetAppDataDir(), L"albums.json");
    std::string raw;
    auto res = common::HttpGet(kBaseUrl + L"/albums", 30000);
    if (res.ok) {
        raw = res.body;
        common::WriteFileBytes(cachePath, raw);
    } else if (!common::ReadFileBytes(cachePath, raw)) {
        error = res.error;
        return false;
    }
    common::Json root;
    if (!common::ParseJson(raw, root)) { error = "专辑 JSON 解析失败"; return false; }
    const common::Json* data = root.Find("data");
    if (!data || data->type != common::Json::Array) { error = "专辑数据格式不正确"; return false; }
    std::vector<AlbumInfo> list;
    std::map<std::string, std::string> covers;
    for (const auto& item : data->arr) {
        AlbumInfo a;
        if (const auto* c = item.Find("cid")) a.cid = c->AsString();
        if (const auto* n = item.Find("name")) a.name = n->AsString();
        if (const auto* c = item.Find("coverUrl")) a.coverUrl = c->AsString();
        if (const auto* ar = item.Find("artistes"); ar && ar->type == common::Json::Array) {
            for (const auto& x : ar->arr) a.artistes.push_back(x.AsString());
        }
        if (!a.cid.empty()) {
            if (!a.coverUrl.empty()) covers[a.cid] = a.coverUrl;
            list.push_back(std::move(a));
        }
    }
    SetAlbumCovers(covers);
    out = std::move(list);
    return true;
}

bool Downloader::GetAlbumCovers(std::map<std::string, std::string>& albumCidToUrl, std::string& error) {
    std::wstring cachePath = common::JoinPath(common::GetAppDataDir(), L"albums.json");
    std::string raw;
    auto res = common::HttpGet(kBaseUrl + L"/albums", 30000);
    if (res.ok) {
        raw = res.body;
        common::WriteFileBytes(cachePath, raw);
    } else if (!common::ReadFileBytes(cachePath, raw)) {
        error = res.error;
        return false;
    }
    common::Json root;
    if (!common::ParseJson(raw, root)) { error = "专辑 JSON 解析失败"; return false; }
    const common::Json* data = root.Find("data");
    if (!data || data->type != common::Json::Array) { error = "专辑数据格式不正确"; return false; }
    std::map<std::string, std::string> mapOut;
    for (const auto& item : data->arr) {
        std::string cid, cover;
        if (const auto* c = item.Find("cid")) cid = c->AsString();
        if (const auto* c = item.Find("coverUrl")) cover = c->AsString();
        if (!cid.empty() && !cover.empty()) mapOut[cid] = cover;
    }
    albumCidToUrl = mapOut;
    SetAlbumCovers(mapOut);
    return true;
}

void Downloader::SetAlbumCovers(const std::map<std::string, std::string>& albumCidToUrl) {
    std::lock_guard<std::mutex> lock(cacheMutex_);
    albumCovers_ = albumCidToUrl;
}

std::wstring Downloader::CoverCacheDir() {
    std::wstring dir = common::JoinPath(common::GetAppDataDir(), L"covers");
    common::EnsureDir(dir);
    return dir;
}

void Downloader::StopPreview() {
    player_.Stop();
}

void Downloader::CleanTempFiles() {
    player_.Stop();
}

} // namespace dl
