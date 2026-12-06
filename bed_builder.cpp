#include "bed_builder.hpp"
#include "audio_convert.hpp"
#include "bfs_packer.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <tuple>

namespace fs = std::filesystem;

std::string wideToUtf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), out.data(), len, nullptr, nullptr);
    return out;
}

std::string wideToWin1251(const std::wstring& ws) {
    if (ws.empty()) return {};
    int len = WideCharToMultiByte(1251, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(1251, 0, ws.c_str(), (int)ws.size(), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), len);
    return out;
}

static std::wstring trimWide(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && iswspace(s[start])) start++;
    size_t end = s.size();
    while (end > start && iswspace(s[end - 1])) end--;
    return s.substr(start, end - start);
}

void parseArtistSong(const std::wstring& stem, std::wstring& outArtist, std::wstring& outSong) {
    size_t pos = stem.find(L" - ");
    if (pos != std::wstring::npos) {
        std::wstring left = trimWide(stem.substr(0, pos));
        std::wstring right = trimWide(stem.substr(pos + 3));
        if (!left.empty() && !right.empty()) {
            outArtist = left;
            outSong = right;
            return;
        }
    }
    outArtist = L"Custom Artist";
    outSong = trimWide(stem);
    if (outSong.empty()) outSong = L"Track";
}

static std::string translitToAscii(const std::wstring& ws) {
    std::string out;
    out.reserve(ws.size());
    for (wchar_t ch : ws) {
        if (ch < 128) {
            out.push_back((char)ch);
            continue;
        }
        switch (ch) {
            case L'А': case L'а': out += "a"; break;
            case L'Б': case L'б': out += "b"; break;
            case L'В': case L'в': out += "v"; break;
            case L'Г': case L'г': out += "g"; break;
            case L'Д': case L'д': out += "d"; break;
            case L'Е': case L'е': case L'Ё': case L'ё': out += "e"; break;
            case L'Ж': case L'ж': out += "zh"; break;
            case L'З': case L'з': out += "z"; break;
            case L'И': case L'и': case L'Й': case L'й': case L'І': case L'і': case L'Ї': case L'ї': out += "i"; break;
            case L'К': case L'к': out += "k"; break;
            case L'Л': case L'л': out += "l"; break;
            case L'М': case L'м': out += "m"; break;
            case L'Н': case L'н': out += "n"; break;
            case L'О': case L'о': out += "o"; break;
            case L'П': case L'п': out += "p"; break;
            case L'Р': case L'р': out += "r"; break;
            case L'С': case L'с': out += "s"; break;
            case L'Т': case L'т': out += "t"; break;
            case L'У': case L'у': out += "u"; break;
            case L'Ф': case L'ф': out += "f"; break;
            case L'Х': case L'х': out += "h"; break;
            case L'Ц': case L'ц': out += "ts"; break;
            case L'Ч': case L'ч': out += "ch"; break;
            case L'Ш': case L'ш': out += "sh"; break;
            case L'Щ': case L'щ': out += "sch"; break;
            case L'Ы': case L'ы': out += "y"; break;
            case L'Э': case L'э': case L'Є': case L'є': out += "e"; break;
            case L'Ю': case L'ю': out += "yu"; break;
            case L'Я': case L'я': out += "ya"; break;
            case L'Ь': case L'ь': case L'Ъ': case L'ъ': break;
            case L'–': case L'—': out.push_back('-'); break;
            case L'’': case L'‘': out.push_back('\''); break;
            default: out.push_back(' '); break;
        }
    }
    return out;
}

std::string safeOggFilename(size_t index, const std::wstring& artist, const std::wstring& song) {
    std::string raw = translitToAscii(artist + L"_" + song);
    std::string slug;
    slug.reserve(44);
    bool lastUnderscore = false;

    for (unsigned char ch : raw) {
        if (std::isalnum(ch)) {
            slug.push_back((char)std::tolower(ch));
            lastUnderscore = false;
        } else if (!lastUnderscore && !slug.empty()) {
            slug.push_back('_');
            lastUnderscore = true;
        }
        if (slug.size() >= 40) break;
    }

    while (!slug.empty() && slug.back() == '_') slug.pop_back();

    char prefix[32];
    snprintf(prefix, sizeof(prefix), "track_%02zu", index + 1);
    if (slug.empty()) {
        return std::string(prefix) + ".ogg";
    }
    return std::string(prefix) + "_" + slug + ".ogg";
}

static std::string escapeBedString(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '\\') out += "\\\\";
        else if (ch == '"') out += "\\\"";
        else out.push_back(ch);
    }
    return out;
}

std::string generateBedPlaylist(const std::vector<std::tuple<std::string, std::string, std::string>>& items) {
    std::ostringstream out;
    out << "Loop = {\n";
    out << "\tCount = " << items.size() << ",\n";
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& [relPath, artist, song] = items[i];
        out << "\t[" << (i + 1) << "] = {\n";
        out << "\t\tFile = \"" << escapeBedString(relPath) << "\",\n";
        out << "\t\tArtist = \"" << escapeBedString(artist) << "\",\n";
        out << "\t\tSong = \"" << escapeBedString(song) << "\",\n";
        out << "\t\tStartPos = 0,\n";
        out << "\t},\n";
    }
    out << "}\n";
    return out.str();
}

bool isSupportedAudioFile(const std::wstring& path) {
    fs::path p(path);
    if (!p.has_extension()) return false;
    std::wstring ext = p.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
    return ext == L".ogg" || ext == L".mp3" || ext == L".wav" || ext == L".flac";
}

static bool writeBedFile(const fs::path& dir, const wchar_t* name,
                         const std::vector<std::tuple<std::string, std::string, std::string>>& entries,
                         std::wstring& outErr) {
    std::string content = generateBedPlaylist(entries);
    fs::path filePath = dir / name;
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        outErr = L"Failed to write playlist file: " + filePath.wstring();
        return false;
    }
    ofs.write(content.data(), (std::streamsize)content.size());
    return ofs.good();
}

BuildResult buildMusicMod(
    GameTarget target,
    const std::vector<TrackEntry>& tracks,
    const std::wstring& outputRoot,
    bool packIntoBfs
) {
    if (tracks.empty()) {
        return {false, L"Please add at least one audio track."};
    }

    std::error_code ec;
    fs::path musicDir = fs::path(outputRoot) / L"data" / L"music";
    fs::create_directories(musicDir, ec);
    if (ec) {
        return {false, L"Failed to create folder: " + musicDir.wstring()};
    }

    // Remove stale playlist_*.bed files from previous builds
    for (const wchar_t* oldBed : {L"playlist_title.bed", L"playlist_ingame.bed", L"playlist_stunt.bed"}) {
        fs::remove(musicDir / oldBed, ec);
    }

    std::vector<std::tuple<std::string, std::string, std::string>> menuEntries;
    std::vector<std::tuple<std::string, std::string, std::string>> ingameEntries;
    std::vector<std::tuple<std::string, std::string, std::string>> stuntEntries;

    size_t copied = 0;
    size_t converted = 0;

    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto& t = tracks[i];
        bool useStunt = supportsStuntPlaylist(target) && t.inStunt;
        if (!t.inMenu && !t.inIngame && !useStunt) {
            continue;
        }

        fs::path src(t.sourcePath);
        if (!fs::is_regular_file(src, ec)) {
            return {false, L"File not found: " + t.sourcePath};
        }

        std::string outName = safeOggFilename(i, t.artist, t.song);
        fs::path dst = musicDir / utf8ToWide(outName);
        std::string relPath = "data/music/" + outName;

        std::wstring ext = src.extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

        if (ext == L".ogg") {
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                return {false, L"Failed to copy file: " + src.filename().wstring()};
            }
            copied++;
        } else if (ext == L".mp3" || ext == L".wav" || ext == L".flac") {
            std::wstring err;
            if (!convertNativeToOgg(src, dst, wideToUtf8(t.artist), wideToUtf8(t.song), err)) {
                return {false, err};
            }
            converted++;
        } else {
            return {false, L"Unsupported audio format: " + ext};
        }

        std::string artistBed = translitToAscii(t.artist);
        std::string songBed = translitToAscii(t.song);

        if (t.inMenu) menuEntries.emplace_back(relPath, artistBed, songBed);
        if (t.inIngame) ingameEntries.emplace_back(relPath, artistBed, songBed);
        if (useStunt) stuntEntries.emplace_back(relPath, artistBed, songBed);
    }

    if (menuEntries.empty() && ingameEntries.empty() && stuntEntries.empty()) {
        return {false, L"Select at least one playlist (Menu / Race / Stunt) for your tracks."};
    }

    std::vector<std::wstring> playlists;
    std::wstring err;
    if (!menuEntries.empty()) {
        if (!writeBedFile(musicDir, L"playlist_title.bed", menuEntries, err)) return {false, err};
        playlists.push_back(L"playlist_title.bed (" + std::to_wstring(menuEntries.size()) + L")");
    }
    if (!ingameEntries.empty()) {
        if (!writeBedFile(musicDir, L"playlist_ingame.bed", ingameEntries, err)) return {false, err};
        playlists.push_back(L"playlist_ingame.bed (" + std::to_wstring(ingameEntries.size()) + L")");
    }
    if (!stuntEntries.empty()) {
        if (!writeBedFile(musicDir, L"playlist_stunt.bed", stuntEntries, err)) return {false, err};
        playlists.push_back(L"playlist_stunt.bed (" + std::to_wstring(stuntEntries.size()) + L")");
    }

    std::wstring bfsNote;
    if (packIntoBfs) {
        fs::path bfsPath = fs::path(outputRoot) / L"patch_music.bfs";
        if (!packMusicFolderToBfs(target, outputRoot, bfsPath, err)) {
            return {false, err};
        }
        bfsNote = L" | Packed: " + bfsPath.filename().wstring();

        fs::path fsPath = fs::path(outputRoot) / L"filesystem";
        bool alreadyListed = false;
        std::string existing;
        if (fs::is_regular_file(fsPath, ec)) {
            std::ifstream fsIn(fsPath, std::ios::binary);
            if (fsIn) {
                existing.assign((std::istreambuf_iterator<char>(fsIn)), std::istreambuf_iterator<char>());
                if (existing.find("patch_music.bfs") != std::string::npos) {
                    alreadyListed = true;
                }
            }
        }
        if (!alreadyListed) {
            std::ofstream fsOut(fsPath, std::ios::binary | std::ios::trunc);
            if (fsOut) {
                if (!existing.empty()) {
                    fsOut.write(existing.data(), (std::streamsize)existing.size());
                    if (existing.back() != '\n') fsOut.write("\r\n", 2);
                    fsOut.write("patch_music.bfs\r\n", 17);
                } else if (target == GameTarget::UltimateCarnage) {
                    const char* foucFs =
                        "data.bfs\r\n"
                        "streamed.bfs\r\n"
                        "zoom_platform.bfs\r\n"
                        "patch_music.bfs\r\n";
                    fsOut.write(foucFs, (std::streamsize)std::strlen(foucFs));
                } else {
                    const char* fo2Fs =
                        "data.bfs\r\n"
                        "zoom_platform.bfs\r\n"
                        "patch_music.bfs\r\n";
                    fsOut.write(fo2Fs, (std::streamsize)std::strlen(fo2Fs));
                }
                bfsNote += L" + filesystem";
            }
        }
    }

    std::wstring joined;
    for (size_t i = 0; i < playlists.size(); ++i) {
        if (i > 0) joined += L", ";
        joined += playlists[i];
    }

    return {
        true,
        L"Done! Copied OGG: " + std::to_wstring(copied) +
        L", Converted: " + std::to_wstring(converted) +
        L" | Playlists: " + joined + bfsNote
    };
}
