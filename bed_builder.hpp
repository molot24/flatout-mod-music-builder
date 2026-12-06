#pragma once

#include <string>
#include <vector>

enum class GameTarget {
    FlatOut2 = 0,
    UltimateCarnage = 1
};

inline bool supportsStuntPlaylist(GameTarget target) {
    (void)target;
    return true;
}

struct TrackEntry {
    std::wstring sourcePath;
    std::wstring artist;
    std::wstring song;
    bool inMenu = false;
    bool inIngame = true;
    bool inStunt = false;
};

struct BuildResult {
    bool ok = false;
    std::wstring message;
};

void parseArtistSong(const std::wstring& stem, std::wstring& outArtist, std::wstring& outSong);
std::string safeOggFilename(size_t index, const std::wstring& artist, const std::wstring& song);
std::string generateBedPlaylist(const std::vector<std::tuple<std::string, std::string, std::string>>& items);
bool isSupportedAudioFile(const std::wstring& path);
std::string wideToUtf8(const std::wstring& ws);
std::string wideToWin1251(const std::wstring& ws);
std::wstring utf8ToWide(const std::string& s);

BuildResult buildMusicMod(
    GameTarget target,
    const std::vector<TrackEntry>& tracks,
    const std::wstring& outputRoot,
    bool packIntoBfs
);
