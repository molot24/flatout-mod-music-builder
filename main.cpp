#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <gdiplus.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "bed_builder.hpp"
#include "donate_dialog.hpp"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;
using namespace Gdiplus;

// Custom messages
constexpr UINT WM_BUILD_DONE = WM_APP + 101;
constexpr UINT WM_CHECK_EXISTING_MOD = WM_APP + 102;

// Control IDs
enum ControlId {
    ID_BTN_GAME_FO2 = 1001,
    ID_BTN_GAME_FOUC,
    ID_CHK_PACK_BFS,
    ID_EDIT_OUTPUT,
    ID_BTN_BROWSE_OUT,
    ID_BTN_ADD_TRACKS,
    ID_BTN_ALL_RACE,
    ID_BTN_ALL_MENU,
    ID_BTN_ALL_STUNT,
    ID_BTN_CLEAR,
    ID_LIST_TRACKS,
    ID_EDIT_ARTIST,
    ID_EDIT_SONG,
    ID_CHK_MENU,
    ID_CHK_RACE,
    ID_CHK_STUNT,
    ID_BTN_MOVE_UP,
    ID_BTN_MOVE_DOWN,
    ID_BTN_REMOVE,
    ID_BTN_BUILD,
    ID_BTN_DONATE,
};

// Modern Dark Palette
namespace Theme {
    constexpr COLORREF BgMain      = RGB(13, 17, 23);     // #0D1117
    constexpr COLORREF BgCard      = RGB(22, 27, 34);     // #161B22
    constexpr COLORREF BgInput     = RGB(17, 22, 29);     // #11161D
    constexpr COLORREF BgRowAlt    = RGB(26, 32, 41);     // #1A2029
    constexpr COLORREF BgRowSel    = RGB(45, 32, 24);     // Warm dark orange tint
    constexpr COLORREF Border      = RGB(42, 49, 60);     // #2A313C
    constexpr COLORREF TextMain    = RGB(240, 246, 252);  // #F0F6FC
    constexpr COLORREF TextMuted   = RGB(139, 148, 158);  // #8B949E
    constexpr COLORREF Accent      = RGB(249, 115, 22);   // #F97316 (FlatOut Orange)
    constexpr COLORREF AccentHover = RGB(251, 146, 60);   // #FB923C
    constexpr COLORREF BtnBg       = RGB(33, 38, 45);     // #21262D
    constexpr COLORREF BtnHover    = RGB(48, 54, 61);     // #30363D
    constexpr COLORREF OkGreen     = RGB(74, 222, 128);   // #4ADE80
    constexpr COLORREF ErrRed      = RGB(248, 113, 113);  // #F87171
}

enum class BtnStyle { Secondary, Pill, Primary, Danger };

struct ButtonMeta {
    BtnStyle style = BtnStyle::Secondary;
    bool active = false;
    bool hovered = false;
};

struct AppState {
    HWND hwnd = nullptr;
    UINT dpi = 96;

    HFONT fontTitle = nullptr;
    HFONT fontBold = nullptr;
    HFONT fontUi = nullptr;
    HFONT fontSmall = nullptr;

    HBRUSH brBgMain = nullptr;
    HBRUSH brBgCard = nullptr;
    HBRUSH brBgInput = nullptr;

    // Controls
    HWND btnFo2 = nullptr, btnFouc = nullptr, chkPackBfs = nullptr;
    HWND editOut = nullptr, btnBrowseOut = nullptr;
    HWND btnAdd = nullptr, btnAllRace = nullptr, btnAllMenu = nullptr, btnAllStunt = nullptr, btnClear = nullptr;
    HWND listTracks = nullptr;
    HWND editArtist = nullptr, editSong = nullptr;
    HWND chkMenu = nullptr, chkRace = nullptr, chkStunt = nullptr;
    HWND btnUp = nullptr, btnDown = nullptr, btnRemove = nullptr;
    HWND btnBuild = nullptr, btnDonate = nullptr;

    // Data
    GameTarget target = GameTarget::FlatOut2;
    std::vector<TrackEntry> tracks;
    int selectedIdx = -1;
    bool syncingSelection = false;
    bool building = false;
    bool statusError = false;
    std::wstring statusText;
};

static AppState g_app;

int sc(int px) {
    return MulDiv(px, (int)g_app.dpi, 96);
}

static Color toGdip(COLORREF c, BYTE a = 255) {
    return Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

static void addRoundedRect(GraphicsPath& path, RectF r, float radius) {
    float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void drawRoundedCard(Graphics& g, int x, int y, int w, int h, COLORREF fill, COLORREF border, float radius = 8.0f) {
    GraphicsPath path;
    addRoundedRect(path, RectF((REAL)x, (REAL)y, (REAL)w, (REAL)h), radius);
    SolidBrush brush(toGdip(fill));
    Pen pen(toGdip(border), 1.0f);
    g.FillPath(&brush, &path);
    g.DrawPath(&pen, &path);
}

// Subclass for hover tracking & clean background suppression on owner-drawn buttons
LRESULT CALLBACK BtnHoverProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uid, DWORD_PTR data) {
    auto* meta = reinterpret_cast<ButtonMeta*>(data);
    if (msg == WM_ERASEBKGND) {
        return 1;
    } else if (msg == WM_MOUSEMOVE && meta && !meta->hovered) {
        meta->hovered = true;
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_MOUSELEAVE && meta) {
        meta->hovered = false;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        delete meta;
        RemoveWindowSubclass(hwnd, BtnHoverProc, uid);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static HWND makeButton(HWND parent, int id, const wchar_t* text, BtnStyle style) {
    HWND h = CreateWindowExW(0, L"BUTTON", text,
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
        0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    auto* meta = new ButtonMeta{style, false, false};
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)meta);
    SetWindowSubclass(h, BtnHoverProc, 1, (DWORD_PTR)meta);
    return h;
}

static ButtonMeta* getBtnMeta(HWND h) {
    return reinterpret_cast<ButtonMeta*>(GetWindowLongPtrW(h, GWLP_USERDATA));
}

static void setWindowTextStr(HWND h, const std::wstring& s) {
    SetWindowTextW(h, s.c_str());
}

static std::wstring getWindowTextStr(HWND h) {
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring s(len + 1, L'\0');
    GetWindowTextW(h, s.data(), len + 1);
    s.resize(len);
    return s;
}

// Modern Windows IFileOpenDialog helpers
static std::wstring pickFolderDialog(HWND owner) {
    std::wstring result;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(L"Select Output Folder (or Game Directory)");
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    result = path;
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    return result;
}

static std::vector<std::wstring> pickAudioFilesDialog(HWND owner) {
    std::vector<std::wstring> results;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
        COMDLG_FILTERSPEC spec[] = {
            {L"Audio Files (*.ogg;*.mp3;*.wav;*.flac)", L"*.ogg;*.mp3;*.wav;*.flac"},
            {L"All Files (*.*)", L"*.*"}
        };
        dlg->SetFileTypes(2, spec);
        dlg->SetTitle(L"Add Music Tracks");
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItemArray* arr = nullptr;
            if (SUCCEEDED(dlg->GetResults(&arr))) {
                DWORD count = 0;
                arr->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* item = nullptr;
                    if (SUCCEEDED(arr->GetItemAt(i, &item))) {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                            results.emplace_back(path);
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                arr->Release();
            }
        }
        dlg->Release();
    }
    return results;
}

static void updateBuildButtonState() {
    if (g_app.btnBuild) {
        EnableWindow(g_app.btnBuild, !g_app.building && !g_app.tracks.empty());
        InvalidateRect(g_app.btnBuild, nullptr, FALSE);
    }
}

static void refreshListView() {
    ListView_DeleteAllItems(g_app.listTracks);
    bool showStunt = supportsStuntPlaylist(g_app.target);

    for (size_t i = 0; i < g_app.tracks.size(); ++i) {
        const auto& t = g_app.tracks[i];
        std::wstring numStr = std::to_wstring(i + 1);
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT;
        lvi.iItem = (int)i;
        lvi.pszText = numStr.data();
        ListView_InsertItem(g_app.listTracks, &lvi);

        std::wstring artist = t.artist;
        std::wstring song = t.song;
        std::wstring menu = t.inMenu ? L"✓" : L"—";
        std::wstring race = t.inIngame ? L"✓" : L"—";
        std::wstring stunt = showStunt ? (t.inStunt ? L"✓" : L"—") : L"N/A";
        std::wstring fname = fs::path(t.sourcePath).filename().wstring();

        ListView_SetItemText(g_app.listTracks, (int)i, 1, artist.data());
        ListView_SetItemText(g_app.listTracks, (int)i, 2, song.data());
        ListView_SetItemText(g_app.listTracks, (int)i, 3, menu.data());
        ListView_SetItemText(g_app.listTracks, (int)i, 4, race.data());
        ListView_SetItemText(g_app.listTracks, (int)i, 5, stunt.data());
        ListView_SetItemText(g_app.listTracks, (int)i, 6, fname.data());
    }

    if (g_app.selectedIdx >= 0 && g_app.selectedIdx < (int)g_app.tracks.size()) {
        ListView_SetItemState(g_app.listTracks, g_app.selectedIdx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    } else {
        g_app.selectedIdx = -1;
    }
    updateBuildButtonState();
}

static void syncInspectorFromSelection() {
    g_app.syncingSelection = true;
    bool valid = g_app.selectedIdx >= 0 && g_app.selectedIdx < (int)g_app.tracks.size();
    EnableWindow(g_app.editArtist, valid);
    EnableWindow(g_app.editSong, valid);
    EnableWindow(g_app.chkMenu, valid);
    EnableWindow(g_app.chkRace, valid);
    EnableWindow(g_app.chkStunt, valid && supportsStuntPlaylist(g_app.target));
    EnableWindow(g_app.btnUp, valid && g_app.selectedIdx > 0);
    EnableWindow(g_app.btnDown, valid && g_app.selectedIdx + 1 < (int)g_app.tracks.size());
    EnableWindow(g_app.btnRemove, valid);

    if (valid) {
        const auto& t = g_app.tracks[(size_t)g_app.selectedIdx];
        setWindowTextStr(g_app.editArtist, t.artist);
        setWindowTextStr(g_app.editSong, t.song);
        SendMessageW(g_app.chkMenu, BM_SETCHECK, t.inMenu ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_app.chkRace, BM_SETCHECK, t.inIngame ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_app.chkStunt, BM_SETCHECK, t.inStunt ? BST_CHECKED : BST_UNCHECKED, 0);
    } else {
        setWindowTextStr(g_app.editArtist, L"");
        setWindowTextStr(g_app.editSong, L"");
        SendMessageW(g_app.chkMenu, BM_SETCHECK, BST_UNCHECKED, 0);
        SendMessageW(g_app.chkRace, BM_SETCHECK, BST_UNCHECKED, 0);
        SendMessageW(g_app.chkStunt, BM_SETCHECK, BST_UNCHECKED, 0);
    }
    g_app.syncingSelection = false;

    InvalidateRect(g_app.btnUp, nullptr, FALSE);
    InvalidateRect(g_app.btnDown, nullptr, FALSE);
    InvalidateRect(g_app.btnRemove, nullptr, FALSE);
}

static void updateGamePills() {
    if (auto* m = getBtnMeta(g_app.btnFo2)) m->active = (g_app.target == GameTarget::FlatOut2);
    if (auto* m = getBtnMeta(g_app.btnFouc)) m->active = (g_app.target == GameTarget::UltimateCarnage);

    EnableWindow(g_app.btnAllStunt, supportsStuntPlaylist(g_app.target));
    InvalidateRect(g_app.btnFo2, nullptr, FALSE);
    InvalidateRect(g_app.btnFouc, nullptr, FALSE);
    InvalidateRect(g_app.btnAllStunt, nullptr, FALSE);
    refreshListView();
    syncInspectorFromSelection();
}

static void addTracksFromPaths(const std::vector<std::wstring>& paths) {
    size_t added = 0;
    for (const auto& p : paths) {
        if (fs::is_regular_file(p) && isSupportedAudioFile(p)) {
            TrackEntry entry;
            entry.sourcePath = p;
            parseArtistSong(fs::path(p).stem().wstring(), entry.artist, entry.song);
            g_app.tracks.push_back(std::move(entry));
            added++;
        }
    }
    if (added > 0) {
        if (g_app.selectedIdx < 0 && !g_app.tracks.empty()) {
            g_app.selectedIdx = 0;
        }
        g_app.statusError = false;
        g_app.statusText = L"Added " + std::to_wstring(added) + L" track(s) • Total in list: " + std::to_wstring(g_app.tracks.size());
        refreshListView();
        syncInspectorFromSelection();
        InvalidateRect(g_app.hwnd, nullptr, FALSE);
    }
}

static void layoutControls(int clientW, int clientH) {
    int pad = sc(18);
    int cardW = clientW - pad * 2;
    int innerX = pad + sc(14);
    int innerW = cardW - sc(28);

    // Header Donate button (top-right)
    MoveWindow(g_app.btnDonate, clientW - pad - sc(102), sc(14), sc(102), sc(28), TRUE);

    // Card 1 (Game + Pack BFS + Output Folder): y = 66, h = 84
    int c1y = sc(66);
    int pillH = sc(28);
    MoveWindow(g_app.btnFo2, innerX + sc(54), c1y + sc(12), sc(146), pillH, TRUE);
    MoveWindow(g_app.btnFouc, innerX + sc(206), c1y + sc(12), sc(198), pillH, TRUE);
    MoveWindow(g_app.chkPackBfs, clientW - pad - sc(148), c1y + sc(15), sc(136), sc(22), TRUE);

    int btnBrowseW = sc(102);
    int lblW = sc(106);
    int editW = innerW - lblW - btnBrowseW - sc(14);
    MoveWindow(g_app.editOut, innerX + lblW, c1y + sc(48), editW, sc(24), TRUE);
    MoveWindow(g_app.btnBrowseOut, innerX + lblW + editW + sc(8), c1y + sc(47), btnBrowseW, sc(26), TRUE);

    // Toolbar row: y = 160, h = 30
    int tbY = sc(160);
    int x = pad;
    MoveWindow(g_app.btnAdd, x, tbY, sc(134), sc(30), TRUE); x += sc(142);
    MoveWindow(g_app.btnAllRace, x, tbY, sc(114), sc(30), TRUE); x += sc(122);
    MoveWindow(g_app.btnAllMenu, x, tbY, sc(118), sc(30), TRUE); x += sc(126);
    MoveWindow(g_app.btnAllStunt, x, tbY, sc(118), sc(30), TRUE);
    MoveWindow(g_app.btnClear, clientW - pad - sc(98), tbY, sc(98), sc(30), TRUE);

    // Bottom Inspector Card + Footer
    int footerH = sc(54);
    int inspH = sc(96);
    int inspY = clientH - footerH - inspH - sc(10);
    int listY = sc(200);
    int listH = std::max(sc(120), inspY - listY - sc(10));

    MoveWindow(g_app.listTracks, pad, listY, cardW, listH, TRUE);

    // Resize ListView columns proportionally
    int fixedW = sc(38 + 56 + 56 + 56 + 170);
    int flexW = std::max(sc(200), cardW - fixedW - sc(24));
    ListView_SetColumnWidth(g_app.listTracks, 0, sc(38));
    ListView_SetColumnWidth(g_app.listTracks, 1, flexW * 45 / 100);
    ListView_SetColumnWidth(g_app.listTracks, 2, flexW * 55 / 100);
    ListView_SetColumnWidth(g_app.listTracks, 3, sc(56));
    ListView_SetColumnWidth(g_app.listTracks, 4, sc(56));
    ListView_SetColumnWidth(g_app.listTracks, 5, sc(56));
    ListView_SetColumnWidth(g_app.listTracks, 6, sc(170));

    // Inspector contents
    int iy1 = inspY + sc(32);
    int iy2 = inspY + sc(62);
    int fW = std::max(sc(160), (innerW - sc(300)) / 2);
    MoveWindow(g_app.editArtist, innerX + sc(76), iy1, fW, sc(24), TRUE);
    MoveWindow(g_app.editSong, innerX + sc(150) + fW, iy1, fW, sc(24), TRUE);

    MoveWindow(g_app.chkMenu, innerX + sc(76), iy2, sc(74), sc(22), TRUE);
    MoveWindow(g_app.chkRace, innerX + sc(156), iy2, sc(74), sc(22), TRUE);
    MoveWindow(g_app.chkStunt, innerX + sc(236), iy2, sc(78), sc(22), TRUE);

    int rx = clientW - pad - sc(14);
    MoveWindow(g_app.btnRemove, rx - sc(92), iy2 - sc(2), sc(92), sc(26), TRUE);
    MoveWindow(g_app.btnDown, rx - sc(132), iy2 - sc(2), sc(34), sc(26), TRUE);
    MoveWindow(g_app.btnUp, rx - sc(172), iy2 - sc(2), sc(34), sc(26), TRUE);

    // Footer build button
    int footY = clientH - footerH + sc(4);
    MoveWindow(g_app.btnBuild, pad, footY, sc(240), sc(38), TRUE);
}

static void recreateFonts() {
    if (g_app.fontTitle) DeleteObject(g_app.fontTitle);
    if (g_app.fontBold) DeleteObject(g_app.fontBold);
    if (g_app.fontUi) DeleteObject(g_app.fontUi);
    if (g_app.fontSmall) DeleteObject(g_app.fontSmall);

    g_app.fontTitle = CreateFontW(-sc(20), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_app.fontBold  = CreateFontW(-sc(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_app.fontUi    = CreateFontW(-sc(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_app.fontSmall = CreateFontW(-sc(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    HWND controls[] = {
        g_app.btnFo2, g_app.btnFouc, g_app.chkPackBfs,
        g_app.editOut, g_app.btnBrowseOut,
        g_app.btnAdd, g_app.btnAllRace, g_app.btnAllMenu, g_app.btnAllStunt, g_app.btnClear,
        g_app.listTracks, g_app.editArtist, g_app.editSong,
        g_app.chkMenu, g_app.chkRace, g_app.chkStunt,
        g_app.btnUp, g_app.btnDown, g_app.btnRemove, g_app.btnBuild, g_app.btnDonate
    };
    for (HWND c : controls) {
        if (c) SendMessageW(c, WM_SETFONT, (WPARAM)g_app.fontUi, TRUE);
    }
    if (g_app.btnBuild) SendMessageW(g_app.btnBuild, WM_SETFONT, (WPARAM)g_app.fontBold, TRUE);
}

static void drawOwnerButton(const DRAWITEMSTRUCT* dis) {
    HWND h = dis->hwndItem;
    auto* meta = getBtnMeta(h);
    BtnStyle style = meta ? meta->style : BtnStyle::Secondary;
    bool active = meta && meta->active;
    bool hovered = meta && meta->hovered;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;

    RECT rc = dis->rcItem;
    int bw = rc.right - rc.left;
    int bh = rc.bottom - rc.top;
    HDC hdc = dis->hDC;

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, bw, bh);
    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, bmp);

    Graphics g(memDC);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

    COLORREF parentBg = (dis->CtlID >= ID_BTN_GAME_FO2 && dis->CtlID <= ID_BTN_GAME_FOUC) ||
                        (dis->CtlID == ID_BTN_BROWSE_OUT) ||
                        (dis->CtlID >= ID_BTN_MOVE_UP && dis->CtlID <= ID_BTN_REMOVE)
        ? Theme::BgCard : Theme::BgMain;

    g.SetSmoothingMode(SmoothingModeNone);
    SolidBrush clearBr(toGdip(parentBg));
    g.FillRectangle(&clearBr, 0, 0, bw, bh);

    g.SetSmoothingMode(SmoothingModeAntiAlias);

    COLORREF fill = Theme::BtnBg;
    COLORREF border = Theme::Border;
    COLORREF textCol = Theme::TextMain;

    if (style == BtnStyle::Primary) {
        fill = disabled ? RGB(95, 58, 34) : (pressed ? RGB(217, 94, 15) : (hovered ? Theme::AccentHover : Theme::Accent));
        border = fill;
        textCol = disabled ? Theme::TextMuted : RGB(255, 255, 255);
    } else if (style == BtnStyle::Pill) {
        if (active) {
            fill = Theme::Accent;
            border = Theme::Accent;
            textCol = RGB(255, 255, 255);
        } else {
            fill = hovered ? Theme::BtnHover : Theme::BtnBg;
            border = hovered ? Theme::Accent : Theme::Border;
            textCol = Theme::TextMain;
        }
    } else if (style == BtnStyle::Danger) {
        fill = disabled ? RGB(28, 32, 38) : (hovered ? RGB(127, 29, 29) : RGB(69, 26, 26));
        border = disabled ? Theme::Border : RGB(185, 28, 28);
        textCol = disabled ? Theme::TextMuted : RGB(254, 202, 202);
    } else {
        fill = disabled ? RGB(24, 28, 34) : (pressed ? Theme::Border : (hovered ? Theme::BtnHover : Theme::BtnBg));
        border = hovered && !disabled ? RGB(72, 82, 96) : Theme::Border;
        textCol = disabled ? Theme::TextMuted : Theme::TextMain;
    }

    RectF rf(1.0f, 1.0f, (REAL)bw - 2.5f, (REAL)bh - 2.5f);
    GraphicsPath path;
    addRoundedRect(path, rf, (REAL)sc(6));
    SolidBrush fillBr(toGdip(fill));
    Pen borderPen(toGdip(border), 1.0f);
    g.FillPath(&fillBr, &path);
    g.DrawPath(&borderPen, &path);

    std::wstring label = getWindowTextStr(h);
    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, textCol);
    HFONT oldF = (HFONT)SelectObject(memDC, (style == BtnStyle::Primary || active) ? g_app.fontBold : g_app.fontUi);
    RECT trc{0, 0, bw, bh};
    DrawTextW(memDC, label.c_str(), (int)label.size(), &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(memDC, oldF);

    BitBlt(hdc, 0, 0, bw, bh, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_app.hwnd = hwnd;
        g_app.dpi = GetDpiForWindow(hwnd);
        g_app.brBgMain = CreateSolidBrush(Theme::BgMain);
        g_app.brBgCard = CreateSolidBrush(Theme::BgCard);
        g_app.brBgInput = CreateSolidBrush(Theme::BgInput);

        // Dark titlebar + Win11 rounded corners
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        DWORD cornerPref = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));

        g_app.btnFo2  = makeButton(hwnd, ID_BTN_GAME_FO2, L"FlatOut 2 (2006)", BtnStyle::Pill);
        g_app.btnFouc = makeButton(hwnd, ID_BTN_GAME_FOUC, L"FlatOut: Ultimate Carnage", BtnStyle::Pill);
        g_app.chkPackBfs = CreateWindowExW(0, L"BUTTON", L"Pack into .bfs", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            0, 0, 10, 10, hwnd, (HMENU)ID_CHK_PACK_BFS, nullptr, nullptr);
        SetWindowTheme(g_app.chkPackBfs, L"", L"");
        SendMessageW(g_app.chkPackBfs, BM_SETCHECK, BST_CHECKED, 0);

        g_app.editOut = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
            0, 0, 10, 10, hwnd, (HMENU)ID_EDIT_OUTPUT, nullptr, nullptr);
        g_app.btnBrowseOut = makeButton(hwnd, ID_BTN_BROWSE_OUT, L"📂 Browse...", BtnStyle::Secondary);

        g_app.btnAdd      = makeButton(hwnd, ID_BTN_ADD_TRACKS, L"➕ Add Tracks", BtnStyle::Secondary);
        g_app.btnAllRace  = makeButton(hwnd, ID_BTN_ALL_RACE, L"🏁 All to Race", BtnStyle::Secondary);
        g_app.btnAllMenu  = makeButton(hwnd, ID_BTN_ALL_MENU, L"🎧 All to Menu", BtnStyle::Secondary);
        g_app.btnAllStunt = makeButton(hwnd, ID_BTN_ALL_STUNT, L"💥 All to Stunt", BtnStyle::Secondary);
        g_app.btnClear    = makeButton(hwnd, ID_BTN_CLEAR, L"🗑 Clear All", BtnStyle::Danger);

        g_app.listTracks = CreateWindowExW(0, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            0, 0, 10, 10, hwnd, (HMENU)ID_LIST_TRACKS, nullptr, nullptr);
        ListView_SetExtendedListViewStyle(g_app.listTracks, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(g_app.listTracks, Theme::BgCard);
        ListView_SetTextBkColor(g_app.listTracks, Theme::BgCard);
        ListView_SetTextColor(g_app.listTracks, Theme::TextMain);

        const wchar_t* cols[] = {L"#", L"Artist", L"Song Title", L"Menu", L"Race", L"Stunt", L"Source File"};
        for (int i = 0; i < 7; ++i) {
            LVCOLUMNW lvc{};
            lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            lvc.fmt = (i == 0 || (i >= 3 && i <= 5)) ? LVCFMT_CENTER : LVCFMT_LEFT;
            lvc.pszText = const_cast<wchar_t*>(cols[i]);
            lvc.cx = 80;
            ListView_InsertColumn(g_app.listTracks, i, &lvc);
        }

        g_app.editArtist = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
            0, 0, 10, 10, hwnd, (HMENU)ID_EDIT_ARTIST, nullptr, nullptr);
        g_app.editSong = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
            0, 0, 10, 10, hwnd, (HMENU)ID_EDIT_SONG, nullptr, nullptr);

        g_app.chkMenu  = CreateWindowExW(0, L"BUTTON", L"Menu", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 10, 10, hwnd, (HMENU)ID_CHK_MENU, nullptr, nullptr);
        g_app.chkRace  = CreateWindowExW(0, L"BUTTON", L"Race", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 10, 10, hwnd, (HMENU)ID_CHK_RACE, nullptr, nullptr);
        g_app.chkStunt = CreateWindowExW(0, L"BUTTON", L"Stunt", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 10, 10, hwnd, (HMENU)ID_CHK_STUNT, nullptr, nullptr);
        SetWindowTheme(g_app.chkMenu, L"", L"");
        SetWindowTheme(g_app.chkRace, L"", L"");
        SetWindowTheme(g_app.chkStunt, L"", L"");

        g_app.btnUp     = makeButton(hwnd, ID_BTN_MOVE_UP, L"⬆", BtnStyle::Secondary);
        g_app.btnDown   = makeButton(hwnd, ID_BTN_MOVE_DOWN, L"⬇", BtnStyle::Secondary);
        g_app.btnRemove = makeButton(hwnd, ID_BTN_REMOVE, L"✖ Remove", BtnStyle::Danger);

        g_app.btnBuild = makeButton(hwnd, ID_BTN_BUILD, L"🚀 Build Music Mod", BtnStyle::Primary);
        g_app.btnDonate = makeButton(hwnd, ID_BTN_DONATE, L"💖 Donate", BtnStyle::Secondary);

        recreateFonts();

        // Default output path
        wchar_t curDir[MAX_PATH] = {};
        GetCurrentDirectoryW(MAX_PATH, curDir);
        setWindowTextStr(g_app.editOut, (fs::path(curDir) / L"mod_output").wstring());
        g_app.statusText = L"Ready. Drag & drop .ogg / .mp3 / .wav / .flac files here.";

        DragAcceptFiles(hwnd, TRUE);
        updateGamePills();
        PostMessageW(hwnd, WM_CHECK_EXISTING_MOD, 0, 0);
        return 0;
    }

    case WM_CHECK_EXISTING_MOD: {
        fs::path outRoot(getWindowTextStr(g_app.editOut));
        std::error_code ec;
        bool hasMusicDir = fs::is_directory(outRoot / L"data" / L"music", ec) && !fs::is_empty(outRoot / L"data" / L"music", ec);
        bool hasBfs = fs::is_regular_file(outRoot / L"patch_music.bfs", ec);
        if (hasMusicDir || hasBfs) {
            int ans = MessageBoxW(
                hwnd,
                L"The output folder already contains mod files (data/music or patch_music.bfs).\n\nDo you want to clean the output folder?",
                L"Existing Mod Files Found",
                MB_YESNO | MB_ICONQUESTION
            );
            if (ans == IDYES) {
                fs::remove_all(outRoot / L"data" / L"music", ec);
                fs::remove(outRoot / L"patch_music.bfs", ec);
                // Only remove generated filesystem files if this is not a game root directory
                bool isGameDir = fs::is_regular_file(outRoot / L"FlatOut.exe", ec) ||
                                 fs::is_regular_file(outRoot / L"FlatOut2.exe", ec) ||
                                 fs::is_regular_file(outRoot / L"Fouc.exe", ec);
                if (!isGameDir) {
                    fs::remove(outRoot / L"filesystem.ini", ec);
                    fs::remove(outRoot / L"filesystem", ec);
                }
                g_app.statusError = false;
                g_app.statusText = L"Output folder cleaned. Ready.";
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    }

    case WM_SIZE: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        layoutControls(rc.right - rc.left, rc.bottom - rc.top);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_DPICHANGED: {
        g_app.dpi = HIWORD(wp);
        recreateFonts();
        RECT* suggested = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_DROPFILES: {
        HDROP hDrop = (HDROP)wp;
        UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> paths;
        for (UINT i = 0; i < count; ++i) {
            UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
            std::wstring p(len + 1, L'\0');
            DragQueryFileW(hDrop, i, p.data(), len + 1);
            p.resize(len);
            paths.push_back(std::move(p));
        }
        DragFinish(hDrop);
        addTracksFromPaths(paths);
        return 0;
    }

    case WM_CTLCOLOREDIT: {
        HDC hdc = (HDC)wp;
        SetTextColor(hdc, Theme::TextMain);
        SetBkColor(hdc, Theme::BgInput);
        return (LRESULT)g_app.brBgInput;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wp;
        SetTextColor(hdc, Theme::TextMain);
        SetBkColor(hdc, Theme::BgCard);
        return (LRESULT)g_app.brBgCard;
    }

    case WM_CTLCOLORBTN: {
        return (LRESULT)g_app.brBgMain;
    }

    case WM_DRAWITEM: {
        drawOwnerButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
        return TRUE;
    }

    case WM_NOTIFY: {
        auto* hdr = reinterpret_cast<NMHDR*>(lp);
        if (hdr->idFrom == ID_LIST_TRACKS && hdr->code == LVN_ITEMCHANGED) {
            auto* nm = reinterpret_cast<NMLISTVIEW*>(lp);
            if (nm->uChanged & LVIF_STATE) {
                if (nm->uNewState & LVIS_SELECTED) {
                    g_app.selectedIdx = nm->iItem;
                    syncInspectorFromSelection();
                } else if (ListView_GetSelectedCount(g_app.listTracks) == 0) {
                    g_app.selectedIdx = -1;
                    syncInspectorFromSelection();
                }
            }
        } else if (hdr->idFrom == ID_LIST_TRACKS && hdr->code == NM_CUSTOMDRAW) {
            auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                return CDRF_NOTIFYITEMDRAW;
            }
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                int idx = (int)cd->nmcd.dwItemSpec;
                bool sel = (ListView_GetItemState(g_app.listTracks, idx, LVIS_SELECTED) & LVIS_SELECTED) != 0;
                cd->clrText = Theme::TextMain;
                cd->clrTextBk = sel ? Theme::BgRowSel : ((idx % 2 == 0) ? Theme::BgCard : Theme::BgRowAlt);
                return CDRF_NEWFONT;
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);

        if (id == ID_BTN_GAME_FO2) { g_app.target = GameTarget::FlatOut2; updateGamePills(); }
        else if (id == ID_BTN_GAME_FOUC) { g_app.target = GameTarget::UltimateCarnage; updateGamePills(); }
        else if (id == ID_BTN_BROWSE_OUT) {
            std::wstring p = pickFolderDialog(hwnd);
            if (!p.empty()) setWindowTextStr(g_app.editOut, p);
        } else if (id == ID_BTN_ADD_TRACKS) {
            addTracksFromPaths(pickAudioFilesDialog(hwnd));
        } else if (id == ID_BTN_ALL_RACE) {
            for (auto& t : g_app.tracks) t.inIngame = true;
            refreshListView(); syncInspectorFromSelection();
        } else if (id == ID_BTN_ALL_MENU) {
            for (auto& t : g_app.tracks) t.inMenu = true;
            refreshListView(); syncInspectorFromSelection();
        } else if (id == ID_BTN_ALL_STUNT) {
            for (auto& t : g_app.tracks) t.inStunt = true;
            refreshListView(); syncInspectorFromSelection();
        } else if (id == ID_BTN_CLEAR) {
            g_app.tracks.clear();
            g_app.selectedIdx = -1;
            g_app.statusError = false;
            g_app.statusText = L"List cleared • Total in list: 0";
            refreshListView();
            syncInspectorFromSelection();
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if ((id == ID_EDIT_ARTIST || id == ID_EDIT_SONG) && code == EN_CHANGE && !g_app.syncingSelection) {
            if (g_app.selectedIdx >= 0 && g_app.selectedIdx < (int)g_app.tracks.size()) {
                auto& t = g_app.tracks[(size_t)g_app.selectedIdx];
                t.artist = getWindowTextStr(g_app.editArtist);
                t.song = getWindowTextStr(g_app.editSong);
                ListView_SetItemText(g_app.listTracks, g_app.selectedIdx, 1, t.artist.data());
                ListView_SetItemText(g_app.listTracks, g_app.selectedIdx, 2, t.song.data());
            }
        } else if ((id == ID_CHK_MENU || id == ID_CHK_RACE || id == ID_CHK_STUNT) && !g_app.syncingSelection) {
            if (g_app.selectedIdx >= 0 && g_app.selectedIdx < (int)g_app.tracks.size()) {
                auto& t = g_app.tracks[(size_t)g_app.selectedIdx];
                t.inMenu = SendMessageW(g_app.chkMenu, BM_GETCHECK, 0, 0) == BST_CHECKED;
                t.inIngame = SendMessageW(g_app.chkRace, BM_GETCHECK, 0, 0) == BST_CHECKED;
                t.inStunt = SendMessageW(g_app.chkStunt, BM_GETCHECK, 0, 0) == BST_CHECKED;
                refreshListView();
            }
        } else if (id == ID_BTN_MOVE_UP && g_app.selectedIdx > 0) {
            std::swap(g_app.tracks[(size_t)g_app.selectedIdx], g_app.tracks[(size_t)g_app.selectedIdx - 1]);
            g_app.selectedIdx--;
            refreshListView(); syncInspectorFromSelection();
        } else if (id == ID_BTN_MOVE_DOWN && g_app.selectedIdx >= 0 && g_app.selectedIdx + 1 < (int)g_app.tracks.size()) {
            std::swap(g_app.tracks[(size_t)g_app.selectedIdx], g_app.tracks[(size_t)g_app.selectedIdx + 1]);
            g_app.selectedIdx++;
            refreshListView(); syncInspectorFromSelection();
        } else if (id == ID_BTN_REMOVE && g_app.selectedIdx >= 0 && g_app.selectedIdx < (int)g_app.tracks.size()) {
            g_app.tracks.erase(g_app.tracks.begin() + g_app.selectedIdx);
            if (g_app.selectedIdx >= (int)g_app.tracks.size()) {
                g_app.selectedIdx = (int)g_app.tracks.size() - 1;
            }
            g_app.statusError = false;
            g_app.statusText = L"Track removed • Total in list: " + std::to_wstring(g_app.tracks.size());
            refreshListView();
            syncInspectorFromSelection();
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (id == ID_BTN_DONATE) {
            showDonateDialog(hwnd, g_app.dpi);
        } else if (id == ID_BTN_BUILD && !g_app.building) {
            g_app.building = true;
            updateBuildButtonState();
            g_app.statusError = false;
            g_app.statusText = L"⏳ Building mod... Converting audio and writing playlists.";
            InvalidateRect(hwnd, nullptr, FALSE);

            GameTarget target = g_app.target;
            auto tracksCopy = g_app.tracks;
            std::wstring outDir = getWindowTextStr(g_app.editOut);
            bool packBfs = SendMessageW(g_app.chkPackBfs, BM_GETCHECK, 0, 0) == BST_CHECKED;

            std::thread([hwnd, target, tracksCopy, outDir, packBfs]() {
                auto* res = new BuildResult(buildMusicMod(target, tracksCopy, outDir, packBfs));
                PostMessageW(hwnd, WM_BUILD_DONE, 0, (LPARAM)res);
            }).detach();
        }
        return 0;
    }

    case WM_BUILD_DONE: {
        std::unique_ptr<BuildResult> res(reinterpret_cast<BuildResult*>(lp));
        g_app.building = false;
        updateBuildButtonState();
        if (res) {
            g_app.statusError = !res->ok;
            g_app.statusText = res->message;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
        HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, bmp);

        Graphics g(memDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

        SolidBrush bgBr(toGdip(Theme::BgMain));
        g.FillRectangle(&bgBr, 0, 0, w, h);

        int pad = sc(18);
        int cardW = w - pad * 2;
        int innerX = pad + sc(14);

        // Header
        SetBkMode(memDC, TRANSPARENT);
        HFONT oldF = (HFONT)SelectObject(memDC, g_app.fontTitle);
        SetTextColor(memDC, Theme::TextMain);
        RECT rTitle{pad, sc(12), w - pad - sc(160), sc(38)};
        DrawTextW(memDC, L"🎵 FlatOut Music Mod Builder", -1, &rTitle, DT_LEFT | DT_SINGLELINE);

        // Live Track Counter on right of header (left of Donate button)
        SelectObject(memDC, g_app.fontBold);
        SetTextColor(memDC, Theme::Accent);
        std::wstring cntText = L"Tracks: " + std::to_wstring(g_app.tracks.size());
        RECT rCnt{w - pad - sc(240), sc(18), w - pad - sc(114), sc(38)};
        DrawTextW(memDC, cntText.c_str(), -1, &rCnt, DT_RIGHT | DT_SINGLELINE);

        SelectObject(memDC, g_app.fontSmall);
        SetTextColor(memDC, Theme::TextMuted);
        RECT rSub{pad, sc(38), w - pad, sc(58)};
        DrawTextW(memDC, L"Drag & drop .ogg / .mp3 / .wav / .flac files • Standalone data/music & .bfs builder", -1, &rSub, DT_LEFT | DT_SINGLELINE);

        // Top Card
        int c1y = sc(66);
        drawRoundedCard(g, pad, c1y, cardW, sc(84), Theme::BgCard, Theme::Border, (REAL)sc(8));

        SelectObject(memDC, g_app.fontBold);
        SetTextColor(memDC, Theme::TextMuted);
        RECT rGameLbl{innerX, c1y + sc(16), innerX + sc(50), c1y + sc(38)};
        DrawTextW(memDC, L"Game:", -1, &rGameLbl, DT_LEFT | DT_SINGLELINE);

        SelectObject(memDC, g_app.fontUi);
        RECT rOutLbl{innerX, c1y + sc(51), innerX + sc(104), c1y + sc(72)};
        DrawTextW(memDC, L"Output Folder:", -1, &rOutLbl, DT_LEFT | DT_SINGLELINE);

        // Inspector Card
        int footerH = sc(54);
        int inspH = sc(96);
        int inspY = h - footerH - inspH - sc(10);
        drawRoundedCard(g, pad, inspY, cardW, inspH, Theme::BgCard, Theme::Border, (REAL)sc(8));

        SelectObject(memDC, g_app.fontBold);
        SetTextColor(memDC, Theme::TextMuted);
        RECT rInspTitle{innerX, inspY + sc(9), innerX + sc(320), inspY + sc(28)};
        DrawTextW(memDC, L"Selected Track Properties", -1, &rInspTitle, DT_LEFT | DT_SINGLELINE);

        SelectObject(memDC, g_app.fontUi);
        int innerW = cardW - sc(28);
        int fW = std::max(sc(160), (innerW - sc(300)) / 2);
        RECT rArt{innerX, inspY + sc(35), innerX + sc(74), inspY + sc(56)};
        DrawTextW(memDC, L"Artist:", -1, &rArt, DT_LEFT | DT_SINGLELINE);
        RECT rSong{innerX + sc(84) + fW, inspY + sc(35), innerX + sc(146) + fW, inspY + sc(56)};
        DrawTextW(memDC, L"Song:", -1, &rSong, DT_LEFT | DT_SINGLELINE);
        RECT rPl{innerX, inspY + sc(64), innerX + sc(74), inspY + sc(84)};
        DrawTextW(memDC, L"Playlists:", -1, &rPl, DT_LEFT | DT_SINGLELINE);

        // Status text next to build button
        int footY = h - footerH + sc(4);
        SelectObject(memDC, g_app.fontSmall);
        SetTextColor(memDC, g_app.statusError ? Theme::ErrRed : Theme::OkGreen);
        RECT rStat{pad + sc(254), footY, w - pad, footY + sc(38)};
        DrawTextW(memDC, g_app.statusText.c_str(), -1, &rStat, DT_LEFT | DT_VCENTER | DT_WORDBREAK | DT_END_ELLIPSIS);

        SelectObject(memDC, oldF);
        BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);

        SelectObject(memDC, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDC);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_DESTROY:
        DeleteObject(g_app.fontTitle);
        DeleteObject(g_app.fontBold);
        DeleteObject(g_app.fontUi);
        DeleteObject(g_app.fontSmall);
        DeleteObject(g_app.brBgMain);
        DeleteObject(g_app.brBgCard);
        DeleteObject(g_app.brBgInput);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);

    GdiplusStartupInput gdipIn;
    ULONG_PTR gdipToken = 0;
    GdiplusStartup(&gdipToken, &gdipIn, nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"FlatOutMusicModCppWnd";
    RegisterClassExW(&wc);

    UINT sysDpi = GetDpiForSystem();
    int winW = MulDiv(920, (int)sysDpi, 96);
    int winH = MulDiv(600, (int)sysDpi, 96);
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    int posX = workArea.left + ((workArea.right - workArea.left) - winW) / 2;
    int posY = workArea.top + ((workArea.bottom - workArea.top) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"FlatOut Music Mod Builder",
        WS_OVERLAPPEDWINDOW,
        posX, posY, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    GdiplusShutdown(gdipToken);
    CoUninitialize();
    return (int)msg.wParam;
}
