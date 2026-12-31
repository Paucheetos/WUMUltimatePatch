#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <functional>

#include "../common/config.h"
#include "local_cfg.h"
#include "strings.h"
#include "theme.h"

namespace AdvancedDlg {

struct Context {
    PatchConfig*       cfg               = nullptr;
    LocalCfg::Settings* localCfg         = nullptr;
    bool               isRu              = false;
    bool               savedSmoothCursor = true;
    HFONT              hFont             = nullptr;
    HFONT              hBoldFont         = nullptr;
    HWND               hTip              = nullptr;
    HWND               hDlg              = nullptr;
    bool               closed            = false;
    std::function<void()> onChanged;

    RECT card1{};
    RECT card2{};
    RECT card3{};
};

namespace detail {
    constexpr wchar_t kAdvClassName[] = L"WUM_AdvancedSettingsDlg";

    constexpr int IDC_ADV_NO_EQUIP_CD     = 5001;
    constexpr int IDC_ADV_XSCENE_CAM      = 5002;
    constexpr int IDC_ADV_LANDMINE_LOD    = 5003;
    constexpr int IDC_ADV_UNLOCK_LANGS    = 5004;
    constexpr int IDC_ADV_UNLOCK_LOYALTY  = 5005;
    constexpr int IDC_ADV_FIX_WINKEYS     = 5006;
    constexpr int IDC_ADV_LOADER          = 5007;

    constexpr int IDC_ADV_MF_1TO1         = 5011;
    constexpr int IDC_ADV_MF_FIXSCALE     = 5012;
    constexpr int IDC_ADV_MF_SMOOTH       = 5013;
    constexpr int IDC_ADV_MF_MATCHSENS    = 5014;
    constexpr int IDC_ADV_MF_KEEPREF      = 5015;
    constexpr int IDC_ADV_MF_RECENTER     = 5016;

    constexpr int IDC_ADV_LOG_ALL         = 5021;
    constexpr int IDC_ADV_DISABLE_HWAA    = 5022;
    constexpr int IDC_ADV_BTN_CLOSE       = 5030;

    inline void AddTip(Context& ctx, HWND hCtrl, const wchar_t* text) {
        if (!ctx.hTip || !hCtrl || !text || !text[0]) return;
        TOOLINFOW ti{};
        ti.cbSize   = sizeof(ti);
        ti.uFlags   = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd     = ctx.hDlg;
        ti.uId      = reinterpret_cast<UINT_PTR>(hCtrl);
        ti.lpszText = const_cast<wchar_t*>(text);
        SendMessageW(ctx.hTip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    }

    inline bool GetChk(HWND hDlg, int id) {
        return IsDlgButtonChecked(hDlg, id) == BST_CHECKED;
    }

    inline void SetChk(HWND hDlg, int id, bool v) {
        CheckDlgButton(hDlg, id, v ? BST_CHECKED : BST_UNCHECKED);
    }

    inline void SyncEnableStates(Context& ctx) {
        HWND hDlg = ctx.hDlg;
        bool isFs      = ctx.localCfg->fullscreen;
        bool mfOn      = ctx.cfg->mouseFixEnabled;
        bool hwCursor  = mfOn && ctx.cfg->hardwareMenuCursor;
        bool fixScale  = mfOn && GetChk(hDlg, IDC_ADV_MF_FIXSCALE);
        bool matchSens = mfOn && GetChk(hDlg, IDC_ADV_MF_MATCHSENS);

        if (HWND h = GetDlgItem(hDlg, IDC_ADV_FIX_WINKEYS)) {
            EnableWindow(h, !isFs);
            SetChk(hDlg, IDC_ADV_FIX_WINKEYS, !isFs && ctx.cfg->fixWindowKeys);
        }

        if (HWND h = GetDlgItem(hDlg, IDC_ADV_MF_FIXSCALE)) EnableWindow(h, mfOn);
        if (HWND h = GetDlgItem(hDlg, IDC_ADV_MF_KEEPREF))  EnableWindow(h, mfOn);
        if (HWND h = GetDlgItem(hDlg, IDC_ADV_MF_RECENTER)) EnableWindow(h, mfOn);
        if (HWND h = GetDlgItem(hDlg, IDC_ADV_MF_MATCHSENS)) EnableWindow(h, fixScale);
        if (HWND h = GetDlgItem(hDlg, IDC_ADV_MF_1TO1))     EnableWindow(h, fixScale && (!hwCursor || matchSens));

        if (HWND hSmooth = GetDlgItem(hDlg, IDC_ADV_MF_SMOOTH)) {
            if (hwCursor) {
                SetChk(hDlg, IDC_ADV_MF_SMOOTH, false);
                EnableWindow(hSmooth, FALSE);
            } else {
                SetChk(hDlg, IDC_ADV_MF_SMOOTH, ctx.savedSmoothCursor);
                EnableWindow(hSmooth, mfOn);
            }
        }
    }

    inline void ReadAndNotify(Context& ctx) {
        HWND hDlg = ctx.hDlg;
        auto& c = *ctx.cfg;
        auto& l = *ctx.localCfg;

        c.disableEquipSfxCooldown = GetChk(hDlg, IDC_ADV_NO_EQUIP_CD);
        c.xSceneCameraFix         = GetChk(hDlg, IDC_ADV_XSCENE_CAM);
        c.landmineLodFix          = GetChk(hDlg, IDC_ADV_LANDMINE_LOD);
        c.unlockAllLanguages      = GetChk(hDlg, IDC_ADV_UNLOCK_LANGS);
        c.unlockLoyaltyItems      = GetChk(hDlg, IDC_ADV_UNLOCK_LOYALTY);
        if (!l.fullscreen) {
            c.fixWindowKeys       = GetChk(hDlg, IDC_ADV_FIX_WINKEYS);
        }
        c.enableLoader            = GetChk(hDlg, IDC_ADV_LOADER);

        c.oneToOne                = GetChk(hDlg, IDC_ADV_MF_1TO1);
        c.fixScale                = GetChk(hDlg, IDC_ADV_MF_FIXSCALE);
        bool hwCursor             = c.mouseFixEnabled && c.hardwareMenuCursor;
        if (!hwCursor) {
            c.smoothCursor        = GetChk(hDlg, IDC_ADV_MF_SMOOTH);
            ctx.savedSmoothCursor = c.smoothCursor;
        }
        c.matchSensitivity        = GetChk(hDlg, IDC_ADV_MF_MATCHSENS);
        c.keepReference           = GetChk(hDlg, IDC_ADV_MF_KEEPREF);
        c.fixRecenter             = GetChk(hDlg, IDC_ADV_MF_RECENTER);

        l.logAll                  = GetChk(hDlg, IDC_ADV_LOG_ALL);
        l.disableHardwareAA       = GetChk(hDlg, IDC_ADV_DISABLE_HWAA);

        SyncEnableStates(ctx);
        if (ctx.onChanged) ctx.onChanged();
    }

    inline LRESULT CALLBACK AdvWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        auto* ctx = reinterpret_cast<Context*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
        switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hWnd, &ps);
            RECT rc{};
            GetClientRect(hWnd, &rc);
            const auto& th = Theme::Get();
            FillRect(hdc, &rc, th.brWindow);
            if (ctx) {
                const auto& d = Strings::Get(ctx->isRu);
                Theme::DrawCard(hdc, ctx->card1, ctx->hBoldFont, d.advCardCore);
                Theme::DrawCard(hdc, ctx->card2, ctx->hBoldFont, d.advCardMouse);
                Theme::DrawCard(hdc, ctx->card3, ctx->hBoldFont, d.advCardDebug);
            }
            EndPaint(hWnd, &ps);
            return 0;
        }
        case WM_COMMAND: {
            if (!ctx) break;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == IDC_ADV_BTN_CLOSE && code == BN_CLICKED) {
                ctx->closed = true;
                DestroyWindow(hWnd);
                return 0;
            }
            if (code == BN_CLICKED && id >= IDC_ADV_NO_EQUIP_CD && id <= IDC_ADV_DISABLE_HWAA) {
                ReadAndNotify(*ctx);
                return 0;
            }
            break;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE && ctx) {
                ctx->closed = true;
                DestroyWindow(hWnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            if (ctx) ctx->closed = true;
            DestroyWindow(hWnd);
            return 0;
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
} // namespace detail

inline void ShowModal(
    HWND hParent,
    HFONT hFont,
    HFONT hBoldFont,
    PatchConfig& cfg,
    LocalCfg::Settings& localCfg,
    bool isRu,
    bool& savedSmoothCursor,
    std::function<void()> onChanged)
{
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = detail::AdvWndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = detail::kAdvClassName;
        RegisterClassExW(&wc);
        registered = true;
    }

    const auto& th = Theme::Get();
    const auto& d  = Strings::Get(isRu);
    auto S = [&](int px) { return th.S(px); };

    Context ctx{};
    ctx.cfg               = &cfg;
    ctx.localCfg          = &localCfg;
    ctx.isRu              = isRu;
    ctx.savedSmoothCursor = savedSmoothCursor;
    ctx.hFont             = hFont;
    ctx.hBoldFont         = hBoldFont;
    ctx.onChanged         = std::move(onChanged);

    int pad   = S(14);
    int gap   = S(10);
    int rowH  = S(24);
    int cliW  = S(472);
    int cardW = cliW - pad * 2;

    // Card 1: 7 items (WUM Patch)
    int y = pad;
    int c1H = S(38) + 7 * rowH + S(8);
    ctx.card1 = { pad, y, pad + cardW, y + c1H };
    y += c1H + gap;

    // Card 2: 6 items (MouseFix)
    int c2H = S(38) + 6 * rowH + S(8);
    ctx.card2 = { pad, y, pad + cardW, y + c2H };
    y += c2H + gap;

    // Card 3: 2 items (Game Debug)
    int c3H = S(38) + 2 * rowH + S(8);
    ctx.card3 = { pad, y, pad + cardW, y + c3H };
    y += c3H + gap;

    int btnH = S(30);
    int btnW = S(112);
    int cliH = y + btnH + pad;

    RECT wr = { 0, 0, cliW, cliH };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;

    int posX = CW_USEDEFAULT, posY = CW_USEDEFAULT;
    RECT pr{};
    if (hParent && GetWindowRect(hParent, &pr)) {
        posX = pr.left + ((pr.right - pr.left) - winW) / 2;
        posY = pr.top  + ((pr.bottom - pr.top) - winH) / 2;
        HMONITOR mon = MonitorFromWindow(hParent, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof(mi) };
        if (GetMonitorInfoW(mon, &mi)) {
            if (posX < mi.rcWork.left) posX = mi.rcWork.left;
            if (posY < mi.rcWork.top)  posY = mi.rcWork.top;
            if (posX + winW > mi.rcWork.right)  posX = mi.rcWork.right - winW;
            if (posY + winH > mi.rcWork.bottom) posY = mi.rcWork.bottom - winH;
        }
    }

    HWND hDlg = CreateWindowExW(
        0, detail::kAdvClassName, d.advTitle, style,
        posX, posY, winW, winH, hParent, nullptr, hInst, nullptr);
    if (!hDlg) return;

    ctx.hDlg = hDlg;
    SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&ctx));
    if (hParent) {
        LRESULT ico = SendMessageW(hParent, WM_GETICON, ICON_SMALL, 0);
        if (ico) SendMessageW(hDlg, WM_SETICON, ICON_SMALL, ico);
    }
    Theme::ApplyWindowFrameTheme(hDlg, th.pal.dark);

    ctx.hTip = CreateWindowExW(
        WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        hDlg, nullptr, hInst, nullptr);
    if (ctx.hTip) {
        SetWindowPos(ctx.hTip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SendMessageW(ctx.hTip, TTM_SETMAXTIPWIDTH, 0, S(340));
        Theme::ApplyTooltipTheme(ctx.hTip, th.pal.dark);
    }

    auto makeChk = [&](int id, const RECT& card, int rowIdx, const wchar_t* label, bool checked, const wchar_t* tip) {
        int x = card.left + S(12);
        int cy = card.top + S(36) + rowIdx * rowH;
        int w = (card.right - card.left) - S(24);
        HWND h = CreateWindowExW(
            0, L"BUTTON", label, WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
            x, cy, w, S(22), hDlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (h) {
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);
            SendMessageW(h, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
            Theme::SubclassCheckbox(h, true);
            detail::AddTip(ctx, h, tip);
        }
        return h;
    };

    makeChk(detail::IDC_ADV_NO_EQUIP_CD,    ctx.card1, 0, d.advNoEquipCd,     cfg.disableEquipSfxCooldown, d.tipNoEquipCd);
    makeChk(detail::IDC_ADV_XSCENE_CAM,     ctx.card1, 1, d.advXSceneCam,     cfg.xSceneCameraFix,         d.tipXSceneCam);
    makeChk(detail::IDC_ADV_LANDMINE_LOD,   ctx.card1, 2, d.advLandmineLod,   cfg.landmineLodFix,          d.tipLandmineLod);
    makeChk(detail::IDC_ADV_UNLOCK_LANGS,   ctx.card1, 3, d.advUnlockLangs,   cfg.unlockAllLanguages,      d.tipUnlockLangs);
    makeChk(detail::IDC_ADV_UNLOCK_LOYALTY, ctx.card1, 4, d.advUnlockLoyalty, cfg.unlockLoyaltyItems,      d.tipUnlockLoyalty);
    makeChk(detail::IDC_ADV_FIX_WINKEYS,    ctx.card1, 5, d.advFixWinKeys,    cfg.fixWindowKeys,           d.tipFixWinKeys);
    makeChk(detail::IDC_ADV_LOADER,         ctx.card1, 6, d.advData2Loader,   cfg.enableLoader,            d.tipData2Loader);

    makeChk(detail::IDC_ADV_MF_1TO1,        ctx.card2, 0, d.advMfOneToOne,     cfg.oneToOne,         d.tipMfOneToOne);
    makeChk(detail::IDC_ADV_MF_FIXSCALE,    ctx.card2, 1, d.advMfFixScale,     cfg.fixScale,         d.tipMfFixScale);
    makeChk(detail::IDC_ADV_MF_SMOOTH,      ctx.card2, 2, d.advMfSmoothCursor, cfg.smoothCursor,     d.tipMfSmoothCursor);
    makeChk(detail::IDC_ADV_MF_MATCHSENS,   ctx.card2, 3, d.advMfMatchSens,    cfg.matchSensitivity, d.tipMfMatchSens);
    makeChk(detail::IDC_ADV_MF_KEEPREF,     ctx.card2, 4, d.advMfKeepRef,      cfg.keepReference,    d.tipMfKeepRef);
    makeChk(detail::IDC_ADV_MF_RECENTER,    ctx.card2, 5, d.advMfFixRecenter,  cfg.fixRecenter,      d.tipMfFixRecenter);

    makeChk(detail::IDC_ADV_LOG_ALL,        ctx.card3, 0, d.advLogAll,         localCfg.logAll,            d.tipLogAll);
    makeChk(detail::IDC_ADV_DISABLE_HWAA,   ctx.card3, 1, d.advDisableHwAA,    localCfg.disableHardwareAA, d.tipDisableHwAA);

    HWND hClose = CreateWindowExW(
        0, L"BUTTON", isRu ? L"Закрыть" : L"Close", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
        cliW - pad - btnW, y, btnW, btnH, hDlg,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(detail::IDC_ADV_BTN_CLOSE)), hInst, nullptr);
    if (hClose) {
        SendMessageW(hClose, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);
        Theme::SubclassButton(hClose, true, false);
    }

    detail::SyncEnableStates(ctx);

    if (hParent) EnableWindow(hParent, FALSE);
    ShowWindow(hDlg, SW_SHOW);
    RedrawWindow(hDlg, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    SetForegroundWindow(hDlg);

    MSG msg{};
    while (!ctx.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hDlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    savedSmoothCursor = ctx.savedSmoothCursor;

    if (hParent) {
        EnableWindow(hParent, TRUE);
        SetForegroundWindow(hParent);
        SetActiveWindow(hParent);
    }
}

} // namespace AdvancedDlg
