#include "donate_dialog.hpp"

#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace Gdiplus;

namespace {

struct WalletInfo {
    const wchar_t* symbol;
    const wchar_t* coin;
    const wchar_t* network;
    const wchar_t* address;
    COLORREF badgeColor;
    COLORREF badgeBg;
};

constexpr WalletInfo kWallets[6] = {
    {L"T", L"USDT",     L"TRC-20 (Tron)",      L"TCWJUkWNk3D2pdXzb5twR5UQC5bCWok6Eq",                RGB(45, 212, 191), RGB(19, 78, 74)},
    {L"♦", L"TON",      L"The Open Network",   L"UQD4TaDSzYbzPxkKB-HdlqZZja2w9Jihhra5OWtzYDU7hgu1", RGB(56, 189, 248), RGB(12, 74, 110)},
    {L"₿", L"Bitcoin",  L"BTC (SegWit)",       L"bc1qz69c0sqygwrqer6sz9n22hhv28dsqsfyhj6t3n",       RGB(251, 191, 36), RGB(120, 53, 15)},
    {L"Ξ", L"Ethereum", L"ETH / ERC-20",       L"0x386D7aaFD634ce54b046B9b270BAB7234251CC05",       RGB(192, 132, 252), RGB(88, 28, 135)},
    {L"S", L"Solana",   L"Solana (SOL)",       L"CkmsWLXw4szNUZXB3C984bZ89CW2RD4Yx4M69zbPrXbp",     RGB(20, 241, 149), RGB(2, 44, 34)},
    {L"B", L"BNB",      L"BNB Chain (BEP-20)", L"0x386D7aaFD634ce54b046B9b270BAB7234251CC05",       RGB(240, 185, 11), RGB(69, 50, 0)},
};

constexpr int ID_COPY_BASE = 2001;
constexpr int ID_BTN_CLOSE = 2020;
constexpr UINT_PTR TIMER_COPY_BASE = 100;

namespace DTheme {
    constexpr COLORREF BgMain      = RGB(13, 17, 23);
    constexpr COLORREF BgCard      = RGB(22, 27, 34);
    constexpr COLORREF BgInput     = RGB(11, 15, 25);
    constexpr COLORREF Border      = RGB(42, 49, 60);
    constexpr COLORREF TextMain    = RGB(240, 246, 252);
    constexpr COLORREF TextMuted   = RGB(139, 148, 158);
    constexpr COLORREF Accent      = RGB(249, 115, 22);
    constexpr COLORREF AccentHover = RGB(251, 146, 60);
    constexpr COLORREF BtnSec      = RGB(33, 38, 45);
    constexpr COLORREF BtnSecHover = RGB(48, 54, 61);
    constexpr COLORREF OkGreen     = RGB(22, 163, 74);
    constexpr COLORREF CloseHover  = RGB(220, 38, 38);
}

struct DonateBtnMeta {
    bool isClose = false;
    bool hovered = false;
    bool copied = false;
};

struct DonateState {
    HWND owner = nullptr;
    HWND hwnd = nullptr;
    UINT dpi = 96;
    HFONT fontTitle = nullptr;
    HFONT fontBold = nullptr;
    HFONT fontUi = nullptr;
    HFONT fontSmall = nullptr;
    HFONT fontMono = nullptr;
    HBRUSH brBgMain = nullptr;
    HBRUSH brBgCard = nullptr;
    HBRUSH brBgInput = nullptr;
    HWND edits[6]{};
    HWND copyBtns[6]{};
    HWND closeBtn = nullptr;
};

static DonateState* g_dlg = nullptr;

int dsc(int px) {
    return g_dlg ? MulDiv(px, (int)g_dlg->dpi, 96) : px;
}

static Color dGdip(COLORREF c, BYTE a = 255) {
    return Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

static void addRoundRect(GraphicsPath& path, RectF r, float radius) {
    float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static LRESULT CALLBACK DonateBtnProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uid, DWORD_PTR data) {
    auto* meta = reinterpret_cast<DonateBtnMeta*>(data);
    if (msg == WM_ERASEBKGND) {
        return 1;
    } else if (msg == WM_MOUSEMOVE && meta && !meta->hovered) {
        meta->hovered = true;
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        InvalidateRect(h, nullptr, FALSE);
    } else if (msg == WM_MOUSELEAVE && meta) {
        meta->hovered = false;
        InvalidateRect(h, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        delete meta;
        RemoveWindowSubclass(h, DonateBtnProc, uid);
    }
    return DefSubclassProc(h, msg, wp, lp);
}

static HWND makeDonateBtn(HWND parent, int id, const wchar_t* text, bool isClose) {
    HWND h = CreateWindowExW(0, L"BUTTON", text,
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
        0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    auto* meta = new DonateBtnMeta{isClose, false, false};
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)meta);
    SetWindowSubclass(h, DonateBtnProc, 1, (DWORD_PTR)meta);
    return h;
}

static void copyTextToClipboard(HWND hwnd, const wchar_t* text) {
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    size_t len = wcslen(text) + 1;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len * sizeof(wchar_t));
    if (hMem) {
        void* ptr = GlobalLock(hMem);
        if (ptr) {
            memcpy(ptr, text, len * sizeof(wchar_t));
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        } else {
            GlobalFree(hMem);
        }
    }
    CloseClipboard();
}

static void drawDonateBtn(const DRAWITEMSTRUCT* dis) {
    HWND h = dis->hwndItem;
    auto* meta = reinterpret_cast<DonateBtnMeta*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    bool isClose = meta && meta->isClose;
    bool hovered = meta && meta->hovered;
    bool copied = meta && meta->copied;

    RECT rc = dis->rcItem;
    int bw = rc.right - rc.left;
    int bh = rc.bottom - rc.top;

    HDC memDC = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, bw, bh);
    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, bmp);

    Graphics g(memDC);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetSmoothingMode(SmoothingModeNone);
    SolidBrush clearBr(dGdip(isClose ? DTheme::BgMain : DTheme::BgCard));
    g.FillRectangle(&clearBr, 0, 0, bw, bh);

    g.SetSmoothingMode(SmoothingModeAntiAlias);

    COLORREF fill = DTheme::Accent;
    COLORREF border = DTheme::Accent;
    if (isClose) {
        fill = hovered ? DTheme::CloseHover : DTheme::BtnSec;
        border = hovered ? DTheme::CloseHover : DTheme::Border;
    } else if (copied) {
        fill = DTheme::OkGreen;
        border = DTheme::OkGreen;
    } else {
        fill = hovered ? DTheme::AccentHover : DTheme::Accent;
        border = fill;
    }

    RectF rf(1.0f, 1.0f, (REAL)bw - 2.5f, (REAL)bh - 2.5f);
    GraphicsPath path;
    addRoundRect(path, rf, (REAL)dsc(6));
    SolidBrush fbr(dGdip(fill));
    Pen pen(dGdip(border), 1.0f);
    g.FillPath(&fbr, &path);
    g.DrawPath(&pen, &path);

    int len = GetWindowTextLengthW(h);
    std::wstring label(len + 1, L'\0');
    GetWindowTextW(h, label.data(), len + 1);
    label.resize(len);

    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, RGB(255, 255, 255));
    HFONT oldF = (HFONT)SelectObject(memDC, g_dlg->fontBold);
    RECT trc{0, 0, bw, bh};
    DrawTextW(memDC, label.c_str(), (int)label.size(), &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(memDC, oldF);

    BitBlt(dis->hDC, 0, 0, bw, bh, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
}

static LRESULT CALLBACK DonateWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_dlg->hwnd = hwnd;
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        DWORD cornerPref = 2;
        DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));

        g_dlg->brBgMain = CreateSolidBrush(DTheme::BgMain);
        g_dlg->brBgCard = CreateSolidBrush(DTheme::BgCard);
        g_dlg->brBgInput = CreateSolidBrush(DTheme::BgInput);

        g_dlg->fontTitle = CreateFontW(-dsc(18), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_dlg->fontBold  = CreateFontW(-dsc(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_dlg->fontUi    = CreateFontW(-dsc(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_dlg->fontSmall = CreateFontW(-dsc(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_dlg->fontMono  = CreateFontW(-dsc(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");

        for (int i = 0; i < 6; ++i) {
            g_dlg->edits[i] = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", kWallets[i].address,
                WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP,
                0, 0, 10, 10, hwnd, nullptr, nullptr, nullptr);
            SendMessageW(g_dlg->edits[i], WM_SETFONT, (WPARAM)g_dlg->fontMono, TRUE);

            g_dlg->copyBtns[i] = makeDonateBtn(hwnd, ID_COPY_BASE + i, L"Copy", false);
            SendMessageW(g_dlg->copyBtns[i], WM_SETFONT, (WPARAM)g_dlg->fontBold, TRUE);
        }

        g_dlg->closeBtn = makeDonateBtn(hwnd, ID_BTN_CLOSE, L"Close", true);
        SendMessageW(g_dlg->closeBtn, WM_SETFONT, (WPARAM)g_dlg->fontBold, TRUE);
        return 0;
    }

    case WM_SIZE: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        int pad = dsc(18);
        int gap = dsc(12);
        int colW = (w - pad * 2 - gap) / 2;
        int cardH = dsc(94);
        int topY = dsc(82);

        for (int i = 0; i < 6; ++i) {
            int r = i % 3;
            int c = i / 3;
            int cx = pad + c * (colW + gap);
            int cy = topY + r * (cardH + dsc(10));

            int btnW = dsc(74);
            int editW = colW - dsc(24) - btnW - dsc(8);
            MoveWindow(g_dlg->edits[i], cx + dsc(12), cy + dsc(50), editW, dsc(28), TRUE);
            MoveWindow(g_dlg->copyBtns[i], cx + dsc(12) + editW + dsc(8), cy + dsc(49), btnW, dsc(30), TRUE);
        }

        MoveWindow(g_dlg->closeBtn, w - pad - dsc(92), h - dsc(46), dsc(92), dsc(30), TRUE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wp;
        SetTextColor(hdc, DTheme::TextMain);
        SetBkColor(hdc, DTheme::BgInput);
        return (LRESULT)g_dlg->brBgInput;
    }

    case WM_DRAWITEM:
        drawDonateBtn(reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
        return TRUE;

    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == ID_BTN_CLOSE) {
            DestroyWindow(hwnd);
            return 0;
        }
        if (id >= ID_COPY_BASE && id < ID_COPY_BASE + 6) {
            int idx = id - ID_COPY_BASE;
            copyTextToClipboard(hwnd, kWallets[idx].address);
            if (auto* meta = reinterpret_cast<DonateBtnMeta*>(GetWindowLongPtrW(g_dlg->copyBtns[idx], GWLP_USERDATA))) {
                meta->copied = true;
            }
            SetWindowTextW(g_dlg->copyBtns[idx], L"✓ Copied");
            InvalidateRect(g_dlg->copyBtns[idx], nullptr, FALSE);
            SetTimer(hwnd, TIMER_COPY_BASE + (UINT_PTR)idx, 1800, nullptr);
        }
        return 0;
    }

    case WM_TIMER: {
        if (wp >= TIMER_COPY_BASE && wp < TIMER_COPY_BASE + 6) {
            int idx = (int)(wp - TIMER_COPY_BASE);
            KillTimer(hwnd, wp);
            if (auto* meta = reinterpret_cast<DonateBtnMeta*>(GetWindowLongPtrW(g_dlg->copyBtns[idx], GWLP_USERDATA))) {
                meta->copied = false;
            }
            SetWindowTextW(g_dlg->copyBtns[idx], L"Copy");
            InvalidateRect(g_dlg->copyBtns[idx], nullptr, FALSE);
        }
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

        SolidBrush bgBr(dGdip(DTheme::BgMain));
        g.FillRectangle(&bgBr, 0, 0, w, h);

        int pad = dsc(18);
        int gap = dsc(12);
        int colW = (w - pad * 2 - gap) / 2;
        int cardH = dsc(94);
        int topY = dsc(82);

        // Header
        SetBkMode(memDC, TRANSPARENT);
        HFONT oldF = (HFONT)SelectObject(memDC, g_dlg->fontTitle);
        SetTextColor(memDC, DTheme::TextMain);
        RECT rTitle{pad, dsc(14), w - pad, dsc(38)};
        DrawTextW(memDC, L"💖 Support & Development", -1, &rTitle, DT_LEFT | DT_SINGLELINE);

        SelectObject(memDC, g_dlg->fontUi);
        SetTextColor(memDC, DTheme::TextMuted);
        RECT rSub{pad, dsc(40), w - pad, dsc(74)};
        DrawTextW(memDC,
            L"This tool is 100% free & open-source. If it saved you time, you can support the project via crypto:",
            -1, &rSub, DT_LEFT | DT_WORDBREAK);

        // 2x3 Wallet Cards
        for (int i = 0; i < 6; ++i) {
            int r = i % 3;
            int c = i / 3;
            int cx = pad + c * (colW + gap);
            int cy = topY + r * (cardH + dsc(10));

            GraphicsPath cpath;
            addRoundRect(cpath, RectF((REAL)cx, (REAL)cy, (REAL)colW, (REAL)cardH), (REAL)dsc(8));
            SolidBrush cbr(dGdip(DTheme::BgCard));
            Pen cpen(dGdip(DTheme::Border), 1.0f);
            g.FillPath(&cbr, &cpath);
            g.DrawPath(&cpen, &cpath);

            // Coin icon circle
            int iconSz = dsc(24);
            int ix = cx + dsc(12);
            int iy = cy + dsc(12);
            SolidBrush ibg(dGdip(kWallets[i].badgeBg));
            Pen ipen(dGdip(kWallets[i].badgeColor), 1.2f);
            g.FillEllipse(&ibg, ix, iy, iconSz, iconSz);
            g.DrawEllipse(&ipen, ix, iy, iconSz, iconSz);

            SelectObject(memDC, g_dlg->fontBold);
            SetTextColor(memDC, kWallets[i].badgeColor);
            RECT rSym{ix, iy, ix + iconSz, iy + iconSz};
            DrawTextW(memDC, kWallets[i].symbol, -1, &rSym, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            // Coin name
            SetTextColor(memDC, DTheme::TextMain);
            RECT rCoin{ix + iconSz + dsc(8), iy + dsc(2), cx + colW - dsc(12), iy + dsc(22)};
            DrawTextW(memDC, kWallets[i].coin, -1, &rCoin, DT_LEFT | DT_SINGLELINE);

            // Network badge on right
            SelectObject(memDC, g_dlg->fontSmall);
            SetTextColor(memDC, kWallets[i].badgeColor);
            RECT rNet{ix + iconSz + dsc(8), iy + dsc(3), cx + colW - dsc(12), iy + dsc(22)};
            DrawTextW(memDC, kWallets[i].network, -1, &rNet, DT_RIGHT | DT_SINGLELINE);
        }

        // Bottom hint
        SelectObject(memDC, g_dlg->fontSmall);
        SetTextColor(memDC, DTheme::TextMuted);
        RECT rHint{pad, h - dsc(42), w - pad - dsc(104), h - dsc(16)};
        DrawTextW(memDC, L"Click Copy next to an address • Press Esc to close", -1, &rHint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDC, oldF);
        BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(bmp);
        DeleteDC(memDC);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        DeleteObject(g_dlg->fontTitle);
        DeleteObject(g_dlg->fontBold);
        DeleteObject(g_dlg->fontUi);
        DeleteObject(g_dlg->fontSmall);
        DeleteObject(g_dlg->fontMono);
        DeleteObject(g_dlg->brBgMain);
        DeleteObject(g_dlg->brBgCard);
        DeleteObject(g_dlg->brBgInput);
        if (g_dlg->owner) {
            EnableWindow(g_dlg->owner, TRUE);
            SetForegroundWindow(g_dlg->owner);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

void showDonateDialog(HWND owner, UINT dpi) {
    static bool classRegistered = false;
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    if (!classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DonateWndProc;
        wc.hInstance = hInst;
        wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
        wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(1));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"FlatOutDonateDlgWnd";
        RegisterClassExW(&wc);
        classRegistered = true;
    }

    DonateState state;
    state.owner = owner;
    state.dpi = dpi;
    g_dlg = &state;

    int dlgW = MulDiv(780, (int)dpi, 96);
    int dlgH = MulDiv(452, (int)dpi, 96);

    RECT orc{};
    GetWindowRect(owner, &orc);
    int x = orc.left + ((orc.right - orc.left) - dlgW) / 2;
    int y = orc.top + ((orc.bottom - orc.top) - dlgH) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        L"FlatOutDonateDlgWnd",
        L"Support & Donate",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, dlgW, dlgH,
        owner, nullptr, hInst, nullptr);

    EnableWindow(owner, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            DestroyWindow(dlg);
            break;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    g_dlg = nullptr;
}
