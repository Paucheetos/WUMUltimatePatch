#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <cmath>
#include <string>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "msimg32.lib")

namespace Theme {

struct Palette {
    bool     dark          = true;
    COLORREF windowBg      = RGB(30, 30, 30);
    COLORREF cardBg        = RGB(39, 39, 39);
    COLORREF controlBg     = RGB(46, 46, 46);
    COLORREF controlHover  = RGB(58, 58, 58);
    COLORREF controlPress  = RGB(36, 36, 36);
    COLORREF border        = RGB(68, 68, 68);
    COLORREF borderHover   = RGB(106, 106, 106);
    COLORREF divider       = RGB(52, 52, 52);
    COLORREF text          = RGB(240, 240, 240);
    COLORREF textMuted     = RGB(166, 166, 166);
    COLORREF textDisabled  = RGB(110, 110, 110);
    COLORREF accent        = RGB(0, 120, 212);
    COLORREF accentHover   = RGB(26, 138, 224);
    COLORREF accentPress   = RGB(0, 98, 175);
    COLORREF accentCheck   = RGB(60, 164, 255);
    COLORREF accentText    = RGB(255, 255, 255);
    COLORREF selectionBg   = RGB(0, 102, 184);
    COLORREF tabInactiveBg = RGB(35, 35, 35);
    COLORREF headerBg      = RGB(24, 24, 24);
    COLORREF tipBg         = RGB(44, 44, 44);
};

struct State {
    Palette pal;
    HBRUSH  brWindow  = nullptr;
    HBRUSH  brCard    = nullptr;
    HBRUSH  brControl = nullptr;
    HBRUSH  brHeader  = nullptr;
    int     dpi       = 96;

    int S(int px) const {
        return MulDiv(px, dpi, 96);
    }

    void DestroyBrushes() {
        if (brWindow)  { DeleteObject(brWindow);  brWindow  = nullptr; }
        if (brCard)    { DeleteObject(brCard);    brCard    = nullptr; }
        if (brControl) { DeleteObject(brControl); brControl = nullptr; }
        if (brHeader)  { DeleteObject(brHeader);  brHeader  = nullptr; }
    }

    void Apply(bool dark) {
        DestroyBrushes();
        pal = MakePalette(dark);
        brWindow  = CreateSolidBrush(pal.windowBg);
        brCard    = CreateSolidBrush(pal.cardBg);
        brControl = CreateSolidBrush(pal.controlBg);
        brHeader  = CreateSolidBrush(pal.headerBg);
    }

    static Palette MakePalette(bool dark) {
        Palette p{};
        p.dark = dark;
        if (dark) {
            p.windowBg      = RGB(30, 30, 30);
            p.cardBg        = RGB(39, 39, 39);
            p.controlBg     = RGB(46, 46, 46);
            p.controlHover  = RGB(60, 60, 60);
            p.controlPress  = RGB(36, 36, 36);
            p.border        = RGB(68, 68, 68);
            p.borderHover   = RGB(108, 108, 108);
            p.divider       = RGB(52, 52, 52);
            p.text          = RGB(240, 240, 240);
            p.textMuted     = RGB(166, 166, 166);
            p.textDisabled  = RGB(112, 112, 112);
            p.accent        = RGB(0, 120, 212);
            p.accentHover   = RGB(28, 142, 228);
            p.accentPress   = RGB(0, 96, 172);
            p.accentCheck   = RGB(60, 164, 255);
            p.accentText    = RGB(255, 255, 255);
            p.selectionBg   = RGB(0, 102, 184);
            p.tabInactiveBg = RGB(35, 35, 35);
            p.headerBg      = RGB(23, 25, 28);
            p.tipBg         = RGB(44, 44, 44);
        } else {
            p.windowBg      = RGB(243, 243, 243);
            p.cardBg        = RGB(251, 251, 251);
            p.controlBg     = RGB(255, 255, 255);
            p.controlHover  = RGB(238, 238, 238);
            p.controlPress  = RGB(224, 224, 224);
            p.border        = RGB(206, 206, 206);
            p.borderHover   = RGB(150, 150, 150);
            p.divider       = RGB(220, 220, 220);
            p.text          = RGB(26, 26, 26);
            p.textMuted     = RGB(102, 102, 102);
            p.textDisabled  = RGB(162, 162, 162);
            p.accent        = RGB(0, 120, 212);
            p.accentHover   = RGB(16, 110, 190);
            p.accentPress   = RGB(0, 90, 158);
            p.accentCheck   = RGB(0, 120, 212);
            p.accentText    = RGB(255, 255, 255);
            p.selectionBg   = RGB(0, 120, 212);
            p.tabInactiveBg = RGB(235, 235, 235);
            p.headerBg      = RGB(232, 236, 242);
            p.tipBg         = RGB(255, 255, 255);
        }
        return p;
    }
};

inline State& Get() {
    static State s;
    return s;
}

inline bool SystemPrefersDark() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        DWORD val = 1, sz = sizeof(val);
        LONG rc = RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr,
                                   reinterpret_cast<LPBYTE>(&val), &sz);
        RegCloseKey(hKey);
        if (rc == ERROR_SUCCESS) return (val == 0);
    }
    return false;
}

inline bool ResolveIsDark(const std::wstring& mode) {
    if (_wcsicmp(mode.c_str(), L"dark") == 0)  return true;
    if (_wcsicmp(mode.c_str(), L"light") == 0) return false;
    return SystemPrefersDark();
}

// Enable dark context menus & scrollbars via documented/well-known uxtheme ordinals (Win10 1903+)
inline void SetProcessDarkMode(bool dark) {
    HMODULE hUx = GetModuleHandleW(L"uxtheme.dll");
    if (!hUx) hUx = LoadLibraryW(L"uxtheme.dll");
    if (!hUx) return;
    using FnSetPreferredAppMode = int(WINAPI*)(int);
    using FnFlushMenuThemes     = void(WINAPI*)();
    auto setMode = reinterpret_cast<FnSetPreferredAppMode>(GetProcAddress(hUx, MAKEINTRESOURCEA(135)));
    auto flush   = reinterpret_cast<FnFlushMenuThemes>(GetProcAddress(hUx, MAKEINTRESOURCEA(136)));
    if (setMode) setMode(dark ? 2 : 3); // 2 = ForceDark, 3 = ForceLight
    if (flush)   flush();
}

inline void ApplyWindowFrameTheme(HWND hWnd, bool dark) {
    if (!hWnd) return;
    BOOL useDark = dark ? TRUE : FALSE;
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (Win10 20H1+ / Win11), fallback 19 (Win10 1903)
    if (FAILED(DwmSetWindowAttribute(hWnd, 20, &useDark, sizeof(useDark)))) {
        DwmSetWindowAttribute(hWnd, 19, &useDark, sizeof(useDark));
    }
    // DWMWA_WINDOW_CORNER_PREFERENCE = 33 (DWMWCP_ROUND = 2) on Win11
    DWORD corner = 2;
    DwmSetWindowAttribute(hWnd, 33, &corner, sizeof(corner));
    // Force caption redraw
    SetWindowPos(hWnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
}

inline void ApplyComboTheme(HWND hCombo, bool dark) {
    if (!hCombo) return;
    SetWindowTheme(hCombo, dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
    COMBOBOXINFO cbi{};
    cbi.cbSize = sizeof(cbi);
    if (GetComboBoxInfo(hCombo, &cbi)) {
        if (cbi.hwndList) SetWindowTheme(cbi.hwndList, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        if (cbi.hwndItem) SetWindowTheme(cbi.hwndItem, dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
    }
    InvalidateRect(hCombo, nullptr, TRUE);
}

inline void ApplyEditTheme(HWND hEdit, bool dark) {
    if (!hEdit) return;
    SetWindowTheme(hEdit, dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
    InvalidateRect(hEdit, nullptr, TRUE);
}

inline void ApplyScrollTheme(HWND hWnd, bool dark) {
    if (!hWnd) return;
    SetWindowTheme(hWnd, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

inline void ApplyListViewTheme(HWND hLv, bool dark) {
    if (!hLv) return;
    const auto& p = Get().pal;
    SetWindowTheme(hLv, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    ListView_SetBkColor(hLv, p.controlBg);
    ListView_SetTextBkColor(hLv, p.controlBg);
    ListView_SetTextColor(hLv, p.text);
    InvalidateRect(hLv, nullptr, TRUE);
}

inline void ApplyTooltipTheme(HWND hTip, bool dark) {
    if (!hTip) return;
    const auto& p = Get().pal;
    SetWindowTheme(hTip, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    SendMessageW(hTip, TTM_SETTIPBKCOLOR, static_cast<WPARAM>(p.tipBg), 0);
    SendMessageW(hTip, TTM_SETTIPTEXTCOLOR, static_cast<WPARAM>(p.text), 0);
}

// Drawing primitives
inline void FillRoundRect(HDC hdc, const RECT& r, int radius, COLORREF fill, COLORREF border, int borderW = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = (borderW > 0) ? CreatePen(PS_SOLID, borderW, border)
                             : static_cast<HPEN>(GetStockObject(NULL_PEN));
    HGDIOBJ oldB = SelectObject(hdc, br);
    HGDIOBJ oldP = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(hdc, oldP);
    SelectObject(hdc, oldB);
    DeleteObject(br);
    if (borderW > 0) DeleteObject(pen);
}

inline void DrawCard(HDC hdc, const RECT& r, HFONT hBoldFont, const wchar_t* title) {
    const auto& st = Get();
    const auto& p = st.pal;
    FillRoundRect(hdc, r, st.S(8), p.cardBg, p.border, 1);

    if (title && title[0]) {
        HGDIOBJ oldF = SelectObject(hdc, hBoldFont);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, p.text);
        RECT tr = { r.left + st.S(12), r.top + st.S(8), r.right - st.S(12), r.top + st.S(26) };
        DrawTextW(hdc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(hdc, oldF);

        HPEN pen = CreatePen(PS_SOLID, 1, p.divider);
        HGDIOBJ oldP = SelectObject(hdc, pen);
        int ly = r.top + st.S(29);
        MoveToEx(hdc, r.left + st.S(10), ly, nullptr);
        LineTo(hdc, r.right - st.S(10), ly);
        SelectObject(hdc, oldP);
        DeleteObject(pen);
    }
}

// Subclassed modern flat checkbox (keeps native BS_AUTOCHECKBOX state/keyboard/tabstop)
namespace detail {
    constexpr UINT_PTR kSubCheckId  = 0x5755434Bu; // 'WUCK'
    constexpr UINT_PTR kSubButtonId = 0x57554254u; // 'WUBT'

    struct CheckProps {
        bool hover = false;
        bool onCard = true;
    };

    inline LRESULT CALLBACK CheckSubclassProc(
        HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam,
        UINT_PTR uId, DWORD_PTR dwRef)
    {
        auto* prop = reinterpret_cast<CheckProps*>(dwRef);
        switch (msg) {
        case WM_MOUSEMOVE:
            if (prop && !prop->hover) {
                prop->hover = true;
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hWnd, 0 };
                TrackMouseEvent(&tme);
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            break;
        case WM_MOUSELEAVE:
            if (prop && prop->hover) {
                prop->hover = false;
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            break;
        case WM_ENABLE:
        case BM_SETCHECK:
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            LRESULT r = DefSubclassProc(hWnd, msg, wParam, lParam);
            InvalidateRect(hWnd, nullptr, FALSE);
            return r;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hWnd, &ps);
            RECT rc{};
            GetClientRect(hWnd, &rc);

            const auto& st = Get();
            const auto& p = st.pal;
            bool enabled = IsWindowEnabled(hWnd) != FALSE;
            bool checked = (SendMessageW(hWnd, BM_GETCHECK, 0, 0) == BST_CHECKED);
            bool hover   = prop && prop->hover && enabled;

            // Double-buffer to avoid flicker
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ oldBmp = SelectObject(mem, bmp);

            COLORREF bg = (prop && prop->onCard) ? p.cardBg : p.windowBg;
            HBRUSH brBg = CreateSolidBrush(bg);
            FillRect(mem, &rc, brBg);
            DeleteObject(brBg);

            int boxSz = st.S(16);
            int boxY = (rc.bottom - boxSz) / 2;
            RECT boxR = { st.S(1), boxY, st.S(1) + boxSz, boxY + boxSz };

            if (checked) {
                COLORREF fill = !enabled ? p.border : (hover ? p.accentHover : p.accentCheck);
                FillRoundRect(mem, boxR, st.S(4), fill, fill, 1);

                // Crisp checkmark
                int penW = std::max(2, st.S(2));
                HPEN chkPen = CreatePen(PS_SOLID, penW, enabled ? RGB(255, 255, 255) : p.textDisabled);
                HGDIOBJ oldP = SelectObject(mem, chkPen);
                int cx = boxR.left;
                int cy = boxR.top;
                MoveToEx(mem, cx + boxSz * 23 / 100, cy + boxSz * 52 / 100, nullptr);
                LineTo(mem,   cx + boxSz * 44 / 100, cy + boxSz * 73 / 100);
                LineTo(mem,   cx + boxSz * 79 / 100, cy + boxSz * 31 / 100);
                SelectObject(mem, oldP);
                DeleteObject(chkPen);
            } else {
                COLORREF fill = !enabled ? bg : (hover ? p.controlHover : p.controlBg);
                COLORREF brd  = !enabled ? p.divider : (hover ? p.borderHover : p.border);
                FillRoundRect(mem, boxR, st.S(4), fill, brd, 1);
            }

            // Text
            wchar_t text[256]{};
            GetWindowTextW(hWnd, text, 256);
            HFONT hFont = reinterpret_cast<HFONT>(SendMessageW(hWnd, WM_GETFONT, 0, 0));
            HGDIOBJ oldF = hFont ? SelectObject(mem, hFont) : nullptr;
            SetBkMode(mem, TRANSPARENT);
            SetTextColor(mem, enabled ? p.text : p.textDisabled);
            RECT txtR = { boxR.right + st.S(8), rc.top, rc.right, rc.bottom };
            DrawTextW(mem, text, -1, &txtR, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (oldF) SelectObject(mem, oldF);

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldBmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hWnd, &ps);
            return 0;
        }
        case WM_NCDESTROY:
            RemoveWindowSubclass(hWnd, CheckSubclassProc, uId);
            delete prop;
            break;
        }
        return DefSubclassProc(hWnd, msg, wParam, lParam);
    }

    struct BtnProps {
        bool hover   = false;
        bool pressed = false;
        bool primary = false;
        bool onCard  = false;
    };

    inline LRESULT CALLBACK ButtonSubclassProc(
        HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam,
        UINT_PTR uId, DWORD_PTR dwRef)
    {
        auto* prop = reinterpret_cast<BtnProps*>(dwRef);
        switch (msg) {
        case WM_MOUSEMOVE:
            if (prop && !prop->hover) {
                prop->hover = true;
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hWnd, 0 };
                TrackMouseEvent(&tme);
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            break;
        case WM_MOUSELEAVE:
            if (prop && (prop->hover || prop->pressed)) {
                prop->hover = false;
                prop->pressed = false;
                InvalidateRect(hWnd, nullptr, FALSE);
            }
            break;
        case WM_LBUTTONDOWN:
            if (prop) { prop->pressed = true; InvalidateRect(hWnd, nullptr, FALSE); }
            break;
        case WM_LBUTTONUP:
            if (prop) { prop->pressed = false; InvalidateRect(hWnd, nullptr, FALSE); }
            break;
        case WM_ENABLE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            LRESULT r = DefSubclassProc(hWnd, msg, wParam, lParam);
            InvalidateRect(hWnd, nullptr, FALSE);
            return r;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hWnd, &ps);
            RECT rc{};
            GetClientRect(hWnd, &rc);

            const auto& st = Get();
            const auto& p = st.pal;
            bool enabled = IsWindowEnabled(hWnd) != FALSE;
            bool primary = prop && prop->primary;
            bool hover   = prop && prop->hover && enabled;
            bool pressed = prop && prop->pressed && enabled;

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ oldBmp = SelectObject(mem, bmp);

            COLORREF parentBg = (prop && prop->onCard) ? p.cardBg : p.windowBg;
            HBRUSH brBg = CreateSolidBrush(parentBg);
            FillRect(mem, &rc, brBg);
            DeleteObject(brBg);

            COLORREF fill, brd, txt;
            if (primary) {
                if (!enabled)      { fill = p.controlBg;   brd = p.border;       txt = p.textDisabled; }
                else if (pressed)  { fill = p.accentPress; brd = p.accentPress;  txt = p.accentText; }
                else if (hover)    { fill = p.accentHover; brd = p.accentHover;  txt = p.accentText; }
                else               { fill = p.accent;      brd = p.accent;       txt = p.accentText; }
            } else {
                if (!enabled)      { fill = p.windowBg;     brd = p.divider;     txt = p.textDisabled; }
                else if (pressed)  { fill = p.controlPress; brd = p.borderHover; txt = p.text; }
                else if (hover)    { fill = p.controlHover; brd = p.borderHover; txt = p.text; }
                else               { fill = p.controlBg;    brd = p.border;      txt = p.text; }
            }

            FillRoundRect(mem, rc, st.S(6), fill, brd, 1);

            wchar_t text[128]{};
            GetWindowTextW(hWnd, text, 128);
            HFONT hFont = reinterpret_cast<HFONT>(SendMessageW(hWnd, WM_GETFONT, 0, 0));
            HGDIOBJ oldF = hFont ? SelectObject(mem, hFont) : nullptr;
            SetBkMode(mem, TRANSPARENT);
            SetTextColor(mem, txt);
            DrawTextW(mem, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            if (oldF) SelectObject(mem, oldF);

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldBmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hWnd, &ps);
            return 0;
        }
        case WM_NCDESTROY:
            RemoveWindowSubclass(hWnd, ButtonSubclassProc, uId);
            delete prop;
            break;
        }
        return DefSubclassProc(hWnd, msg, wParam, lParam);
    }
}

inline void SubclassCheckbox(HWND hChk, bool onCard = true) {
    if (!hChk) return;
    auto* p = new detail::CheckProps();
    p->onCard = onCard;
    SetWindowSubclass(hChk, detail::CheckSubclassProc, detail::kSubCheckId, reinterpret_cast<DWORD_PTR>(p));
}

inline void SubclassButton(HWND hBtn, bool primary = false, bool onCard = false) {
    if (!hBtn) return;
    auto* p = new detail::BtnProps();
    p->primary = primary;
    p->onCard  = onCard;
    SetWindowSubclass(hBtn, detail::ButtonSubclassProc, detail::kSubButtonId, reinterpret_cast<DWORD_PTR>(p));
}

// Subclassed flat slider (keeps 100% native mouse/keyboard/drag, paints cleanly on cardBg)
namespace detail {
    constexpr UINT_PTR kSubSliderId = 0x5755534Cu; // 'WUSL'

    inline LRESULT CALLBACK SliderSubclassProc(
        HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam,
        UINT_PTR uId, DWORD_PTR /*dwRef*/)
    {
        switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hWnd, &ps);
            RECT rc{};
            GetClientRect(hWnd, &rc);
            if (rc.right <= 0 || rc.bottom <= 0) { EndPaint(hWnd, &ps); return 0; }

            const auto& st = Get();
            const auto& p  = st.pal;
            bool enabled   = IsWindowEnabled(hWnd) != FALSE;

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ oldB = SelectObject(mem, bmp);

            FillRect(mem, &rc, st.brCard);

            RECT ch{};
            SendMessageW(hWnd, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&ch));
            if (ch.right <= ch.left) {
                ch.left = st.S(8);
                ch.right = rc.right - st.S(8);
            }
            int cy = (rc.top + rc.bottom) / 2;
            int trH = std::max(4, st.S(4));
            RECT track = { ch.left, cy - trH / 2, ch.right, cy - trH / 2 + trH };
            FillRoundRect(mem, track, trH, p.border, p.border, 0);

            int mn  = static_cast<int>(SendMessageW(hWnd, TBM_GETRANGEMIN, 0, 0));
            int mx  = static_cast<int>(SendMessageW(hWnd, TBM_GETRANGEMAX, 0, 0));
            int pos = static_cast<int>(SendMessageW(hWnd, TBM_GETPOS, 0, 0));
            int thumbCx = track.left;
            if (mx > mn) {
                int clamped = std::max(mn, std::min(mx, pos));
                thumbCx = track.left + MulDiv(clamped - mn, track.right - track.left, mx - mn);
            }
            if (thumbCx > track.left) {
                RECT filled = { track.left, track.top, thumbCx, track.bottom };
                COLORREF ac = enabled ? p.accentCheck : p.textDisabled;
                FillRoundRect(mem, filled, trH, ac, ac, 0);
            }

            int d = st.S(14);
            RECT dot = { thumbCx - d / 2, cy - d / 2, thumbCx - d / 2 + d, cy - d / 2 + d };
            COLORREF fill = enabled ? p.accentCheck : p.textDisabled;
            COLORREF ring = enabled ? p.cardBg : p.border;
            FillRoundRect(mem, dot, d, fill, ring, std::max(1, st.S(2)));

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, oldB);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hWnd, &ps);
            return 0;
        }
        case TBM_SETPOS:
        case WM_ENABLE:
        case WM_LBUTTONDOWN:
        case WM_MOUSEMOVE:
        case WM_LBUTTONUP:
        case WM_KEYDOWN: {
            LRESULT r = DefSubclassProc(hWnd, msg, wParam, lParam);
            InvalidateRect(hWnd, nullptr, FALSE);
            return r;
        }
        case WM_NCDESTROY:
            RemoveWindowSubclass(hWnd, SliderSubclassProc, uId);
            break;
        }
        return DefSubclassProc(hWnd, msg, wParam, lParam);
    }
}

inline void SubclassSlider(HWND hSld) {
    if (!hSld) return;
    SetWindowSubclass(hSld, detail::SliderSubclassProc, detail::kSubSliderId, 0);
}

} // namespace Theme
