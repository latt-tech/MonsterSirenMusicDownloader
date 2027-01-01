#include "metadata.h"
#include "common.h"

#include <cstdint>
#include <vector>

namespace metadata {

static void PutU24Be(std::string& s, uint32_t v) {
    s += static_cast<char>((v >> 16) & 0xFF);
    s += static_cast<char>((v >> 8) & 0xFF);
    s += static_cast<char>(v & 0xFF);
}
static void PutU32Le(std::string& s, uint32_t v) {
    for (int i = 0; i < 4; ++i) s += static_cast<char>((v >> (i * 8)) & 0xFF);
}
static void PutU32Be(std::string& s, uint32_t v) {
    for (int i = 3; i >= 0; --i) s += static_cast<char>((v >> (i * 8)) & 0xFF);
}
static uint32_t GetU24Be(const std::string& s, size_t p) {
    return (static_cast<uint32_t>(static_cast<unsigned char>(s[p])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(s[p + 1])) << 8) |
           static_cast<uint32_t>(static_cast<unsigned char>(s[p + 2]));
}
static uint32_t GetU32Le(const std::string& s, size_t p) {
    return static_cast<uint32_t>(static_cast<unsigned char>(s[p])) |
           (static_cast<uint32_t>(static_cast<unsigned char>(s[p + 1])) << 8) |
           (static_cast<uint32_t>(static_cast<unsigned char>(s[p + 2])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(s[p + 3])) << 24);
}
static void SetU32Le(std::string& s, size_t p, uint32_t v) {
    for (int i = 0; i < 4; ++i) s[p + i] = static_cast<char>((v >> (i * 8)) & 0xFF);
}
static void PutSyncsafe32(std::string& s, uint32_t v) {
    s += static_cast<char>((v >> 21) & 0x7F);
    s += static_cast<char>((v >> 14) & 0x7F);
    s += static_cast<char>((v >> 7) & 0x7F);
    s += static_cast<char>(v & 0x7F);
}
static uint32_t GetSyncsafe32(const char* p) {
    return ((static_cast<uint32_t>(static_cast<unsigned char>(p[0])) & 0x7F) << 21) |
           ((static_cast<uint32_t>(static_cast<unsigned char>(p[1])) & 0x7F) << 14) |
           ((static_cast<uint32_t>(static_cast<unsigned char>(p[2])) & 0x7F) << 7) |
           (static_cast<uint32_t>(static_cast<unsigned char>(p[3])) & 0x7F);
}

static std::string Utf16LeWithBom(const std::wstring& s) {
    std::string out("\xFF\xFE", 2);
    for (wchar_t ch : s) {
        uint16_t v = static_cast<uint16_t>(ch);
        out += static_cast<char>(v & 0xFF);
        out += static_cast<char>((v >> 8) & 0xFF);
    }
    return out;
}

static std::string Id3TextFrame(const char id[4], const std::wstring& value) {
    std::string body;
    body += static_cast<char>(1); // UTF-16 with BOM
    body += Utf16LeWithBom(value);
    std::string frame(id, 4);
    PutU32Be(frame, static_cast<uint32_t>(body.size()));
    frame += "\0\0";
    frame += body;
    return frame;
}

static std::string BuildId3Tag(const std::wstring& title, const std::wstring& artist, const std::wstring& album, const std::string& cover) {
    std::string frames;
    frames += Id3TextFrame("TIT2", title);
    frames += Id3TextFrame("TPE1", artist);
    frames += Id3TextFrame("TALB", album);
    if (!cover.empty()) {
        std::string apic;
        apic += '\0'; // ISO-8859-1 for description
        apic += "image/jpeg";
        apic += '\0';
        apic += static_cast<char>(3); // front cover
        apic += '\0'; // empty description
        apic += cover;
        std::string frame = "APIC";
        PutU32Be(frame, static_cast<uint32_t>(apic.size()));
        frame += "\0\0";
        frame += apic;
        frames += frame;
    }
    std::string tag = "ID3";
    tag += static_cast<char>(3);
    tag += static_cast<char>(0);
    tag += static_cast<char>(0);
    PutSyncsafe32(tag, static_cast<uint32_t>(frames.size()));
    tag += frames;
    return tag;
}

static bool ReplaceViaTemp(const std::wstring& path, const std::string& data, std::string& error) {
    std::wstring tmp = path + L".tagtmp";
    if (!common::WriteFileBytes(tmp, data)) { error = "写入临时标签文件失败"; return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        error = "替换音频文件标签失败: " + std::to_string(GetLastError());
        return false;
    }
    return true;
}

static bool TagMp3(const std::wstring& path, const std::string& file,
                   const std::wstring& title, const std::wstring& artist, const std::wstring& album,
                   const std::string& cover, std::string& error) {
    size_t audioStart = 0;
    if (file.size() >= 10 && file.compare(0, 3, "ID3") == 0) {
        audioStart = 10 + GetSyncsafe32(file.data() + 6);
        if (static_cast<unsigned char>(file[5]) & 0x10) audioStart += 10;
        if (audioStart > file.size()) audioStart = 0;
    }
    std::string out = BuildId3Tag(title, artist, album, cover);
    out.append(file, audioStart, std::string::npos);
    return ReplaceViaTemp(path, out, error);
}

static bool TagWav(const std::wstring& path, std::string file,
                   const std::wstring& title, const std::wstring& artist, const std::wstring& album,
                   const std::string& cover, std::string& error) {
    if (file.size() < 12 || file.compare(0, 4, "RIFF") != 0 || file.compare(8, 4, "WAVE") != 0) {
        error = "不是有效的 WAV 文件";
        return false;
    }
    std::string chunks;
    size_t pos = 12;
    while (pos + 8 <= file.size()) {
        uint32_t sz = GetU32Le(file, pos + 4);
        size_t total = 8ULL + sz + (sz & 1ULL);
        if (pos + total > file.size()) { chunks.append(file, pos, std::string::npos); pos = file.size(); break; }
        std::string id = file.substr(pos, 4);
        if (id != "id3 " && id != "ID3 ") chunks.append(file, pos, total);
        pos += total;
    }
    std::string id3 = BuildId3Tag(title, artist, album, cover);
    PutU32Le(chunks, 0); // placeholder overwritten below
    chunks.resize(chunks.size() - 4);
    chunks += "id3 ";
    PutU32Le(chunks, static_cast<uint32_t>(id3.size()));
    chunks += id3;
    if (id3.size() & 1) chunks += '\0';

    std::string out = file.substr(0, 12) + chunks;
    SetU32Le(out, 4, static_cast<uint32_t>(out.size() - 8));
    return ReplaceViaTemp(path, out, error);
}

static std::string VorbisCommentBlock(const std::wstring& title, const std::wstring& artist, const std::wstring& album) {
    std::string vendor = "monster-siren-downloader";
    std::vector<std::string> comments = {
        "TITLE=" + common::WideToUtf8(title),
        "ARTIST=" + common::WideToUtf8(artist),
        "ALBUM=" + common::WideToUtf8(album)
    };
    std::string block;
    PutU32Le(block, static_cast<uint32_t>(vendor.size()));
    block += vendor;
    PutU32Le(block, static_cast<uint32_t>(comments.size()));
    for (const auto& c : comments) {
        PutU32Le(block, static_cast<uint32_t>(c.size()));
        block += c;
    }
    return block;
}

static std::string PictureBlock(const std::string& cover) {
    std::string mime = "image/jpeg", desc = "Front Cover";
    std::string b;
    PutU32Be(b, 3);
    PutU32Be(b, static_cast<uint32_t>(mime.size())); b += mime;
    PutU32Be(b, static_cast<uint32_t>(desc.size())); b += desc;
    PutU32Be(b, 0); // width 自动
    PutU32Be(b, 0); // height 自动
    PutU32Be(b, 24);
    PutU32Be(b, 0);
    PutU32Be(b, static_cast<uint32_t>(cover.size()));
    b += cover;
    return b;
}

static bool TagFlac(const std::wstring& path, const std::string& file,
                    const std::wstring& title, const std::wstring& artist, const std::wstring& album,
                    const std::string& cover, std::string& error) {
    if (file.size() < 4 || file.compare(0, 4, "fLaC") != 0) {
        error = "不是有效的 FLAC 文件";
        return false;
    }
    struct Block { unsigned char type; std::string data; };
    std::vector<Block> kept;
    size_t pos = 4;
    bool foundLast = false;
    while (pos + 4 <= file.size() && !foundLast) {
        unsigned char hdr = static_cast<unsigned char>(file[pos]);
        foundLast = (hdr & 0x80) != 0;
        unsigned char type = hdr & 0x7F;
        uint32_t len = GetU24Be(file, pos + 1);
        pos += 4;
        if (pos + len > file.size()) { error = "FLAC 元数据块不完整"; return false; }
        if (type != 1 && type != 4 && type != 6) kept.push_back({type, file.substr(pos, len)});
        pos += len;
    }
    if (pos > file.size()) { error = "FLAC 数据偏移无效"; return false; }
    kept.push_back({4, VorbisCommentBlock(title, artist, album)});
    if (!cover.empty()) kept.push_back({6, PictureBlock(cover)});
    kept.push_back({1, std::string(4096, '\0')});

    std::string out = "fLaC";
    for (size_t i = 0; i < kept.size(); ++i) {
        bool last = (i + 1 == kept.size());
        out += static_cast<char>((last ? 0x80 : 0) | kept[i].type);
        PutU24Be(out, static_cast<uint32_t>(kept[i].data.size()));
        out += kept[i].data;
    }
    out.append(file, pos, std::string::npos);
    return ReplaceViaTemp(path, out, error);
}

bool WriteMetadata(const std::wstring& path, const std::string& ext,
                   const std::wstring& title, const std::wstring& artist, const std::wstring& album,
                   const std::string& coverJpeg, std::string& error) {
    std::string file;
    if (!common::ReadFileBytes(path, file)) { error = "读取音频文件失败"; return false; }
    if (ext == ".mp3") return TagMp3(path, file, title, artist, album, coverJpeg, error);
    if (ext == ".wav") return TagWav(path, std::move(file), title, artist, album, coverJpeg, error);
    if (ext == ".flac") return TagFlac(path, file, title, artist, album, coverJpeg, error);
    return true; // 其他格式不强行写入
}

} // namespace metadata
