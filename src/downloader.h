#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace dl {

struct Song {
    std::string cid;
    std::string name;
    std::string albumCid;
    std::string albumName;
    std::vector<std::string> artists;

    std::wstring ArtistsText() const;
};

struct AlbumInfo {
    std::string cid;
    std::string name;
    std::string coverUrl;
    std::vector<std::string> artistes;

    std::wstring ArtistsText() const;
};

class VlcPlayer {
public:
    VlcPlayer();
    ~VlcPlayer();
    bool PlayFile(const std::wstring& path, std::string& error);
    void Stop();
    long long GetTimeMs();
    long long GetDurationMs();
    void SetTimeMs(long long ms);
    void CleanupFiles();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct DownloadSettings {
    int threads = 4;          // 多线程分片下载线程数
    bool resume = true;       // 断点续传
    bool downloadLyrics = true;  // 同时下载歌词
};

class Downloader {
public:
    Downloader();
    std::vector<Song> GetSongs(std::string& error);
    bool GetSongDetail(const std::string& cid, std::string& sourceUrl, std::string& coverUrl, std::string& error);
    bool GetSongDetailEx(const std::string& cid, std::string& sourceUrl, std::string& coverUrl,
                         std::string& lyricUrl, std::string& error);
    bool DownloadSong(const Song& song, std::function<void(int)> progress, std::string& error);
    bool PreviewSong(const Song& song, std::string& error);
    bool EnsurePreviewFile(const Song& song, std::wstring& outPath, bool& fromDownload, bool& fromCache, std::string& error);
    std::wstring FindLocalDownload(const Song& song);
    bool GetAlbums(std::vector<AlbumInfo>& out, std::string& error);
    bool GetAlbumCovers(std::map<std::string, std::string>& albumCidToUrl, std::string& error);
    void SetAlbumCovers(const std::map<std::string, std::string>& albumCidToUrl);
    static std::wstring CoverCacheDir();
    static std::wstring Find7zaPath();
    bool CreateArchive(const std::wstring& zipPath, const std::vector<std::wstring>& files, std::string& error);
    void SetDownloadSettings(const DownloadSettings& settings);
    DownloadSettings GetDownloadSettings() const;
    void StopPreview();
    void CleanTempFiles();

    VlcPlayer& Player() { return player_; }
    bool IsDownloading() const { return isDownloading_; }
    std::wstring OutputDir() const;

private:
    void RememberDownload(const std::string& cid, const std::wstring& path);
    VlcPlayer player_;
    mutable std::mutex cacheMutex_;
    std::map<std::string, std::wstring> localFiles_;
    std::map<std::string, std::string> albumCovers_;
    std::atomic<bool> isDownloading_{false};
    DownloadSettings settings_;
};

} // namespace dl
