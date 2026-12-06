#pragma once

#include "bed_builder.hpp"
#include <filesystem>
#include <string>

/// Packs the generated `data/music/` directory into a FlatOut-compatible `.bfs` archive
/// (`bfs2004a` for FlatOut 1, `bfs2004b` for FlatOut 2, `bfs2007` for Ultimate Carnage).
bool packMusicFolderToBfs(
    GameTarget target,
    const std::filesystem::path& outputRoot,
    const std::filesystem::path& bfsOutPath,
    std::wstring& outErr
);
