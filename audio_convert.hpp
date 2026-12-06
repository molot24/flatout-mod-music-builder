#pragma once

#include <filesystem>
#include <string>

/// Converts `.mp3`, `.wav`, or `.flac` directly into Ogg Vorbis `.ogg` (44.1 kHz)
/// using embedded `dr_libs` decoders and `libogg` + `libvorbis` encoders.
bool convertNativeToOgg(
    const std::filesystem::path& src,
    const std::filesystem::path& dst,
    const std::string& artist,
    const std::string& song,
    std::wstring& outErr
);
