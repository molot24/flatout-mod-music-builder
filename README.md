# FlatOut Music Mod Builder

A lightweight, standalone Windows C++20 utility (~1.2 MB) for creating custom soundtrack mods for **FlatOut 2** and **FlatOut: Ultimate Carnage**.

No `ffmpeg.exe` or external DLLs required — audio decoding and Ogg Vorbis encoding are built directly into the executable.

---

<img width="906" height="593" alt="image" src="https://github.com/user-attachments/assets/f98fdbd0-8690-475b-a424-360a8fcab9f7" />


---

## Features

- **Standalone Audio Conversion**: Converts `.mp3`, `.wav`, and `.flac` directly to **Ogg Vorbis (`.ogg`, 44.1 kHz, VBR q5)** using embedded `dr_libs` + `libogg` / `libvorbis`. Existing `.ogg` files are copied without re-encoding.
- **Automatic Metadata Parsing**: Automatically parses `Artist - Song` from filenames and transliterates Cyrillic characters to Latin so track popups display cleanly in-game.
- **Playlist Generation (`.bed`)**: Generates `playlist_title.bed` (Menu), `playlist_ingame.bed` (Race/Derby), and `playlist_stunt.bed` (Stunts).
- **Built-in `.bfs` Packer**: Optionally packs `data/music/*` into a game-ready `patch_music.bfs` archive (`bfs2004b` for FlatOut 2, `bfs2007` for Ultimate Carnage) and generates/updates the `filesystem` file.
- **Modern Dark UI**: HiDPI-aware Win32/GDI+ interface with drag-and-drop support, track reordering, and startup cleanup prompt.

---

## How to Use

1. Launch **`flatout_music_builder_cpp.exe`**.
2. Select your target game: **FlatOut 2 (2006)** or **FlatOut: Ultimate Carnage**.
3. Choose an **Output Folder** (defaults to `./mod_output`).
4. Drag & drop `.ogg`, `.mp3`, `.wav`, or `.flac` files into the window (or click **Add Tracks**).
5. Edit **Artist**, **Song**, and playlist checkboxes (**Menu**, **Race**, **Stunt**) for each track as needed.
   - *Tip for FlatOut 2:* Keep playlists at **32 tracks or fewer** to avoid engine stream limits.
6. Keep **Pack into .bfs** checked (recommended) and click **Build Music Mod**.

---

## Installing the Mod in Your Game

1. Copy **`patch_music.bfs`** from the output folder into your game's root directory (next to `FlatOut2.exe` or `Fouc.exe`).
2. Open the **`filesystem`** file (no extension) in the game's root directory with Notepad and add `patch_music.bfs` as the last line (or use the generated `filesystem` file if your game matches it).
   - **FlatOut 2** example:
     ```text
     data.bfs
     zoom_platform.bfs
     patch_music.bfs
     ```
   - **FlatOut: Ultimate Carnage** example:
     ```text
     data.bfs
     streamed.bfs
     zoom_platform.bfs
     patch_music.bfs
     ```
3. Launch the game — your custom soundtrack will override the stock playlists. To restore the original music, simply remove `patch_music.bfs` from `filesystem`.

---

## Building from Source (Windows / MSVC)

1. Install **Visual Studio** with the **Desktop development with C++** workload (MSVC x64 + Windows SDK).
2. Run `build.bat` inside the project folder.
3. The compiled executable `flatout_music_builder_cpp.exe` will be created in the same directory.

---

## Third-Party Libraries

- [dr_libs](https://github.com/mackron/dr_libs) (`dr_mp3.h`, `dr_wav.h`, `dr_flac.h`) — Public Domain / MIT-0
- [libogg](https://github.com/xiph/ogg) & [libvorbis](https://github.com/xiph/vorbis) — BSD-3-Clause
- BFS1 archive layout & Huffman filename table based on [bfs2pack](https://github.com/synopia/bfs2pack) and [bfstool](https://github.com/xNyaDev/bfstool)
