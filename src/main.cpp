#include "common.h"
#include "crash.h"
#include "downloader.h"

#include <windows.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cwctype>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <set>
#include <string>
#include <thread>
#include <vector>

static const wchar_t kMainClass[] = L"MonsterSirenDownloaderMainWindow";
static const wchar_t kGridClass[] = L"MonsterSirenCoverGridWindow";

#define WM_APP_STATUS          (WM_APP + 1)
#define WM_APP_SONGS_LOADED    (WM_APP + 2)
#define WM_APP_PREVIEW_DONE    (WM_APP + 3)
#define WM_APP_BATCH_PROGRESS  (WM_APP + 4)
#define WM_APP_BATCH_DONE      (WM_APP + 5)
#define WM_APP_ALBUMS_LOADED   (WM_APP + 6)
#define WM_APP_COVER_READY     (WM_APP + 7)

enum ControlId {
    IdSearchEdit = 101, IdSearchBtn, IdResetBtn, IdSearchLabel,
    IdDownloadAll = 110, IdStopPreview, IdTrackBar, IdTimeLabel,
    IdProgressBar = 120, IdStatusBar = 140,
    IdTabControl = 160, IdAlbumCountLabel = 161,
    IdRangeLabel = 170, IdRangeEdit = 171, IdThreadLabel = 172, IdThreadInfo = 173,
    IdLyricCheck = 174, IdZipCheck = 175
};

struct BatchResult {
    int success;
    int total;
    std::wstring note;
};

struct AppState {
    HWND hwnd = nullptr;
    HWND tab = nullptr;
    HWND searchEdit = nullptr, grid = nullptr;
    HWND albumGrid = nullptr, albumCountLabel = nullptr;
    HWND trackBar = nullptr, timeLabel = nullptr, statusBar = nullptr, progressBar = nullptr;
    HWND rangeEdit = nullptr, lyricCheck = nullptr, zipCheck = nullptr;
    HFONT font = nullptr;

    dl::Downloader downloader;
    std::vector<dl::Song> songs, filtered;
    std::vector<dl::AlbumInfo> albums;
    int activeTab = 0;
    int scrollPos = 0, albumScrollPos = 0;
    bool batchRunning = false;
    bool previewing = false;
    std::atomic<bool> closing{false};
    std::atomic<long long> previewSeq{0};

    std::map<std::string, std::wstring> albumNames;
    std::mutex coverMtx;
    std::map<std::string, std::string> albumCoverUrls;
    std::map<std::string, HBITMAP> coverBitmaps;
    std::set<std::string> coverQueued;
    std::queue<std::string> coverQueue;
    std::condition_variable coverCv;
    bool coverWorkersStarted = false;

    std::mutex dlMtx;
    std::set<std::string> downloadingCids;
};

static AppState g_app;

static std::wstring LowerWide(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

static std::wstring FormatTime(long long ms) {
    if (ms < 0) ms = 0;
    long long sec = ms / 1000;
    wchar_t buf[32];
    swprintf(buf, ARRAYSIZE(buf), L"%lld:%02lld", sec / 60, sec % 60);
    return buf;
}

static void SetStatus(const std::wstring& text) {
    if (g_app.statusBar) SendMessageW(g_app.statusBar, SB_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

static void PostStatus(const std::wstring& text) {
    if (!g_app.closing.load()) PostMessageW(g_app.hwnd, WM_APP_STATUS, 0, reinterpret_cast<LPARAM>(new std::wstring(text)));
}

static HWND MakeControl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
    HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 100, 28, parent,
                             reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), nullptr, nullptr);
    if (h && g_app.font) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font), TRUE);
    return h;
}

static std::string CoverUrlExt(const std::string& url) {
    std::string low = url.substr(0, url.find_first_of("?#"));
    for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.size() >= 4 && low.compare(low.size() - 4, 4, ".png") == 0) return ".png";
    if (low.size() >= 5 && low.compare(low.size() - 5, 5, ".jpeg") == 0) return ".jpeg";
    return ".jpg";
}

static std::wstring CoverCacheFile(const std::string& albumCid, const std::string& coverUrl) {
    return common::JoinPath(dl::Downloader::CoverCacheDir(), common::SanitizeFileName(common::Utf8ToWide(albumCid)) + common::Utf8ToWide(CoverUrlExt(coverUrl)));
}

// ---- 封面后台下载与解码（GDI+ 缩略图缓存到内存）----
static HBITMAP LoadCoverBitmap(const std::wstring& path) {
    Gdiplus::Bitmap src(path.c_str());
    if (src.GetLastStatus() != Gdiplus::Ok) return nullptr;
    const int size = 256;
    Gdiplus::Bitmap thumb(size, size, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(&thumb);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.Clear(Gdiplus::Color(255, 255, 255, 255));
    int sw = static_cast<int>(src.GetWidth()), sh = static_cast<int>(src.GetHeight());
    if (sw <= 0 || sh <= 0) return nullptr;
    float scale = std::min(static_cast<float>(size) / sw, static_cast<float>(size) / sh);
    int dw = static_cast<int>(sw * scale), dh = static_cast<int>(sh * scale);
    g.DrawImage(&src, (size - dw) / 2, (size - dh) / 2, dw, dh);
    HBITMAP hBmp = nullptr;
    if (thumb.GetHBITMAP(Gdiplus::Color(255, 255, 255, 255), &hBmp) != Gdiplus::Ok) return nullptr;
    return hBmp;
}

static void StartCoverWorkers() {
    std::lock_guard<std::mutex> lock(g_app.coverMtx);
    if (g_app.coverWorkersStarted) return;
    g_app.coverWorkersStarted = true;
    for (int i = 0; i < 4; ++i) {
        std::thread([] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            for (;;) {
                std::string key;
                {
                    std::unique_lock<std::mutex> lock(g_app.coverMtx);
                    g_app.coverCv.wait(lock, [] { return !g_app.coverQueue.empty() || g_app.closing.load(); });
                    if (g_app.closing.load() && g_app.coverQueue.empty()) break;
                    key = g_app.coverQueue.front();
                    g_app.coverQueue.pop();
                }
                std::string url;
                {
                    std::lock_guard<std::mutex> lock(g_app.coverMtx);
                    auto it = g_app.albumCoverUrls.find(key);
                    if (it != g_app.albumCoverUrls.end()) url = it->second;
                }
                HBITMAP bmp = nullptr;
                if (!url.empty()) {
                    std::wstring cachePath = CoverCacheFile(key, url);
                    std::string header;
                    bool haveCache = common::ReadFileBytes(cachePath, header) && header.size() > 64;
                    if (!haveCache) {
                        auto res = common::HttpGet(common::Utf8ToWide(url), 20000);
                        if (res.ok && res.body.size() > 64) {
                            common::WriteFileBytes(cachePath, res.body);
                            haveCache = true;
                        }
                    }
                    if (haveCache) bmp = LoadCoverBitmap(cachePath);
                }
                {
                    std::lock_guard<std::mutex> lock(g_app.coverMtx);
                    if (bmp) {
                        auto it = g_app.coverBitmaps.find(key);
                        if (it != g_app.coverBitmaps.end()) DeleteObject(it->second);
                        g_app.coverBitmaps[key] = bmp;
                    } else {
                        g_app.coverQueued.erase(key);
                    }
                }
                if (!g_app.closing.load()) PostMessageW(g_app.hwnd, WM_APP_COVER_READY, 0, 0);
            }
            CoUninitialize();
        }).detach();
    }
}

static void QueueCoversForKeys(const std::vector<std::string>& keys) {
    std::lock_guard<std::mutex> lock(g_app.coverMtx);
    for (const auto& k : keys) {
        if (k.empty() || g_app.albumCoverUrls.find(k) == g_app.albumCoverUrls.end()) continue;
        if (g_app.coverBitmaps.count(k)) continue;
        if (g_app.coverQueued.insert(k).second) g_app.coverQueue.push(k);
    }
    if (!g_app.coverQueue.empty()) g_app.coverCv.notify_all();
}

// ---- 封面网格布局与绘制（GWLP_USERDATA=1 表示专辑网格）----
static bool IsAlbumGrid(HWND grid) { return GetWindowLongPtrW(grid, GWLP_USERDATA) == 1; }
static int& GridScrollRef(HWND grid) { return IsAlbumGrid(grid) ? g_app.albumScrollPos : g_app.scrollPos; }

struct GridMetrics {
    int cols = 1, cardW = 196, cardH = 276, coverSize = 172, gap = 14, margin = 14, clientW = 0, clientH = 0, maxScroll = 0;
};

static GridMetrics CalcGridMetrics(HWND grid) {
    RECT rc; GetClientRect(grid, &rc);
    GridMetrics m;
    m.cardH = 298;
    m.clientW = rc.right; m.clientH = rc.bottom;
    int strideX = m.cardW + m.gap;
    m.cols = std::max(1, (m.clientW - m.margin * 2 + m.gap) / strideX);
    int count = IsAlbumGrid(grid) ? static_cast<int>(g_app.albums.size()) : static_cast<int>(g_app.filtered.size());
    int rows = static_cast<int>((count + m.cols - 1) / m.cols);
    int contentH = m.margin * 2 + (rows > 0 ? rows * m.cardH + (rows - 1) * m.gap : 0);
    m.maxScroll = std::max(0, contentH - m.clientH);
    return m;
}

static void UpdateGridScrollInfo(HWND grid, const GridMetrics& m) {
    int& scrollPos = GridScrollRef(grid);
    scrollPos = std::max(0, std::min(m.maxScroll, scrollPos));
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = m.maxScroll;
    si.nPage = m.clientH;
    si.nPos = scrollPos;
    SetScrollInfo(grid, SB_VERT, &si, TRUE);
}

static void SetGridScroll(HWND grid, int pos) {
    GridMetrics m = CalcGridMetrics(grid);
    int& scrollPos = GridScrollRef(grid);
    int clamped = std::max(0, std::min(m.maxScroll, pos));
    if (clamped != scrollPos) {
        scrollPos = clamped;
        UpdateGridScrollInfo(grid, m);
        InvalidateRect(grid, nullptr, FALSE);
    }
}

static void CardRects(int index, int originY, const GridMetrics& m, RECT& cardRc, RECT& coverRc, RECT& prevRc, RECT& dlRc) {
    int row = index / m.cols, col = index % m.cols;
    int x = m.margin + col * (m.cardW + m.gap);
    int y = originY + m.margin + row * (m.cardH + m.gap);
    cardRc = {x, y, x + m.cardW, y + m.cardH};
    coverRc = {x + 12, y + 10, x + m.cardW - 12, y + 10 + m.coverSize};
    int btnY = y + m.cardH - 38;
    prevRc = {x + 10, btnY, x + m.cardW / 2 - 3, btnY + 28};
    dlRc = {x + m.cardW / 2 + 3, btnY, x + m.cardW - 10, btnY + 28};
}

static void DrawPushButton(HDC hdc, const RECT& rcIn, const wchar_t* text) {
    RECT rc = rcIn;
    DrawFrameControl(hdc, &rc, DFC_BUTTON, DFCS_BUTTONPUSH);
    RECT inner = rc;
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, GetSysColor(COLOR_BTNTEXT));
    DrawTextW(hdc, text, -1, &inner, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void PaintGrid(HWND grid) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(grid, &ps);
    RECT client; GetClientRect(grid, &client);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, std::max(1L, client.right), std::max(1L, client.bottom));
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    HBRUSH winBrush = GetSysColorBrush(COLOR_WINDOW);
    FillRect(mem, &client, winBrush);
    SetBkMode(mem, TRANSPARENT);

    bool isAlbum = IsAlbumGrid(grid);
    GridMetrics m = CalcGridMetrics(grid);
    HGDIOBJ oldFont = SelectObject(mem, g_app.font);
    std::vector<std::string> needCovers;
    HBRUSH borderBrush = CreateSolidBrush(GetSysColor(COLOR_3DSHADOW));
    HBRUSH placeholderBrush = CreateSolidBrush(GetSysColor(COLOR_3DFACE));
    int& scrollPos = GridScrollRef(grid);

    int total = isAlbum ? static_cast<int>(g_app.albums.size()) : static_cast<int>(g_app.filtered.size());
    for (int i = 0; i < total; ++i) {
        RECT cardRc, coverRc, prevRc, dlRc;
        CardRects(i, -scrollPos, m, cardRc, coverRc, prevRc, dlRc);
        if (cardRc.bottom < 0 || cardRc.top > m.clientH) continue;

        FillRect(mem, &cardRc, winBrush);
        FrameRect(mem, &cardRc, borderBrush);

        std::string key, nameUtf8;
        std::wstring artist;
        if (isAlbum) {
            key = g_app.albums[i].cid;
            nameUtf8 = g_app.albums[i].name;
            artist = g_app.albums[i].ArtistsText();
        } else {
            key = g_app.filtered[i].albumCid;
            nameUtf8 = g_app.filtered[i].name;
            artist = g_app.filtered[i].ArtistsText();
        }

        HBITMAP cover = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_app.coverMtx);
            if (!key.empty()) {
                auto it = g_app.coverBitmaps.find(key);
                if (it != g_app.coverBitmaps.end()) cover = it->second;
            }
        }
        if (cover) {
            HDC srcDc = CreateCompatibleDC(mem);
            HGDIOBJ oldSrc = SelectObject(srcDc, cover);
            SetStretchBltMode(mem, HALFTONE);
            StretchBlt(mem, coverRc.left, coverRc.top, coverRc.right - coverRc.left, coverRc.bottom - coverRc.top,
                       srcDc, 0, 0, 256, 256, SRCCOPY);
            SelectObject(srcDc, oldSrc);
            DeleteDC(srcDc);
        } else {
            FillRect(mem, &coverRc, placeholderBrush);
            if (!key.empty()) needCovers.push_back(key);
            SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
            RECT hint = coverRc;
            DrawTextW(mem, L"封面加载中", -1, &hint, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        FrameRect(mem, &coverRc, borderBrush);

        SetTextColor(mem, GetSysColor(COLOR_WINDOWTEXT));
        RECT nameRc{coverRc.left, coverRc.bottom + 4, cardRc.right - 8, coverRc.bottom + 26};
        std::wstring name = common::Utf8ToWide(nameUtf8);
        DrawTextW(mem, name.c_str(), -1, &nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
        RECT artRc{coverRc.left, nameRc.bottom, cardRc.right - 8, nameRc.bottom + 20};
        DrawTextW(mem, artist.c_str(), -1, &artRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        if (!isAlbum) {
            std::wstring albumText;
            if (!g_app.filtered[i].albumName.empty()) albumText = common::Utf8ToWide(g_app.filtered[i].albumName);
            else {
                auto it = g_app.albumNames.find(g_app.filtered[i].albumCid);
                if (it != g_app.albumNames.end()) albumText = it->second;
            }
            RECT albumRc{coverRc.left, artRc.bottom, cardRc.right - 8, artRc.bottom + 20};
            DrawTextW(mem, albumText.empty() ? L"未知专辑" : albumText.c_str(), -1, &albumRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        DrawPushButton(mem, prevRc, isAlbum ? L"查看曲目" : L"试听");
        DrawPushButton(mem, dlRc, isAlbum ? L"下载专辑" : L"下载");
    }
    SelectObject(mem, oldFont);
    DeleteObject(borderBrush);
    DeleteObject(placeholderBrush);
    BitBlt(hdc, 0, 0, client.right, client.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(grid, &ps);
    if (!needCovers.empty()) QueueCoversForKeys(needCovers);
}

// ---- 异步试听 / 下载（全部在工作线程，UI 立即返回）----
static dl::Song WithAlbumName(const dl::Song& s) {
    dl::Song copy = s;
    if (copy.albumName.empty()) {
        auto it = g_app.albumNames.find(copy.albumCid);
        if (it != g_app.albumNames.end()) copy.albumName = common::WideToUtf8(it->second);
    }
    return copy;
}

static void StartPreview(const dl::Song& song) {
    long long seq = ++g_app.previewSeq;
    PostStatus((g_app.downloader.FindLocalDownload(song).empty() ? L"正在准备试听（首次将缓存）: " : L"正在加载本地文件试听: ") + common::Utf8ToWide(song.name));
    std::thread([song, seq] {
        std::string error;
        std::wstring path;
        bool fromDownload = false, fromCache = false;
        bool prepared = false;
        try { prepared = g_app.downloader.EnsurePreviewFile(song, path, fromDownload, fromCache, error); }
        catch (const std::exception& e) { error = e.what(); }
        if (!prepared) {
            if (seq == g_app.previewSeq.load()) PostStatus(L"试听失败: " + common::Utf8ToWide(error));
            return;
        }
        if (seq != g_app.previewSeq.load()) return;
        bool ok = false;
        try { ok = g_app.downloader.Player().PlayFile(path, error); }
        catch (const std::exception& e) { error = e.what(); }
        std::wstring label = fromDownload ? L"正在试听（复用已下载）: " : (fromCache ? L"正在试听（复用试听缓存）: " : L"正在试听: ");
        auto* res = new std::pair<bool, std::wstring>(ok, ok ? label + common::Utf8ToWide(song.name) : L"播放失败: " + common::Utf8ToWide(error));
        if (!g_app.closing.load()) PostMessageW(g_app.hwnd, WM_APP_PREVIEW_DONE, 0, reinterpret_cast<LPARAM>(res));
        else delete res;
    }).detach();
}

static void StopPreview() {
    ++g_app.previewSeq;
    g_app.downloader.StopPreview();
    g_app.previewing = false;
    if (g_app.trackBar) SendMessageW(g_app.trackBar, TBM_SETPOS, TRUE, 0);
    if (g_app.timeLabel) SetWindowTextW(g_app.timeLabel, L"0:00 / 0:00");
    SetStatus(L"就绪");
}

static void StartSingleDownload(const dl::Song& songIn) {
    dl::Song song = WithAlbumName(songIn);
    {
        std::lock_guard<std::mutex> lock(g_app.dlMtx);
        if (!g_app.downloadingCids.insert(song.cid).second) {
            SetStatus(L"该歌曲正在下载中: " + common::Utf8ToWide(song.name));
            return;
        }
    }
    SetStatus(L"后台下载中: " + common::Utf8ToWide(song.name));
    std::thread([song] {
        std::string error;
        bool ok = false;
        try { ok = g_app.downloader.DownloadSong(song, nullptr, error); } catch (const std::exception& e) { error = e.what(); }
        {
            std::lock_guard<std::mutex> lock(g_app.dlMtx);
            g_app.downloadingCids.erase(song.cid);
        }
        PostStatus(ok ? L"下载完成: " + common::Utf8ToWide(song.name) : L"下载失败: " + common::Utf8ToWide(song.name) + L"（" + common::Utf8ToWide(error) + L"）");
    }).detach();
}

static std::wstring GetControlText(HWND h) {
    if (!h) return {};
    int len = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    int copied = GetWindowTextW(h, s.data(), len + 1);
    s.resize(copied > 0 ? copied : 0);
    return s;
}

// 解析曲目区间，如 "1,3,5-8"（从 1 开始计）；留空表示全部
static std::vector<size_t> ParseTrackRange(const std::wstring& spec, size_t total, bool& ok) {
    ok = true;
    std::vector<size_t> out;
    std::wstring trimmed;
    for (wchar_t c : spec) if (!iswspace(static_cast<wint_t>(c))) trimmed += c;
    if (trimmed.empty()) {
        for (size_t i = 0; i < total; ++i) out.push_back(i);
        return out;
    }
    auto toNum = [](const std::wstring& s, long long& v) {
        if (s.empty()) return false;
        wchar_t* end = nullptr;
        v = wcstoll(s.c_str(), &end, 10);
        return end && *end == L'\0';
    };
    std::set<size_t> picked;
    size_t pos = 0;
    while (pos <= trimmed.size()) {
        size_t comma = trimmed.find(L',', pos);
        std::wstring token = trimmed.substr(pos, comma == std::wstring::npos ? std::wstring::npos : comma - pos);
        if (!token.empty()) {
            size_t dash = token.find(L'-');
            if (dash == std::wstring::npos) {
                long long v = 0;
                if (!toNum(token, v) || v < 1 || static_cast<size_t>(v) > total) { ok = false; return {}; }
                picked.insert(static_cast<size_t>(v - 1));
            } else {
                long long a = 0, b = 0;
                if (!toNum(token.substr(0, dash), a) || !toNum(token.substr(dash + 1), b) || a < 1 || b < a || static_cast<size_t>(b) > total) {
                    ok = false;
                    return {};
                }
                for (long long v = a; v <= b; ++v) picked.insert(static_cast<size_t>(v - 1));
            }
        }
        if (comma == std::wstring::npos) break;
        pos = comma + 1;
    }
    out.assign(picked.begin(), picked.end());
    if (out.empty()) ok = false;
    return out;
}

static void ApplyUiDownloadSettings() {
    dl::DownloadSettings s;
    s.threads = common::RecommendedThreadCount();
    s.resume = true;
    s.downloadLyrics = !g_app.lyricCheck || SendMessageW(g_app.lyricCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_app.downloader.SetDownloadSettings(s);
    HWND info = g_app.hwnd ? GetDlgItem(g_app.hwnd, IdThreadInfo) : nullptr;
    if (info) {
        SetWindowTextW(info, (L"线程 " + std::to_wstring(s.threads) + L"（按 CPU 核心数自动）").c_str());
    }
}

static std::wstring DeriveZipName(const std::vector<dl::Song>& items) {
    if (!items.empty() && !items.front().albumCid.empty()) {
        const std::string& albumCid = items.front().albumCid;
        bool same = true;
        for (const auto& s : items) {
            if (s.albumCid != albumCid) { same = false; break; }
        }
        if (same) {
            auto name = WithAlbumName(items.front()).albumName;
            if (!name.empty()) return common::Utf8ToWide(name);
            auto it = g_app.albumNames.find(albumCid);
            if (it != g_app.albumNames.end()) return it->second;
        }
    }
    return L"塞壬唱片-批量下载-" + std::to_wstring(items.size()) + L"首";
}

static void StartBatchDownload(const std::vector<dl::Song>& itemsIn) {
    if (g_app.batchRunning) { SetStatus(L"批量下载正在进行中..."); return; }
    if (itemsIn.empty()) { SetStatus(L"没有可下载的歌曲"); return; }

    bool rangeOk = true;
    std::vector<size_t> indices = ParseTrackRange(GetControlText(g_app.rangeEdit), itemsIn.size(), rangeOk);
    if (!rangeOk) {
        SetStatus(L"曲目区间格式不正确，示例：1,3,5-8（留空表示全部 " + std::to_wstring(itemsIn.size()) + L" 首）");
        return;
    }

    std::vector<dl::Song> items;
    items.reserve(indices.size());
    for (size_t i : indices) items.push_back(WithAlbumName(itemsIn[i]));

    ApplyUiDownloadSettings();
    const dl::DownloadSettings settings = g_app.downloader.GetDownloadSettings();
    const bool zipAfter = g_app.zipCheck && SendMessageW(g_app.zipCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const std::wstring zipName = DeriveZipName(items);

    g_app.batchRunning = true;
    SendMessageW(g_app.progressBar, PBM_SETPOS, 0, 0);
    SetStatus(L"正在后台下载 " + std::to_wstring(items.size()) + L" 首歌曲（" + std::to_wstring(settings.threads) + L" 线程/首）...");

    std::thread([items, zipAfter, zipName] {
        struct Shared {
            std::atomic<size_t> next{0};
            std::atomic<int> completed{0}, success{0}, lastOverall{-1};
            std::vector<std::atomic<int>> itemPct;
            explicit Shared(size_t n) : itemPct(n) { for (auto& v : itemPct) v.store(0); }
        };
        auto shared = std::make_shared<Shared>(items.size());
        unsigned workers = static_cast<unsigned>(std::min<size_t>(6, items.size()));
        std::vector<std::thread> pool;
        for (unsigned w = 0; w < workers; ++w) {
            pool.emplace_back([shared, items] {
                for (;;) {
                    size_t idx = shared->next.fetch_add(1);
                    if (idx >= items.size()) break;
                    const auto& song = items[idx];
                    try {
                        std::string error;
                        bool ok = g_app.downloader.DownloadSong(song, [shared, idx](int pct) {
                            shared->itemPct[idx].store(pct);
                            long long sum = 0;
                            for (const auto& v : shared->itemPct) sum += v.load();
                            int overall = static_cast<int>(sum / shared->itemPct.size());
                            int prev = shared->lastOverall.load();
                            while (overall > prev) {
                                if (shared->lastOverall.compare_exchange_weak(prev, overall)) {
                                    if (!g_app.closing.load()) PostMessageW(g_app.hwnd, WM_APP_BATCH_PROGRESS, overall, 0);
                                    break;
                                }
                            }
                        }, error);
                        if (ok) shared->success.fetch_add(1);
                    } catch (...) {}
                    int done = shared->completed.fetch_add(1) + 1;
                    if (!g_app.closing.load()) {
                        std::wstring info = L"后台下载中（已完成 " + std::to_wstring(done) + L"/" + std::to_wstring(items.size()) + L"）";
                        PostMessageW(g_app.hwnd, WM_APP_BATCH_PROGRESS, 0, reinterpret_cast<LPARAM>(new std::wstring(info)));
                    }
                }
            });
        }
        for (auto& t : pool) t.join();

        std::wstring note;
        if (zipAfter) {
            std::vector<std::wstring> files;
            for (const auto& s : items) {
                std::wstring audio = g_app.downloader.FindLocalDownload(s);
                if (audio.empty()) continue;
                files.push_back(audio);
                size_t dot = audio.find_last_of(L'.');
                if (dot != std::wstring::npos) {
                    std::wstring lrc = audio.substr(0, dot) + L".lrc";
                    if (GetFileAttributesW(lrc.c_str()) != INVALID_FILE_ATTRIBUTES) files.push_back(lrc);
                }
            }
            if (!files.empty()) {
                if (!g_app.closing.load()) {
                    PostMessageW(g_app.hwnd, WM_APP_BATCH_PROGRESS, 0,
                                 reinterpret_cast<LPARAM>(new std::wstring(L"正在打包为 ZIP: " + zipName + L".zip")));
                }
                std::string zipError;
                std::wstring zipPath = common::JoinPath(g_app.downloader.OutputDir(), zipName + L".zip");
                if (g_app.downloader.CreateArchive(zipPath, files, zipError)) note = L" · 已打包 " + zipName + L".zip";
                else note = L" · 打包失败: " + common::Utf8ToWide(zipError);
            } else {
                note = L" · 没有可打包的文件";
            }
        }

        auto* res = new BatchResult{shared->success.load(), static_cast<int>(items.size()), note};
        if (!g_app.closing.load()) PostMessageW(g_app.hwnd, WM_APP_BATCH_DONE, 0, reinterpret_cast<LPARAM>(res));
        else delete res;
    }).detach();
}

static void RefreshSongGrid() {
    if (!g_app.grid) return;
    GridMetrics m = CalcGridMetrics(g_app.grid);
    UpdateGridScrollInfo(g_app.grid, m);
    InvalidateRect(g_app.grid, nullptr, FALSE);
}

static void UpdateTabVisibility() {
    bool songTab = g_app.activeTab == 0;
    int sShow = songTab ? SW_SHOW : SW_HIDE;
    int aShow = songTab ? SW_HIDE : SW_SHOW;
    for (int id : {IdSearchLabel, IdSearchEdit, IdSearchBtn, IdResetBtn}) {
        HWND h = GetDlgItem(g_app.hwnd, id);
        if (h) ShowWindow(h, sShow);
    }
    if (g_app.grid) ShowWindow(g_app.grid, sShow);
    if (g_app.albumCountLabel) ShowWindow(g_app.albumCountLabel, aShow);
    if (g_app.albumGrid) ShowWindow(g_app.albumGrid, aShow);
}

static void ShowAlbumTracks(size_t albumIndex) {
    if (albumIndex >= g_app.albums.size()) return;
    const dl::AlbumInfo& a = g_app.albums[albumIndex];
    std::vector<dl::Song> tracks;
    for (const auto& s : g_app.songs) {
        if (s.albumCid == a.cid) {
            dl::Song c = s;
            c.albumName = a.name;
            tracks.push_back(std::move(c));
        }
    }
    SetWindowTextW(g_app.searchEdit, L"");
    g_app.filtered = std::move(tracks);
    g_app.scrollPos = 0;
    g_app.activeTab = 0;
    SendMessageW(g_app.tab, TCM_SETCURSEL, 0, 0);
    UpdateTabVisibility();
    RefreshSongGrid();
    SetStatus(L"专辑「" + common::Utf8ToWide(a.name) + L"」共 " + std::to_wstring(g_app.filtered.size()) + L" 首曲目（点击「重置」返回全部歌曲）");
}

static void ApplySearch() {
    int len = GetWindowTextLengthW(g_app.searchEdit);
    std::wstring kw(len + 1, L'\0');
    int copied = GetWindowTextW(g_app.searchEdit, kw.data(), len + 1);
    kw.resize(copied > 0 ? copied : 0);
    kw = LowerWide(kw);
    g_app.filtered.clear();
    for (const auto& s : g_app.songs) {
        if (kw.empty() || LowerWide(common::Utf8ToWide(s.name)).find(kw) != std::wstring::npos ||
            LowerWide(s.ArtistsText()).find(kw) != std::wstring::npos ||
            LowerWide(common::Utf8ToWide(s.albumName)).find(kw) != std::wstring::npos) {
            dl::Song c = s;
            auto it = g_app.albumNames.find(c.albumCid);
            if (it != g_app.albumNames.end()) c.albumName = common::WideToUtf8(it->second);
            g_app.filtered.push_back(std::move(c));
        }
    }
    g_app.scrollPos = 0;
    RefreshSongGrid();
    SetStatus(kw.empty() ? L"就绪 - 共 " + std::to_wstring(g_app.songs.size()) + L" 首歌曲"
                         : L"搜索完成 - 找到 " + std::to_wstring(g_app.filtered.size()) + L" 首歌曲");
}

static void StartLoadSongs() {
    SetStatus(L"正在加载歌曲列表...");
    std::thread([] {
        try {
            std::string error;
            auto songs = g_app.downloader.GetSongs(error);
            auto* packed = new std::pair<std::vector<dl::Song>, std::string>(std::move(songs), error);
            if (!g_app.closing.load()) PostMessageW(g_app.hwnd, WM_APP_SONGS_LOADED, 0, reinterpret_cast<LPARAM>(packed));
            else delete packed;
        } catch (const std::exception& e) {
            PostStatus(std::wstring(L"加载失败: ") + common::Utf8ToWide(e.what()));
        }
    }).detach();
    std::thread([] {
        std::vector<dl::AlbumInfo> list;
        std::string error;
        try { g_app.downloader.GetAlbums(list, error); } catch (...) {}
        if (!g_app.closing.load()) PostMessageW(g_app.hwnd, WM_APP_ALBUMS_LOADED, 0, reinterpret_cast<LPARAM>(new std::vector<dl::AlbumInfo>(std::move(list))));
    }).detach();
}

// ---- 封面网格窗口过程 ----
static LRESULT CALLBACK GridWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT:
            PaintGrid(hwnd);
            return 0;
        case WM_VSCROLL: {
            int& scrollPos = GridScrollRef(hwnd);
            int pos = scrollPos;
            GridMetrics m = CalcGridMetrics(hwnd);
            switch (LOWORD(wp)) {
                case SB_LINEUP: pos -= 60; break;
                case SB_LINEDOWN: pos += 60; break;
                case SB_PAGEUP: pos -= m.clientH - 40; break;
                case SB_PAGEDOWN: pos += m.clientH - 40; break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION: pos = HIWORD(wp); break;
                case SB_TOP: pos = 0; break;
                case SB_BOTTOM: pos = m.maxScroll; break;
            }
            SetGridScroll(hwnd, pos);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            SetGridScroll(hwnd, GridScrollRef(hwnd) - (delta / WHEEL_DELTA) * 96);
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK: {
            bool dbl = msg == WM_LBUTTONDBLCLK;
            int px = LOWORD(lp), py = HIWORD(lp);
            GridMetrics m = CalcGridMetrics(hwnd);
            int scrollPos = GridScrollRef(hwnd);
            bool isAlbum = IsAlbumGrid(hwnd);
            int total = isAlbum ? static_cast<int>(g_app.albums.size()) : static_cast<int>(g_app.filtered.size());
            for (int i = 0; i < total; ++i) {
                RECT cardRc, coverRc, prevRc, dlRc;
                CardRects(i, -scrollPos, m, cardRc, coverRc, prevRc, dlRc);
                if (py < cardRc.top || py > cardRc.bottom) continue;
                POINT pt{px, py};
                if (!dbl && PtInRect(&dlRc, pt)) {
                    if (isAlbum) {
                        std::vector<dl::Song> tracks;
                        for (const auto& s : g_app.songs) if (s.albumCid == g_app.albums[i].cid) tracks.push_back(s);
                        StartBatchDownload(tracks);
                    } else {
                        StartSingleDownload(g_app.filtered[i]);
                    }
                    return 0;
                }
                if (!dbl && PtInRect(&prevRc, pt)) {
                    if (isAlbum) ShowAlbumTracks(i); else StartPreview(g_app.filtered[i]);
                    return 0;
                }
                if (PtInRect(&cardRc, pt)) {
                    if (dbl) { if (isAlbum) ShowAlbumTracks(i); else StartPreview(g_app.filtered[i]); }
                    return 0;
                }
            }
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---- 主窗口 ----
static void LayoutControls(int w, int h) {
    if (!g_app.tab) return;
    MoveWindow(g_app.tab, 0, 0, w, h, TRUE);
    RECT rc{0, 0, w, h};
    TabCtrl_AdjustRect(g_app.tab, FALSE, &rc);
    int rw = rc.right - rc.left;

    int searchY = rc.top + 10;
    MoveWindow(GetDlgItem(g_app.hwnd, IdSearchLabel), rc.left + 10, searchY + 5, 40, 22, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd, IdSearchBtn), rc.right - 190, searchY, 86, 28, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd, IdResetBtn), rc.right - 96, searchY, 86, 28, TRUE);
    MoveWindow(g_app.searchEdit, rc.left + 54, searchY + 2, rw - 244, 25, TRUE);

    int optY = searchY + 36;
    MoveWindow(GetDlgItem(g_app.hwnd, IdRangeLabel), rc.left + 10, optY + 4, 58, 22, TRUE);
    MoveWindow(g_app.rangeEdit, rc.left + 70, optY + 1, 150, 25, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd, IdThreadLabel), rc.left + 232, optY + 4, 34, 22, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd, IdThreadInfo), rc.left + 268, optY + 4, 178, 22, TRUE);
    MoveWindow(g_app.lyricCheck, rc.left + 452, optY + 3, 116, 22, TRUE);
    MoveWindow(g_app.zipCheck, rc.left + 574, optY + 3, 160, 22, TRUE);

    MoveWindow(g_app.albumCountLabel, rc.left + 12, searchY + 6, rw - 24, 22, TRUE);

    int statusH = 22;
    int statusY = rc.bottom - statusH;
    int trackY = statusY - 32;
    int btnY = trackY - 34;
    int gridY = optY + 30;
    int gridH = std::max(80, btnY - 8 - gridY);

    MoveWindow(g_app.grid, rc.left + 8, gridY, rw - 16, gridH, TRUE);
    MoveWindow(g_app.albumGrid, rc.left + 8, gridY, rw - 16, gridH, TRUE);

    MoveWindow(GetDlgItem(g_app.hwnd, IdDownloadAll), rc.left + 10, btnY, 148, 28, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd, IdStopPreview), rc.left + 166, btnY, 96, 28, TRUE);
    MoveWindow(g_app.progressBar, rc.left + 276, btnY + 5, std::max(80, rw - 290), 18, TRUE);

    MoveWindow(g_app.trackBar, rc.left + 8, trackY, rw - 160, 28, TRUE);
    MoveWindow(g_app.timeLabel, rc.right - 146, trackY + 4, 132, 22, TRUE);
    MoveWindow(g_app.statusBar, rc.left, statusY, rw, statusH, TRUE);
    SendMessageW(g_app.statusBar, WM_SIZE, 0, 0);

    UpdateGridScrollInfo(g_app.grid, CalcGridMetrics(g_app.grid));
    UpdateGridScrollInfo(g_app.albumGrid, CalcGridMetrics(g_app.albumGrid));
}

static void CreateMainControls(HWND hwnd) {
    g_app.hwnd = hwnd;
    g_app.tab = MakeControl(hwnd, WC_TABCONTROLW, L"", 0, IdTabControl);
    TCITEMW ti{};
    ti.mask = TCIF_TEXT;
    ti.pszText = const_cast<LPWSTR>(L"歌曲");
    TabCtrl_InsertItem(g_app.tab, 0, &ti);
    ti.pszText = const_cast<LPWSTR>(L"专辑");
    TabCtrl_InsertItem(g_app.tab, 1, &ti);

    MakeControl(hwnd, L"STATIC", L"搜索", 0, IdSearchLabel);
    g_app.searchEdit = MakeControl(hwnd, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, IdSearchEdit);
    SendMessageW(g_app.searchEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"输入歌曲名或歌手，按回车搜索"));
    MakeControl(hwnd, L"BUTTON", L"搜索", BS_PUSHBUTTON, IdSearchBtn);
    MakeControl(hwnd, L"BUTTON", L"重置", BS_PUSHBUTTON, IdResetBtn);

    MakeControl(hwnd, L"STATIC", L"曲目区间", 0, IdRangeLabel);
    g_app.rangeEdit = MakeControl(hwnd, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, IdRangeEdit);
    SendMessageW(g_app.rangeEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"如 1,3,5-8，留空=全部"));
    MakeControl(hwnd, L"STATIC", L"线程", 0, IdThreadLabel);
    MakeControl(hwnd, L"STATIC", L"", 0, IdThreadInfo);
    g_app.lyricCheck = MakeControl(hwnd, L"BUTTON", L"同时下载歌词", BS_AUTOCHECKBOX | WS_TABSTOP, IdLyricCheck);
    SendMessageW(g_app.lyricCheck, BM_SETCHECK, BST_CHECKED, 0);
    g_app.zipCheck = MakeControl(hwnd, L"BUTTON", L"下载后自动打包 ZIP", BS_AUTOCHECKBOX | WS_TABSTOP, IdZipCheck);
    SendMessageW(g_app.zipCheck, BM_SETCHECK, BST_CHECKED, 0);

    g_app.grid = CreateWindowExW(WS_EX_CLIENTEDGE, kGridClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL,
                                 0, 0, 100, 100, hwnd, reinterpret_cast<HMENU>(1), GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(g_app.grid, GWLP_USERDATA, 0);

    g_app.albumCountLabel = MakeControl(hwnd, L"STATIC", L"正在加载专辑列表...", 0, IdAlbumCountLabel);
    g_app.albumGrid = CreateWindowExW(WS_EX_CLIENTEDGE, kGridClass, L"", WS_CHILD | WS_VSCROLL,
                                      0, 0, 100, 100, hwnd, reinterpret_cast<HMENU>(2), GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(g_app.albumGrid, GWLP_USERDATA, 1);

    MakeControl(hwnd, L"BUTTON", L"下载当前列表全部", BS_PUSHBUTTON, IdDownloadAll);
    MakeControl(hwnd, L"BUTTON", L"停止试听", BS_PUSHBUTTON, IdStopPreview);
    g_app.progressBar = MakeControl(hwnd, PROGRESS_CLASSW, L"", 0, IdProgressBar);
    SendMessageW(g_app.progressBar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    g_app.trackBar = MakeControl(hwnd, TRACKBAR_CLASSW, L"", 0, IdTrackBar);
    SendMessageW(g_app.trackBar, TBM_SETRANGE, TRUE, MAKELONG(0, 1000));
    g_app.timeLabel = MakeControl(hwnd, L"STATIC", L"0:00 / 0:00", SS_CENTER, IdTimeLabel);
    g_app.statusBar = CreateWindowExW(0, STATUSCLASSNAMEW, L"就绪", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(IdStatusBar), nullptr, nullptr);
    SendMessageW(g_app.statusBar, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font), TRUE);
    RECT rc; GetClientRect(hwnd, &rc);
    LayoutControls(rc.right, rc.bottom);
    UpdateTabVisibility();
    ApplyUiDownloadSettings();
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            CreateMainControls(hwnd);
            StartLoadSongs();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 860;
            mmi->ptMinTrackSize.y = 600;
            return 0;
        }
        case WM_SIZE:
            LayoutControls(LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr->hwndFrom == g_app.tab && hdr->code == TCN_SELCHANGE) {
                g_app.activeTab = TabCtrl_GetCurSel(g_app.tab);
                UpdateTabVisibility();
            }
            return 0;
        }
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(lp) == g_app.trackBar) {
                if (LOWORD(wp) != TB_THUMBTRACK) {
                    long long duration = g_app.downloader.Player().GetDurationMs();
                    long long pos = SendMessageW(g_app.trackBar, TBM_GETPOS, 0, 0);
                    if (duration > 0) g_app.downloader.Player().SetTimeMs(pos * duration / 1000);
                }
            }
            return 0;
        case WM_TIMER:
            if (wp == 1 && g_app.previewing) {
                long long pos = g_app.downloader.Player().GetTimeMs();
                long long duration = g_app.downloader.Player().GetDurationMs();
                if (duration > 0) {
                    SendMessageW(g_app.trackBar, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::min<long long>(1000, pos * 1000 / duration)));
                    SetWindowTextW(g_app.timeLabel, (FormatTime(pos) + L" / " + FormatTime(duration)).c_str());
                }
            }
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IdSearchBtn: ApplySearch(); return 0;
                case IdResetBtn: SetWindowTextW(g_app.searchEdit, L""); ApplySearch(); return 0;
                case IdDownloadAll: StartBatchDownload(g_app.filtered); return 0;
                case IdStopPreview: StopPreview(); SetStatus(L"已停止试听"); return 0;
            }
            break;
        case WM_APP_STATUS: {
            std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lp));
            SetStatus(*s);
            return 0;
        }
        case WM_APP_SONGS_LOADED: {
            std::unique_ptr<std::pair<std::vector<dl::Song>, std::string>> res(reinterpret_cast<std::pair<std::vector<dl::Song>, std::string>*>(lp));
            if (!res->first.empty() || res->second.empty()) {
                g_app.songs = std::move(res->first);
                ApplySearch();
            } else {
                SetStatus(L"加载失败，请检查网络连接: " + common::Utf8ToWide(res->second));
            }
            return 0;
        }
        case WM_APP_ALBUMS_LOADED: {
            std::unique_ptr<std::vector<dl::AlbumInfo>> res(reinterpret_cast<std::vector<dl::AlbumInfo>*>(lp));
            g_app.albums = std::move(*res);
            {
                std::lock_guard<std::mutex> lock(g_app.coverMtx);
                for (const auto& a : g_app.albums) {
                    if (!a.coverUrl.empty()) g_app.albumCoverUrls[a.cid] = a.coverUrl;
                    g_app.albumNames[a.cid] = common::Utf8ToWide(a.name);
                }
            }
            for (auto& s : g_app.songs) {
                auto it = g_app.albumNames.find(s.albumCid);
                if (s.albumName.empty() && it != g_app.albumNames.end()) s.albumName = common::WideToUtf8(it->second);
            }
            ApplySearch();
            if (!g_app.albums.empty()) {
                SetWindowTextW(g_app.albumCountLabel, (L"共 " + std::to_wstring(g_app.albums.size()) + L" 张专辑 · 点击「查看曲目」在歌曲页显示该专辑歌曲").c_str());
            } else {
                SetWindowTextW(g_app.albumCountLabel, L"专辑列表加载失败，请检查网络后重试");
            }
            if (g_app.albumGrid) {
                UpdateGridScrollInfo(g_app.albumGrid, CalcGridMetrics(g_app.albumGrid));
                InvalidateRect(g_app.albumGrid, nullptr, FALSE);
            }
            return 0;
        }
        case WM_APP_COVER_READY:
            if (g_app.grid) InvalidateRect(g_app.grid, nullptr, FALSE);
            if (g_app.albumGrid) InvalidateRect(g_app.albumGrid, nullptr, FALSE);
            return 0;
        case WM_APP_PREVIEW_DONE: {
            std::unique_ptr<std::pair<bool, std::wstring>> res(reinterpret_cast<std::pair<bool, std::wstring>*>(lp));
            g_app.previewing = res->first;
            SetStatus(res->second);
            if (!res->first) {
                SendMessageW(g_app.trackBar, TBM_SETPOS, TRUE, 0);
                SetWindowTextW(g_app.timeLabel, L"0:00 / 0:00");
            }
            return 0;
        }
        case WM_APP_BATCH_PROGRESS:
            if (lp != 0) {
                std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lp));
                SetStatus(*s);
            } else {
                int pct = static_cast<int>(wp);
                if (pct >= 0) SendMessageW(g_app.progressBar, PBM_SETPOS, pct, 0);
            }
            return 0;
        case WM_APP_BATCH_DONE: {
            std::unique_ptr<BatchResult> res(reinterpret_cast<BatchResult*>(lp));
            g_app.batchRunning = false;
            SendMessageW(g_app.progressBar, PBM_SETPOS, 100, 0);
            SetStatus(L"下载完成 - 成功 " + std::to_wstring(res->success) + L" 首, 失败 " +
                      std::to_wstring(res->total - res->success) + L" 首" + res->note);
            return 0;
        }
        case WM_CLOSE:
            ++g_app.previewSeq;
            g_app.downloader.StopPreview();
            g_app.closing = true;
            g_app.coverCv.notify_all();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static int RunGui(HINSTANCE inst) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_PROGRESS_CLASS | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);
    g_app.font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

    Gdiplus::GdiplusStartupInput gdipInput;
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = kMainClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW gc{};
    gc.cbSize = sizeof(gc);
    gc.lpfnWndProc = GridWndProc;
    gc.hInstance = inst;
    gc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    gc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    gc.lpszClassName = kGridClass;
    RegisterClassExW(&gc);

    StartCoverWorkers();

    HWND hwnd = CreateWindowExW(0, kMainClass, L"塞壬唱片", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1100, 780, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;
    SetTimer(hwnd, 1, 1000, nullptr);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd == g_app.searchEdit && msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            ApplySearch();
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(gdipToken);
    return static_cast<int>(msg.wParam);
}

static int RunCli(const std::vector<std::wstring>& args) {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        SetConsoleOutputCP(CP_UTF8);
    }
    dl::Downloader d;
    std::string error;
    const std::wstring cmd = args.size() > 1 ? args[1] : L"";
    if (cmd == L"--list") {
        auto songs = d.GetSongs(error);
        printf("找到 %zu 首歌曲:\n", songs.size());
        for (size_t i = 0; i < songs.size(); ++i) {
            std::string line = common::WideToUtf8(songs[i].ArtistsText());
            printf("%zu. %s - %s (CID: %s)\n", i + 1, songs[i].name.c_str(), line.c_str(), songs[i].cid.c_str());
        }
        return 0;
    }
    if (cmd != L"--download-all" && cmd != L"--download" && cmd != L"--album") return -1;

    int threads = common::RecommendedThreadCount();
    bool zipAfter = false;
    std::wstring tracksSpec;
    std::vector<std::wstring> positional;
    for (size_t i = 2; i < args.size(); ++i) {
        const std::wstring& a = args[i];
        if (a == L"--threads" && i + 1 < args.size()) threads = _wtoi(args[++i].c_str());
        else if (a == L"--tracks" && i + 1 < args.size()) tracksSpec = args[++i];
        else if (a == L"--zip") zipAfter = true;
        else positional.push_back(a);
    }
    if (threads < 1) threads = 1;
    if (threads > 16) threads = 16;

    dl::DownloadSettings settings;
    settings.threads = threads;
    settings.resume = true;
    settings.downloadLyrics = true;
    d.SetDownloadSettings(settings);

    auto all = d.GetSongs(error);
    if (all.empty()) {
        printf("获取歌曲列表失败: %s\n", error.c_str());
        return 2;
    }

    std::vector<dl::Song> targets;
    std::wstring archiveName;
    if (cmd == L"--download-all") {
        targets = all;
    } else if (cmd == L"--download") {
        std::set<std::string> cids;
        for (const auto& p : positional) cids.insert(common::WideToUtf8(p));
        for (const auto& s : all) if (cids.count(s.cid)) targets.push_back(s);
    } else {
        if (positional.empty()) {
            printf("请提供专辑名或专辑 cid\n");
            return 1;
        }
        std::vector<dl::AlbumInfo> albums;
        d.GetAlbums(albums, error);
        const std::string queryCid = common::WideToUtf8(positional[0]);
        const std::wstring queryLower = LowerWide(positional[0]);
        const dl::AlbumInfo* matched = nullptr;
        for (const auto& a : albums) {
            if (a.cid == queryCid) { matched = &a; break; }
            if (LowerWide(common::Utf8ToWide(a.name)).find(queryLower) != std::wstring::npos) { matched = &a; break; }
        }
        if (!matched) {
            printf("未找到匹配的专辑\n");
            return 1;
        }
        archiveName = common::Utf8ToWide(matched->name);
        for (const auto& s : all) {
            if (s.albumCid != matched->cid) continue;
            dl::Song c = s;
            c.albumName = matched->name;
            targets.push_back(std::move(c));
        }
    }

    if (!tracksSpec.empty()) {
        bool rangeOk = true;
        auto idx = ParseTrackRange(tracksSpec, targets.size(), rangeOk);
        if (!rangeOk) {
            printf("曲目区间格式不正确，示例：1,3,5-8\n");
            return 1;
        }
        std::vector<dl::Song> picked;
        picked.reserve(idx.size());
        for (size_t i : idx) picked.push_back(targets[i]);
        targets.swap(picked);
    }
    if (targets.empty()) {
        printf("没有匹配到歌曲\n");
        return 1;
    }

    int success = 0;
    std::vector<std::wstring> files;
    for (const auto& s : targets) {
        std::string err;
        if (d.DownloadSong(s, nullptr, err)) {
            ++success;
            std::wstring audio = d.FindLocalDownload(s);
            if (!audio.empty()) {
                files.push_back(audio);
                size_t dot = audio.find_last_of(L'.');
                if (dot != std::wstring::npos) {
                    std::wstring lrc = audio.substr(0, dot) + L".lrc";
                    if (GetFileAttributesW(lrc.c_str()) != INVALID_FILE_ATTRIBUTES) files.push_back(lrc);
                }
            }
        } else {
            printf("失败: %s (%s)\n", s.name.c_str(), err.c_str());
        }
        printf("下载: %s (CID: %s)\n", s.name.c_str(), s.cid.c_str());
    }
    printf("下载完成: 成功 %d 首, 失败 %zu 首\n", success, targets.size() - success);

    if (zipAfter && !files.empty()) {
        std::wstring name = archiveName.empty()
                                ? (L"塞壬唱片-批量下载-" + std::to_wstring(targets.size()) + L"首")
                                : archiveName;
        std::string zipError;
        std::wstring zipPath = common::JoinPath(d.OutputDir(), name + L".zip");
        if (d.CreateArchive(zipPath, files, zipError)) printf("已打包: %s\n", common::WideToUtf8(zipPath).c_str());
        else printf("打包失败: %s\n", zipError.c_str());
    }
    return success == static_cast<int>(targets.size()) ? 0 : 2;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    crashreporter::Install();
    try {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        std::vector<std::wstring> args;
        for (int i = 0; i < argc; ++i) args.emplace_back(argv[i]);
        if (argv) LocalFree(argv);
        if (args.size() > 1) {
            int rc = RunCli(args);
            if (rc != -1) return rc;
        }
        return RunGui(inst);
    } catch (const std::exception& e) {
        crashreporter::FatalReport(common::Utf8ToWide(e.what()));
    } catch (...) {
        crashreporter::FatalReport(L"主程序发生未知 C++ 异常");
    }
}
