#pragma once
#include <string>

namespace metadata {

// 支持 .mp3 (ID3v2.3)、.flac (Vorbis Comment + Picture)、.wav (RIFF id3 chunk)
bool WriteMetadata(const std::wstring& path, const std::string& ext,
                   const std::wstring& title, const std::wstring& artist, const std::wstring& album,
                   const std::string& coverJpeg, std::string& error);

} // namespace metadata
