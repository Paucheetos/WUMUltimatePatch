#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

#include "../common/config.h"
#include "advanced_dlg.h"
#include "local_cfg.h"
#include "plugin_config_dlg.h"
#include "resource.h"
#include "strings.h"
#include "theme.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr wchar_t kMainClassName[] = L"WUM_UltimateLauncherWindow";
constexpr int     kTabCount        = 4;
constexpr UINT    WM_APP_OPEN_PLUG_CFG = WM_APP + 0x57u;

// Control IDs
enum CtrlId {
    // Footer
    IDC_BTN_PLAY = 1001,
    IDC_BTN_CANCEL,

    // Tab 0: General
    IDC_LBL_RES = 1100,
    IDC_CMB_RES,
    IDC_LBL_REFRESH,
    IDC_CMB_REFRESH,
    IDC_LBL_SHADOWS,
    IDC_CMB_SHADOWS,
    IDC_LBL_AA,
    IDC_CMB_AA,
    IDC_LBL_SCREENMODE,
    IDC_CMB_SCREENMODE,
    IDC_LBL_MAXFPS,
    IDC_CMB_MAXFPS,
    IDC_LBL_GAMELANG,
    IDC_CMB_GAMELANG,
    IDC_CHK_NOMOVIES,
    IDC_CHK_NOSOUND,
    IDC_CHK_NOATTRACT,

    // Tab 1: Patch & Mouse
    IDC_CHK_DISABLE_VSYNC = 1200,
    IDC_CHK_SMOOTH_CAM,
    IDC_CHK_SMOOTH_PRED,
    IDC_CHK_BG_MUTE,
    IDC_CHK_DXGI_FLIP,
    IDC_CHK_ULTRAWIDE,
    IDC_CHK_MF_ENABLE,
    IDC_LBL_MF_SPEED,
    IDC_EDT_MF_SPEED,
    IDC_SLD_MF_SPEED,
    IDC_CHK_MF_HW_CURSOR,
    IDC_CHK_MF_RAWINPUT,
    IDC_BTN_ADVANCED,

    // Tab 2: Plugins
    IDC_LV_PLUGINS = 1300,
    IDC_LBL_PLUG_STATUS,
    IDC_BTN_PLUG_CONFIG,
    IDC_BTN_PLUG_OPEN,
    IDC_BTN_PLUG_REFRESH,

    // Tab 3: Launcher
    IDC_LBL_THEME = 1400,
    IDC_CMB_THEME,
    IDC_LBL_UILANG,
    IDC_CMB_UILANG,
    IDC_BTN_RESET,
    IDC_LBL_ABOUT_DESC,
    IDC_BTN_OPEN_GAMEDIR,
    IDC_BTN_OPEN_LOG,

    // Plugin context menu commands
    IDM_PLUG_CONFIG = 2101,
    IDM_PLUG_TOGGLE,
    IDM_PLUG_OPEN_INI,
    IDM_PLUG_REVEAL,
};

struct AppState {
    HWND        hWnd         = nullptr;
    HWND        hTip         = nullptr;
    HFONT       hFont        = nullptr;
    HFONT       hBoldFont    = nullptr;
    HFONT       hTitleFont   = nullptr;
    HFONT       hSmallFont   = nullptr;
    HBITMAP     hBanner      = nullptr;
    HICON       hIconBig     = nullptr;
    HICON       hIconSmall   = nullptr;

    wchar_t     exeDir[MAX_PATH]{};
    wchar_t     iniPath[MAX_PATH]{};
    wchar_t     localCfgPath[MAX_PATH]{};

    PatchConfig        cfg{};
    LocalCfg::Settings localCfg{};

    bool        isRu         = false;
    bool        isDark       = true;
    int         activeTab    = 0;
    int         hoverTab     = -1;

    bool        syncingUi    = false;
    bool        syncingSpeed = false;
    bool        populatingPlugins = false;

    // Initial file snapshots for Cancel (revert all changes made in this session)
    bool        hadOrigIni      = false;
    std::string origIniBytes;
    bool        hadOrigLocalCfg = false;
    std::string origLocalCfgBytes;

    // Preserved user preferences across mutually exclusive toggles
    bool        savedDxgiFlip      = false;
    bool        savedSmoothCursor  = true;
    bool        savedSmoothPredict = false;
    bool        wasFullscreen      = false;
    bool        wasPredAvail       = true;

    std::vector<LocalCfg::Resolution> resolutions;
    std::vector<int>                  refreshRates;
    std::vector<LocalCfg::LangEntry>  gameLangs;
    std::vector<int>                  fpsPresetValues;
    std::vector<std::wstring>         pluginPaths;

    std::wstring pendingCfgDisplay;
    std::wstring pendingCfgPath;

    // Layout rects (in client pixels)
    int  clientW = 0;
    int  clientH = 0;
    RECT headerRect{};
    RECT bannerRect{};
    RECT tabRects[kTabCount]{};
    RECT tabStripRect{};
    RECT footerLineRect{};

    // Tab card rects
    RECT t0CardDisplay{};
    RECT t0CardLaunch{};
    RECT t1CardGraphics{};
    RECT t1CardMouse{};
    RECT t2ListFrame{};
    RECT t3CardAppearance{};
    RECT t3CardAbout{};

    // Controls grouped per tab for instant show/hide
    std::vector<HWND> tabCtrls[kTabCount];
    std::vector<HWND> allCombos;
    std::vector<HWND> allEdits;
    std::vector<HWND> cardStatics; // STATIC controls sitting on a card background
    std::vector<HWND> winStatics;  // STATIC controls sitting on window background
    HIMAGELIST        hLvChecks = nullptr;
};

AppState g_app;

int S(int px) { return Theme::Get().S(px); }

void SetChk(int id, bool v) {
    CheckDlgButton(g_app.hWnd, id, v ? BST_CHECKED : BST_UNCHECKED);
}

bool GetChk(int id) {
    return IsDlgButtonChecked(g_app.hWnd, id) == BST_CHECKED;
}

void FormatSpeedText(float speed, wchar_t* out, size_t cap) {
    int hundredths = static_cast<int>(speed * 100.0f + 0.5f);
    if (hundredths < 5) hundredths = 5;
    if (hundredths > 2000) hundredths = 2000;
    swprintf_s(out, cap, L"%d.%02d", hundredths / 100, hundredths % 100);
}

void SetTooltipForCtrl(HWND hCtrl, const wchar_t* text) {
    if (!g_app.hTip || !hCtrl) return;
    TOOLINFOW ti{};
    ti.cbSize = sizeof(ti);
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd   = g_app.hWnd;
    ti.uId    = reinterpret_cast<UINT_PTR>(hCtrl);
    SendMessageW(g_app.hTip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    if (text && text[0]) {
        ti.lpszText = const_cast<wchar_t*>(text);
        SendMessageW(g_app.hTip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    }
}

void SetTooltipById(int id, const wchar_t* text) {
    SetTooltipForCtrl(GetDlgItem(g_app.hWnd, id), text);
}

bool ReadFileBytes(const wchar_t* path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(h, nullptr);
    if (sz == INVALID_FILE_SIZE || sz > 2 * 1024 * 1024) { CloseHandle(h); return false; }
    out.resize(sz);
    DWORD rd = 0;
    BOOL ok = (sz == 0) ? TRUE : ReadFile(h, &out[0], sz, &rd, nullptr);
    CloseHandle(h);
    if (!ok) { out.clear(); return false; }
    out.resize(rd);
    return true;
}

void RestoreOrDeleteFile(const wchar_t* path, bool existed, const std::string& bytes) {
    if (!existed) {
        DeleteFileW(path);
        return;
    }
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    if (!bytes.empty()) {
        WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wr, nullptr);
    }
    CloseHandle(h);
}

void CancelAndExit() {
    RestoreOrDeleteFile(g_app.iniPath, g_app.hadOrigIni, g_app.origIniBytes);
    RestoreOrDeleteFile(g_app.localCfgPath, g_app.hadOrigLocalCfg, g_app.origLocalCfgBytes);
    DestroyWindow(g_app.hWnd);
}

void AutoSave() {
    if (g_app.syncingUi) return;
    Config::Clamp(g_app.cfg);
    Config::Save(g_app.iniPath, g_app.cfg);
    LocalCfg::Save(g_app.localCfgPath, g_app.localCfg);
}

void PopulateResolutionsCombo() {
    HWND hCmb = GetDlgItem(g_app.hWnd, IDC_CMB_RES);
    if (!hCmb) return;
    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
    g_app.resolutions = LocalCfg::EnumResolutions();

    // Ensure saved resolution is present even if custom
    bool found = false;
    for (const auto& r : g_app.resolutions) {
        if (r.w == g_app.localCfg.width && r.h == g_app.localCfg.height) { found = true; break; }
    }
    if (!found && g_app.localCfg.width >= 640 && g_app.localCfg.height >= 480) {
        g_app.resolutions.push_back({ g_app.localCfg.width, g_app.localCfg.height });
    }

    int sel = 0;
    for (size_t i = 0; i < g_app.resolutions.size(); ++i) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%d × %d", g_app.resolutions[i].w, g_app.resolutions[i].h);
        SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
        if (g_app.resolutions[i].w == g_app.localCfg.width &&
            g_app.resolutions[i].h == g_app.localCfg.height)
        {
            sel = static_cast<int>(i);
        }
    }
    SendMessageW(hCmb, CB_SETCURSEL, sel, 0);
}

void PopulateRefreshCombo() {
    HWND hCmb = GetDlgItem(g_app.hWnd, IDC_CMB_REFRESH);
    if (!hCmb) return;
    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
    g_app.refreshRates = LocalCfg::EnumRefreshRates(g_app.localCfg.width, g_app.localCfg.height);

    int sel = static_cast<int>(g_app.refreshRates.size()) - 1;
    for (size_t i = 0; i < g_app.refreshRates.size(); ++i) {
        wchar_t buf[32]{};
        swprintf_s(buf, g_app.isRu ? L"%d Гц" : L"%d Hz", g_app.refreshRates[i]);
        SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
        if (g_app.refreshRates[i] == g_app.localCfg.refresh) {
            sel = static_cast<int>(i);
        }
    }
    if (sel >= 0 && sel < static_cast<int>(g_app.refreshRates.size())) {
        SendMessageW(hCmb, CB_SETCURSEL, sel, 0);
        g_app.localCfg.refresh = g_app.refreshRates[static_cast<size_t>(sel)];
    }
}

void PopulateShadowsCombo() {
    HWND hCmb = GetDlgItem(g_app.hWnd, IDC_CMB_SHADOWS);
    if (!hCmb) return;
    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
    static const int kVals[4] = { 1024, 2048, 4096, 8192 };
    int sel = 2;
    for (int i = 0; i < 4; ++i) {
        wchar_t buf[16]{};
        swprintf_s(buf, L"%d", kVals[i]);
        SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf));
        if (g_app.localCfg.shadowMap == kVals[i]) sel = i;
    }
    SendMessageW(hCmb, CB_SETCURSEL, sel, 0);
}

void PopulateAaCombo() {
    HWND hCmb = GetDlgItem(g_app.hWnd, IDC_CMB_AA);
    if (!hCmb) return;
    const auto& d = Strings::Get(g_app.isRu);
    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.aaOff));
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.aaFxaa));
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.aa2x2));
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.aa3x3));
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.aa4x4));
    SendMessageW(hCmb, CB_SETCURSEL, static_cast<int>(g_app.localCfg.aaMode), 0);
}

void PopulateScreenModeCombo() {
    HWND hCmb = GetDlgItem(g_app.hWnd, IDC_CMB_SCREENMODE);
    if (!hCmb) return;
    const auto& d = Strings::Get(g_app.isRu);
    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.modeBorderless));
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.modeWindowed));
    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.modeFullscreen));
    int sel = g_app.localCfg.fullscreen ? 2 : (g_app.cfg.borderless ? 0 : 1);
    SendMessageW(hCmb, CB_SETCURSEL, sel, 0);
}

void PopulateMaxFpsCombo() {
    HWND hCmb = GetDlgItem(g_app.hWnd, IDC_CMB_MAXFPS);
    if (!hCmb) return;
    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
    g_app.fpsPresetValues.clear();

    int monHz = LocalCfg::GetCurrentMonitorRefresh();
    auto addUnique = [&](int val, const std::wstring& lbl) {
        if (std::find(g_app.fpsPresetValues.begin(), g_app.fpsPresetValues.end(), val) != g_app.fpsPresetValues.end()) {
            return;
        }
        g_app.fpsPresetValues.push_back(val);
        SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl.c_str()));
    };

    addUnique(0, g_app.isRu ? L"0 (без лимита)" : L"0 (Uncapped)");
    if (monHz >= 50) {
        wchar_t buf[96]{};
        int vrr = monHz - 3;
        if (vrr >= 30) {
            swprintf_s(buf, g_app.isRu ? L"%d FPS (VRR / G-Sync, %d Гц)" : L"%d FPS (VRR / G-Sync, %d Hz)", vrr, monHz);
            addUnique(vrr, buf);
        }
        swprintf_s(buf, g_app.isRu ? L"%d FPS (экран %d Гц)" : L"%d FPS (monitor %d Hz)", monHz, monHz);
        addUnique(monHz, buf);
    }
    static const int kStd[] = { 60, 75, 120, 144, 165, 180, 240 };
    for (int f : kStd) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%d FPS", f);
        addUnique(f, buf);
    }

    int matched = -1;
    for (size_t i = 0; i < g_app.fpsPresetValues.size(); ++i) {
        if (g_app.fpsPresetValues[i] == g_app.cfg.maxFps) {
            matched = static_cast<int>(i);
            break;
        }
    }
    if (matched >= 0) {
        SendMessageW(hCmb, CB_SETCURSEL, matched, 0);
    } else {
        wchar_t num[16]{};
        swprintf_s(num, L"%d", g_app.cfg.maxFps);
        SetWindowTextW(hCmb, num);
    }
}

void PopulateGameLangCombo() {
    HWND hCmb = GetDlgItem(g_app.hWnd, IDC_CMB_GAMELANG);
    if (!hCmb) return;
    const auto& d = Strings::Get(g_app.isRu);
    SendMessageW(hCmb, CB_RESETCONTENT, 0, 0);
    g_app.gameLangs = LocalCfg::EnumGameLanguages(g_app.exeDir);

    SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.gameLangDefault));
    int sel = 0;
    for (size_t i = 0; i < g_app.gameLangs.size(); ++i) {
        const wchar_t* lbl = g_app.isRu ? g_app.gameLangs[i].labelRu.c_str()
                                        : g_app.gameLangs[i].labelEn.c_str();
        SendMessageW(hCmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl));
        if (!g_app.cfg.gameLanguage.empty() &&
            _wcsicmp(g_app.cfg.gameLanguage.c_str(), g_app.gameLangs[i].code.c_str()) == 0)
        {
            sel = static_cast<int>(i) + 1;
        }
    }
    SendMessageW(hCmb, CB_SETCURSEL, sel, 0);
}

void PopulateThemeAndUiLangCombos() {
    const auto& d = Strings::Get(g_app.isRu);

    if (HWND hTheme = GetDlgItem(g_app.hWnd, IDC_CMB_THEME)) {
        SendMessageW(hTheme, CB_RESETCONTENT, 0, 0);
        SendMessageW(hTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.themeAuto));
        SendMessageW(hTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.themeDark));
        SendMessageW(hTheme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.themeLight));
        int sel = 0;
        if (_wcsicmp(g_app.cfg.launcherTheme.c_str(), L"dark") == 0) sel = 1;
        else if (_wcsicmp(g_app.cfg.launcherTheme.c_str(), L"light") == 0) sel = 2;
        SendMessageW(hTheme, CB_SETCURSEL, sel, 0);
    }

    if (HWND hLang = GetDlgItem(g_app.hWnd, IDC_CMB_UILANG)) {
        SendMessageW(hLang, CB_RESETCONTENT, 0, 0);
        SendMessageW(hLang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.uiLangAuto));
        SendMessageW(hLang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.uiLangRu));
        SendMessageW(hLang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d.uiLangEn));
        int sel = 0;
        if (_wcsicmp(g_app.cfg.launcherLanguage.c_str(), L"ru") == 0) sel = 1;
        else if (_wcsicmp(g_app.cfg.launcherLanguage.c_str(), L"en") == 0) sel = 2;
        SendMessageW(hLang, CB_SETCURSEL, sel, 0);
    }
}

void UpdateDependentStates(bool isInitial = false) {
    bool isFull = g_app.localCfg.fullscreen;
    HWND hDxgi  = GetDlgItem(g_app.hWnd, IDC_CHK_DXGI_FLIP);

    if (isInitial) {
        g_app.wasFullscreen = isFull;
        if (isFull) {
            SetChk(IDC_CHK_DXGI_FLIP, false);
            if (hDxgi) EnableWindow(hDxgi, FALSE);
        } else {
            SetChk(IDC_CHK_DXGI_FLIP, g_app.savedDxgiFlip);
            if (hDxgi) EnableWindow(hDxgi, TRUE);
        }
    } else {
        if (isFull && !g_app.wasFullscreen) {
            g_app.savedDxgiFlip = GetChk(IDC_CHK_DXGI_FLIP);
            SetChk(IDC_CHK_DXGI_FLIP, false);
            if (hDxgi) EnableWindow(hDxgi, FALSE);
        } else if (!isFull && g_app.wasFullscreen) {
            if (hDxgi) EnableWindow(hDxgi, TRUE);
            SetChk(IDC_CHK_DXGI_FLIP, g_app.savedDxgiFlip);
        }
        g_app.wasFullscreen = isFull;
    }

    bool mfOn      = g_app.cfg.mouseFixEnabled;
    bool hwCursor  = mfOn && g_app.cfg.hardwareMenuCursor;
    bool fixScale  = mfOn && g_app.cfg.fixScale;
    bool matchSens = mfOn && g_app.cfg.matchSensitivity;

    BOOL speedOn = (fixScale && (!hwCursor || matchSens)) ? TRUE : FALSE;
    if (HWND h = GetDlgItem(g_app.hWnd, IDC_LBL_MF_SPEED)) EnableWindow(h, speedOn);
    if (HWND h = GetDlgItem(g_app.hWnd, IDC_EDT_MF_SPEED)) EnableWindow(h, speedOn);
    if (HWND h = GetDlgItem(g_app.hWnd, IDC_SLD_MF_SPEED)) EnableWindow(h, speedOn);
    if (HWND h = GetDlgItem(g_app.hWnd, IDC_CHK_MF_HW_CURSOR)) EnableWindow(h, mfOn ? TRUE : FALSE);
    if (HWND h = GetDlgItem(g_app.hWnd, IDC_CHK_MF_RAWINPUT))  EnableWindow(h, mfOn ? TRUE : FALSE);

    bool predAvail = g_app.cfg.smoothCamera && mfOn && g_app.cfg.rawInputCamera;
    HWND hPred = GetDlgItem(g_app.hWnd, IDC_CHK_SMOOTH_PRED);
    if (isInitial) {
        g_app.wasPredAvail = predAvail;
        if (predAvail) {
            if (hPred) EnableWindow(hPred, TRUE);
            SetChk(IDC_CHK_SMOOTH_PRED, g_app.savedSmoothPredict);
        } else {
            SetChk(IDC_CHK_SMOOTH_PRED, false);
            if (hPred) EnableWindow(hPred, FALSE);
        }
    } else {
        if (!predAvail && g_app.wasPredAvail) {
            g_app.savedSmoothPredict = GetChk(IDC_CHK_SMOOTH_PRED);
            SetChk(IDC_CHK_SMOOTH_PRED, false);
            if (hPred) EnableWindow(hPred, FALSE);
        } else if (predAvail && !g_app.wasPredAvail) {
            if (hPred) EnableWindow(hPred, TRUE);
            SetChk(IDC_CHK_SMOOTH_PRED, g_app.savedSmoothPredict);
        } else if (hPred) {
            EnableWindow(hPred, predAvail ? TRUE : FALSE);
        }
        g_app.wasPredAvail = predAvail;
    }
}

void UpdatePluginButtonsAndStatus() {
    HWND hLv  = GetDlgItem(g_app.hWnd, IDC_LV_PLUGINS);
    HWND hLbl = GetDlgItem(g_app.hWnd, IDC_LBL_PLUG_STATUS);
    HWND hBtn = GetDlgItem(g_app.hWnd, IDC_BTN_PLUG_CONFIG);
    if (!hLv || !hLbl) return;

    const auto& d = Strings::Get(g_app.isRu);
    int total = static_cast<int>(g_app.pluginPaths.size());
    if (total == 0) {
        SetWindowTextW(hLbl, d.pluginsEmpty);
        if (hBtn) EnableWindow(hBtn, FALSE);
        return;
    }

    int enabled = 0;
    for (int i = 0; i < total; ++i) {
        if (ListView_GetCheckState(hLv, i)) ++enabled;
    }
    wchar_t buf[160]{};
    if (g_app.isRu) {
        swprintf_s(buf, L"Активно: %d из %d  ·  %s", enabled, total, d.pluginsHint);
    } else {
        swprintf_s(buf, L"Enabled: %d of %d  ·  %s", enabled, total, d.pluginsHint);
    }
    SetWindowTextW(hLbl, buf);

    int sel = ListView_GetNextItem(hLv, -1, LVNI_SELECTED);
    bool hasCfg = false;
    if (sel >= 0 && sel < total) {
        hasCfg = !PluginConfigDlg::FindConfigFile(g_app.exeDir, g_app.pluginPaths[static_cast<size_t>(sel)].c_str()).empty();
    }
    if (hBtn) EnableWindow(hBtn, hasCfg ? TRUE : FALSE);
}

void PopulatePluginsList() {
    HWND hLv = GetDlgItem(g_app.hWnd, IDC_LV_PLUGINS);
    if (!hLv) return;

    g_app.populatingPlugins = true;
    ListView_DeleteAllItems(hLv);
    g_app.pluginPaths = Config::ScanPlugins(g_app.exeDir);

    for (int i = 0; i < static_cast<int>(g_app.pluginPaths.size()); ++i) {
        const std::wstring& rel = g_app.pluginPaths[static_cast<size_t>(i)];
        std::wstring display = rel;
        if (display.size() > 8 && _wcsnicmp(display.c_str(), L"plugins\\", 8) == 0) {
            display = display.substr(8);
        }
        std::wstring cfgPath = PluginConfigDlg::FindConfigFile(g_app.exeDir, rel.c_str());
        if (!cfgPath.empty()) {
            display += g_app.isRu ? L"   [есть .ini]" : L"   [has .ini]";
        }

        LVITEMW lvi{};
        lvi.mask    = LVIF_TEXT;
        lvi.iItem   = i;
        lvi.pszText = const_cast<wchar_t*>(display.c_str());
        ListView_InsertItem(hLv, &lvi);
        ListView_SetCheckState(hLv, i, Config::IsPluginEnabled(g_app.cfg, rel.c_str()) ? TRUE : FALSE);
    }

    if (!g_app.pluginPaths.empty()) {
        ListView_SetItemState(hLv, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    g_app.populatingPlugins = false;
    UpdatePluginButtonsAndStatus();
}

void ApplyConfigToUi() {
    g_app.syncingUi = true;

    PopulateResolutionsCombo();
    PopulateRefreshCombo();
    PopulateShadowsCombo();
    PopulateAaCombo();
    PopulateScreenModeCombo();
    PopulateMaxFpsCombo();
    PopulateGameLangCombo();
    PopulateThemeAndUiLangCombos();

    SetChk(IDC_CHK_NOMOVIES,      g_app.localCfg.noMovies);
    SetChk(IDC_CHK_NOSOUND,       g_app.localCfg.noSound);
    SetChk(IDC_CHK_NOATTRACT,     g_app.localCfg.noAttract);

    SetChk(IDC_CHK_DISABLE_VSYNC, g_app.cfg.disableVSync);
    SetChk(IDC_CHK_SMOOTH_CAM,    g_app.cfg.smoothCamera);
    SetChk(IDC_CHK_SMOOTH_PRED,   g_app.cfg.smoothCameraPredict);
    SetChk(IDC_CHK_BG_MUTE,       g_app.cfg.muteInBackground);
    SetChk(IDC_CHK_DXGI_FLIP,     g_app.cfg.dxgiFlipPresent);
    SetChk(IDC_CHK_ULTRAWIDE,     g_app.cfg.hudAspectRatioFix || g_app.cfg.disableLetterbox);

    SetChk(IDC_CHK_MF_ENABLE,     g_app.cfg.mouseFixEnabled);
    SetChk(IDC_CHK_MF_HW_CURSOR,  g_app.cfg.hardwareMenuCursor);
    SetChk(IDC_CHK_MF_RAWINPUT,   g_app.cfg.rawInputCamera);

    g_app.syncingSpeed = true;
    wchar_t spdBuf[32]{};
    FormatSpeedText(g_app.cfg.speed, spdBuf, 32);
    SetDlgItemTextW(g_app.hWnd, IDC_EDT_MF_SPEED, spdBuf);
    if (HWND hSld = GetDlgItem(g_app.hWnd, IDC_SLD_MF_SPEED)) {
        int pos = static_cast<int>(g_app.cfg.speed * 100.0f + 0.5f);
        if (pos < 10) pos = 10;
        if (pos > 400) pos = 400;
        SendMessageW(hSld, TBM_SETPOS, TRUE, pos);
    }
    g_app.syncingSpeed = false;

    g_app.savedDxgiFlip      = g_app.cfg.dxgiFlipPresent;
    g_app.savedSmoothCursor  = g_app.cfg.smoothCursor;
    g_app.savedSmoothPredict = g_app.cfg.smoothCameraPredict;
    UpdateDependentStates(true);
    PopulatePluginsList();

    g_app.syncingUi = false;
    InvalidateRect(g_app.hWnd, nullptr, TRUE);
}

void ApplyLanguageStrings() {
    const auto& d = Strings::Get(g_app.isRu);
    SetWindowTextW(g_app.hWnd, d.winTitle);

    SetDlgItemTextW(g_app.hWnd, IDC_BTN_PLAY,          d.btnPlay);
    SetDlgItemTextW(g_app.hWnd, IDC_BTN_CANCEL,        d.btnCancel);
    SetTooltipById(IDC_BTN_CANCEL,                     d.tipBtnCancel);

    SetDlgItemTextW(g_app.hWnd, IDC_LBL_RES,           d.lblResolution);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_REFRESH,       d.lblRefresh);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_SHADOWS,       d.lblShadows);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_AA,            d.lblAA);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_SCREENMODE,    d.lblScreenMode);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_MAXFPS,        d.lblMaxFps);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_GAMELANG,      d.lblGameLang);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_NOMOVIES,      d.chkNoMovies);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_NOSOUND,       d.chkNoSound);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_NOATTRACT,     d.chkNoAttract);

    SetDlgItemTextW(g_app.hWnd, IDC_CHK_DISABLE_VSYNC, d.chkDisableVsync);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_SMOOTH_CAM,    d.chkSmoothCam);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_SMOOTH_PRED,   d.chkSmoothPred);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_BG_MUTE,       d.chkBgMute);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_DXGI_FLIP,     d.chkDxgiFlip);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_ULTRAWIDE,     d.chkUltraWide);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_MF_ENABLE,     d.chkMouseEnable);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_MF_SPEED,      d.lblMouseSpeed);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_MF_HW_CURSOR,  d.chkHwCursor);
    SetDlgItemTextW(g_app.hWnd, IDC_CHK_MF_RAWINPUT,   d.chkRawInput);
    SetDlgItemTextW(g_app.hWnd, IDC_BTN_ADVANCED,      d.btnAdvanced);

    SetDlgItemTextW(g_app.hWnd, IDC_BTN_PLUG_CONFIG,   d.btnPlugConfig);
    SetDlgItemTextW(g_app.hWnd, IDC_BTN_PLUG_OPEN,     d.btnPlugOpen);
    SetDlgItemTextW(g_app.hWnd, IDC_BTN_PLUG_REFRESH,  d.btnPlugRefresh);

    SetDlgItemTextW(g_app.hWnd, IDC_LBL_THEME,         d.lblTheme);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_UILANG,        d.lblUiLang);
    SetDlgItemTextW(g_app.hWnd, IDC_BTN_RESET,         d.btnResetDefaults);
    SetDlgItemTextW(g_app.hWnd, IDC_LBL_ABOUT_DESC,    d.aboutDesc);
    SetDlgItemTextW(g_app.hWnd, IDC_BTN_OPEN_GAMEDIR,  d.btnOpenGameDir);
    SetDlgItemTextW(g_app.hWnd, IDC_BTN_OPEN_LOG,      d.btnOpenLog);

    // Tooltips
    SetTooltipById(IDC_CMB_SHADOWS,       d.tipShadows);
    SetTooltipById(IDC_CMB_SCREENMODE,    d.tipScreenMode);
    SetTooltipById(IDC_CMB_MAXFPS,        d.tipMaxFps);
    SetTooltipById(IDC_CMB_GAMELANG,      d.tipGameLang);
    SetTooltipById(IDC_CHK_NOMOVIES,      d.tipNoMovies);
    SetTooltipById(IDC_CHK_NOSOUND,       d.tipNoSound);
    SetTooltipById(IDC_CHK_NOATTRACT,     d.tipNoAttract);
    SetTooltipById(IDC_CHK_DISABLE_VSYNC, d.tipDisableVsync);
    SetTooltipById(IDC_CHK_SMOOTH_CAM,    d.tipSmoothCam);
    SetTooltipById(IDC_CHK_SMOOTH_PRED,   d.tipSmoothPred);
    SetTooltipById(IDC_CHK_BG_MUTE,       d.tipBgMute);
    SetTooltipById(IDC_CHK_DXGI_FLIP,     d.tipDxgiFlip);
    SetTooltipById(IDC_CHK_ULTRAWIDE,     d.tipUltraWide);
    SetTooltipById(IDC_CHK_MF_ENABLE,     d.tipMouseEnable);
    SetTooltipById(IDC_EDT_MF_SPEED,      d.tipMouseSpeed);
    SetTooltipById(IDC_SLD_MF_SPEED,      d.tipMouseSpeed);
    SetTooltipById(IDC_CHK_MF_HW_CURSOR,  d.tipHwCursor);
    SetTooltipById(IDC_CHK_MF_RAWINPUT,   d.tipRawInput);
    SetTooltipById(IDC_BTN_ADVANCED,      d.tipAdvanced);

    // Refresh language-sensitive combo items & plugin list without triggering auto-save
    bool prevSync = g_app.syncingUi;
    g_app.syncingUi = true;
    PopulateRefreshCombo();
    PopulateAaCombo();
    PopulateScreenModeCombo();
    PopulateMaxFpsCombo();
    PopulateGameLangCombo();
    PopulateThemeAndUiLangCombos();
    PopulatePluginsList();
    g_app.syncingUi = prevSync;

    RedrawWindow(g_app.hWnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

void ApplyLiveTheme(bool dark) {
    g_app.isDark = dark;
    Theme::SetProcessDarkMode(dark);
    Theme::Get().Apply(dark);
    Theme::ApplyWindowFrameTheme(g_app.hWnd, dark);
    Theme::ApplyTooltipTheme(g_app.hTip, dark);

    for (HWND h : g_app.allCombos) Theme::ApplyComboTheme(h, dark);
    for (HWND h : g_app.allEdits)  Theme::ApplyEditTheme(h, dark);
    if (HWND hLv = GetDlgItem(g_app.hWnd, IDC_LV_PLUGINS)) {
        Theme::ApplyListViewTheme(hLv, dark);
        // Build themed 16x16 (DPI-scaled) checkbox state icons for ListView
        int sz = S(16);
        HIMAGELIST himl = ImageList_Create(sz, sz, ILC_COLOR32 | ILC_MASK, 2, 0);
        if (himl) {
            const auto& p = Theme::Get().pal;
            HDC scr = GetDC(nullptr);
            for (int checked = 0; checked < 2; ++checked) {
                HDC mem = CreateCompatibleDC(scr);
                HBITMAP bmp = CreateCompatibleBitmap(scr, sz, sz);
                HGDIOBJ oldB = SelectObject(mem, bmp);
                RECT r = { 0, 0, sz, sz };
                HBRUSH bg = CreateSolidBrush(p.controlBg);
                FillRect(mem, &r, bg);
                DeleteObject(bg);

                RECT box = { S(1), S(1), sz - S(1), sz - S(1) };
                if (checked) {
                    Theme::FillRoundRect(mem, box, S(4), p.accentCheck, p.accentCheck, 1);
                    int pw = std::max(2, S(2));
                    HPEN cp = CreatePen(PS_SOLID, pw, RGB(255, 255, 255));
                    HGDIOBJ op = SelectObject(mem, cp);
                    int bw = box.right - box.left;
                    MoveToEx(mem, box.left + bw * 22 / 100, box.top + bw * 52 / 100, nullptr);
                    LineTo(mem,   box.left + bw * 44 / 100, box.top + bw * 73 / 100);
                    LineTo(mem,   box.left + bw * 78 / 100, box.top + bw * 30 / 100);
                    SelectObject(mem, op);
                    DeleteObject(cp);
                } else {
                    Theme::FillRoundRect(mem, box, S(4), p.cardBg, p.border, 1);
                }

                SelectObject(mem, oldB);
                DeleteDC(mem);
                ImageList_Add(himl, bmp, nullptr);
                DeleteObject(bmp);
            }
            ReleaseDC(nullptr, scr);
            HIMAGELIST old = ListView_SetImageList(hLv, himl, LVSIL_STATE);
            if (g_app.hLvChecks && g_app.hLvChecks == old) {
                ImageList_Destroy(g_app.hLvChecks);
            }
            g_app.hLvChecks = himl;
        }
    }

    RedrawWindow(g_app.hWnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

void SwitchTab(int idx) {
    if (idx < 0 || idx >= kTabCount) return;
    g_app.activeTab = idx;
    for (int t = 0; t < kTabCount; ++t) {
        int cmd = (t == idx) ? SW_SHOW : SW_HIDE;
        for (HWND h : g_app.tabCtrls[t]) {
            ShowWindow(h, cmd);
        }
    }
    if (idx == 0) {
        if (HWND hFps = GetDlgItem(g_app.hWnd, IDC_CMB_MAXFPS)) {
            SendMessageW(hFps, CB_SETEDITSEL, 0, MAKELPARAM(-1, 0));
        }
    }
    RedrawWindow(g_app.hWnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

void OpenPluginConfigForIndex(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_app.pluginPaths.size())) return;
    const std::wstring& rel = g_app.pluginPaths[static_cast<size_t>(idx)];
    std::wstring cfgPath = PluginConfigDlg::FindConfigFile(g_app.exeDir, rel.c_str());
    if (cfgPath.empty()) return;

    std::wstring display = rel;
    if (display.size() > 8 && _wcsnicmp(display.c_str(), L"plugins\\", 8) == 0) {
        display = display.substr(8);
    }
    g_app.pendingCfgDisplay = display;
    g_app.pendingCfgPath    = cfgPath;
    PostMessageW(g_app.hWnd, WM_APP_OPEN_PLUG_CFG, 0, 0);
}

void ShowPluginContextMenu(int idx, POINT screenPt) {
    if (idx < 0 || idx >= static_cast<int>(g_app.pluginPaths.size())) return;
    HWND hLv = GetDlgItem(g_app.hWnd, IDC_LV_PLUGINS);
    if (!hLv) return;

    const auto& d = Strings::Get(g_app.isRu);
    const std::wstring& rel = g_app.pluginPaths[static_cast<size_t>(idx)];
    std::wstring cfgPath = PluginConfigDlg::FindConfigFile(g_app.exeDir, rel.c_str());
    bool hasCfg  = !cfgPath.empty();
    bool enabled = ListView_GetCheckState(hLv, idx) != FALSE;

    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    AppendMenuW(hMenu, MF_STRING | (hasCfg ? 0 : MF_GRAYED), IDM_PLUG_CONFIG,
                hasCfg ? d.menuPlugConfig : d.menuPlugNoIni);
    if (hasCfg) SetMenuDefaultItem(hMenu, IDM_PLUG_CONFIG, FALSE);
    AppendMenuW(hMenu, MF_STRING, IDM_PLUG_TOGGLE, enabled ? d.menuPlugDisable : d.menuPlugEnable);
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING | (hasCfg ? 0 : MF_GRAYED), IDM_PLUG_OPEN_INI, d.menuPlugOpenIni);
    AppendMenuW(hMenu, MF_STRING, IDM_PLUG_REVEAL, d.menuPlugReveal);

    int cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                             screenPt.x, screenPt.y, 0, g_app.hWnd, nullptr);
    DestroyMenu(hMenu);

    if (cmd == IDM_PLUG_CONFIG && hasCfg) {
        OpenPluginConfigForIndex(idx);
    } else if (cmd == IDM_PLUG_TOGGLE) {
        ListView_SetCheckState(hLv, idx, !enabled);
    } else if (cmd == IDM_PLUG_OPEN_INI && hasCfg) {
        ShellExecuteW(g_app.hWnd, L"open", cfgPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == IDM_PLUG_REVEAL) {
        std::wstring full = std::wstring(g_app.exeDir) + rel;
        std::wstring args = L"/select,\"" + full + L"\"";
        ShellExecuteW(g_app.hWnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

void LaunchGameAndExit() {
    // Ensure latest state is persisted before spawning WormsMayhem.exe
    g_app.syncingUi = false;
    AutoSave();

    std::wstring gameExe = std::wstring(g_app.exeDir) + L"WormsMayhem.exe";
    std::wstring cmdLine = L"\"" + gameExe + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    BOOL ok = CreateProcessW(
        gameExe.c_str(),
        cmdBuf.data(),
        nullptr, nullptr, FALSE, 0, nullptr,
        g_app.exeDir,
        &si, &pi);

    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        DestroyWindow(g_app.hWnd);
    } else {
        const auto& d = Strings::Get(g_app.isRu);
        MessageBoxW(g_app.hWnd, d.errLaunchBody, d.errLaunchTitle, MB_OK | MB_ICONERROR);
    }
}

void PaintHeaderAndTabs(HDC hdc) {
    const auto& th = Theme::Get();
    const auto& p  = th.pal;
    const auto& d  = Strings::Get(g_app.isRu);

    // Header background + subtle bottom divider
    FillRect(hdc, &g_app.headerRect, th.brHeader);
    HPEN divPen = CreatePen(PS_SOLID, 1, p.divider);
    HGDIOBJ oldP = SelectObject(hdc, divPen);
    MoveToEx(hdc, 0, g_app.headerRect.bottom - 1, nullptr);
    LineTo(hdc, g_app.clientW, g_app.headerRect.bottom - 1);
    SelectObject(hdc, oldP);
    DeleteObject(divPen);

    // Banner bitmap (preserved exact 291:160 aspect ratio with HALFTONE scaling)
    if (g_app.hBanner) {
        BITMAP bm{};
        GetObjectW(g_app.hBanner, sizeof(bm), &bm);
        HDC mem = CreateCompatibleDC(hdc);
        HGDIOBJ oldB = SelectObject(mem, g_app.hBanner);
        int oldMode = SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, nullptr);
        StretchBlt(hdc,
                   g_app.bannerRect.left, g_app.bannerRect.top,
                   g_app.bannerRect.right - g_app.bannerRect.left,
                   g_app.bannerRect.bottom - g_app.bannerRect.top,
                   mem, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
        SetStretchBltMode(hdc, oldMode);
        SelectObject(mem, oldB);
        DeleteDC(mem);

        // Crisp 1px border around banner
        HPEN bp = CreatePen(PS_SOLID, 1, p.border);
        HGDIOBJ op = SelectObject(hdc, bp);
        HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, g_app.bannerRect.left - 1, g_app.bannerRect.top - 1,
                  g_app.bannerRect.right + 1, g_app.bannerRect.bottom + 1);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(bp);
    }

    // Header text on the right side of banner (clean, vertically centered, no duplicated info)
    int tx = g_app.bannerRect.right + S(18);
    int tr = g_app.clientW - S(14);
    int midY = (g_app.bannerRect.top + g_app.bannerRect.bottom) / 2;
    SetBkMode(hdc, TRANSPARENT);

    HGDIOBJ oldF = SelectObject(hdc, g_app.hTitleFont);
    SetTextColor(hdc, p.text);
    RECT rTitle = { tx, midY - S(28), tr, midY + S(2) };
    DrawTextW(hdc, d.headerTitle, -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(hdc, g_app.hBoldFont);
    SetTextColor(hdc, p.accentCheck);
    RECT rSub = { tx, midY + S(4), tr, midY + S(26) };
    DrawTextW(hdc, d.headerSub, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Tab strip
    const wchar_t* tabLabels[kTabCount] = { d.tabMain, d.tabPatchMouse, d.tabPlugins, d.tabLauncher };
    Theme::FillRoundRect(hdc, g_app.tabStripRect, S(6), p.tabInactiveBg, p.border, 1);

    for (int i = 0; i < kTabCount; ++i) {
        RECT trTab = g_app.tabRects[i];
        bool active = (i == g_app.activeTab);
        bool hover  = (i == g_app.hoverTab && !active);

        if (active) {
            RECT ar = trTab;
            InflateRect(&ar, -S(2), -S(2));
            Theme::FillRoundRect(hdc, ar, S(5), p.cardBg, p.border, 1);

            // Accent bottom indicator pill
            int indH = std::max(2, S(3));
            RECT ind = { ar.left + S(14), ar.bottom - indH - S(1), ar.right - S(14), ar.bottom - S(1) };
            Theme::FillRoundRect(hdc, ind, indH, p.accentCheck, p.accentCheck, 0);
        } else if (hover) {
            RECT hr = trTab;
            InflateRect(&hr, -S(2), -S(2));
            Theme::FillRoundRect(hdc, hr, S(5), p.controlHover, p.controlHover, 0);
        }

        SelectObject(hdc, active ? g_app.hBoldFont : g_app.hFont);
        SetTextColor(hdc, active ? p.text : (hover ? p.text : p.textMuted));
        DrawTextW(hdc, tabLabels[i], -1, &trTab, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    SelectObject(hdc, oldF);
}

void PaintActiveTabCards(HDC hdc) {
    const auto& d = Strings::Get(g_app.isRu);
    const auto& p = Theme::Get().pal;

    if (g_app.activeTab == 0) {
        Theme::DrawCard(hdc, g_app.t0CardDisplay, g_app.hBoldFont, d.cardDisplay);
        Theme::DrawCard(hdc, g_app.t0CardLaunch,  g_app.hBoldFont, d.cardLaunchOpts);
    } else if (g_app.activeTab == 1) {
        Theme::DrawCard(hdc, g_app.t1CardGraphics, g_app.hBoldFont, d.cardGraphics);
        Theme::DrawCard(hdc, g_app.t1CardMouse,    g_app.hBoldFont, d.cardMouse);
    } else if (g_app.activeTab == 2) {
        RECT fr = g_app.t2ListFrame;
        InflateRect(&fr, 1, 1);
        Theme::FillRoundRect(hdc, fr, S(6), p.controlBg, p.border, 1);
    } else if (g_app.activeTab == 3) {
        Theme::DrawCard(hdc, g_app.t3CardAppearance, g_app.hBoldFont, d.cardAppearance);
        Theme::DrawCard(hdc, g_app.t3CardAbout,      g_app.hBoldFont, d.cardAbout);
    }

    // Footer separator line
    HPEN fpen = CreatePen(PS_SOLID, 1, p.divider);
    HGDIOBJ oldP = SelectObject(hdc, fpen);
    MoveToEx(hdc, g_app.footerLineRect.left, g_app.footerLineRect.top, nullptr);
    LineTo(hdc, g_app.footerLineRect.right, g_app.footerLineRect.top);
    SelectObject(hdc, oldP);
    DeleteObject(fpen);
}

void CreateFonts() {
    auto mk = [&](int ptPx, int weight) -> HFONT {
        return CreateFontW(
            -S(ptPx), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    };
    g_app.hFont      = mk(14, FW_NORMAL);
    g_app.hBoldFont  = mk(14, FW_SEMIBOLD);
    g_app.hTitleFont = mk(20, FW_SEMIBOLD);
    g_app.hSmallFont = mk(12, FW_NORMAL);
}

void BuildControls(HWND hWnd) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    g_app.hWnd = hWnd;

    g_app.hTip = CreateWindowExW(
        WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        hWnd, nullptr, hInst, nullptr);
    if (g_app.hTip) {
        SetWindowPos(g_app.hTip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SendMessageW(g_app.hTip, TTM_SETMAXTIPWIDTH, 0, S(340));
    }

    int pad   = S(14);
    int innerW = g_app.clientW - pad * 2;

    // Header & Banner geometry
    g_app.headerRect = { 0, 0, g_app.clientW, S(124) };
    g_app.bannerRect = { pad, S(10), pad + S(189), S(10) + S(104) };

    // Tab strip geometry
    int tabTop = S(132);
    int tabH   = S(34);
    g_app.tabStripRect = { pad, tabTop, g_app.clientW - pad, tabTop + tabH };
    int tabW = innerW / kTabCount;
    for (int i = 0; i < kTabCount; ++i) {
        int lx = pad + i * tabW;
        int rx = (i == kTabCount - 1) ? (g_app.clientW - pad) : (lx + tabW);
        g_app.tabRects[i] = { lx, tabTop, rx, tabTop + tabH };
    }

    int contentTop = S(176);

    auto addCtrl = [&](int tab, HWND h) {
        if (h && tab >= 0 && tab < kTabCount) g_app.tabCtrls[tab].push_back(h);
        return h;
    };
    auto mkLabel = [&](int tab, int id, int x, int y, int w, int h, bool onCard, DWORD extraStyle = 0) {
        HWND ctrl = CreateWindowExW(
            0, L"STATIC", L"", WS_CHILD | SS_LEFT | SS_CENTERIMAGE | extraStyle,
            x, y, w, h, hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (ctrl) {
            SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
            if (onCard) g_app.cardStatics.push_back(ctrl);
            else        g_app.winStatics.push_back(ctrl);
        }
        return addCtrl(tab, ctrl);
    };
    auto mkCombo = [&](int tab, int id, int x, int y, int w, DWORD comboStyle) {
        HWND ctrl = CreateWindowExW(
            0, L"COMBOBOX", L"", WS_CHILD | comboStyle | WS_VSCROLL | WS_TABSTOP,
            x, y, w, S(240), hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (ctrl) {
            SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
            g_app.allCombos.push_back(ctrl);
        }
        return addCtrl(tab, ctrl);
    };
    auto mkCheck = [&](int tab, int id, int x, int y, int w, int h, bool onCard = true) {
        HWND ctrl = CreateWindowExW(
            0, L"BUTTON", L"", WS_CHILD | BS_AUTOCHECKBOX | WS_TABSTOP,
            x, y, w, h, hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (ctrl) {
            SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
            Theme::SubclassCheckbox(ctrl, onCard);
        }
        return addCtrl(tab, ctrl);
    };
    auto mkBtn = [&](int tab, int id, int x, int y, int w, int h, bool primary = false, bool onCard = false) {
        DWORD st = WS_CHILD | (primary ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON) | WS_TABSTOP;
        if (tab < 0) st |= WS_VISIBLE;
        HWND ctrl = CreateWindowExW(
            0, L"BUTTON", L"", st,
            x, y, w, h, hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (ctrl) {
            SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(primary ? g_app.hBoldFont : g_app.hFont), TRUE);
            Theme::SubclassButton(ctrl, primary, onCard);
        }
        return addCtrl(tab, ctrl);
    };

    // =========================================================================
    // TAB 0: General
    // =========================================================================
    int colGap = S(16);
    int cardPad = S(12);
    int colW = (innerW - cardPad * 2 - colGap) / 2;
    int col1X = pad + cardPad;
    int col2X = col1X + colW + colGap;
    int fullInW = innerW - cardPad * 2;

    g_app.t0CardDisplay = { pad, contentTop, g_app.clientW - pad, contentTop + S(248) };
    int rY = contentTop + S(38);
    int rowStep = S(50);
    int lblH = S(18);
    int cmbOff = S(20);

    mkLabel(0, IDC_LBL_RES,        col1X, rY, colW, lblH, true);
    mkCombo(0, IDC_CMB_RES,        col1X, rY + cmbOff, colW, CBS_DROPDOWNLIST);
    mkLabel(0, IDC_LBL_REFRESH,    col2X, rY, colW, lblH, true);
    mkCombo(0, IDC_CMB_REFRESH,    col2X, rY + cmbOff, colW, CBS_DROPDOWNLIST);

    rY += rowStep;
    mkLabel(0, IDC_LBL_SHADOWS,    col1X, rY, colW, lblH, true);
    mkCombo(0, IDC_CMB_SHADOWS,    col1X, rY + cmbOff, colW, CBS_DROPDOWNLIST);
    mkLabel(0, IDC_LBL_AA,         col2X, rY, colW, lblH, true);
    mkCombo(0, IDC_CMB_AA,         col2X, rY + cmbOff, colW, CBS_DROPDOWNLIST);

    rY += rowStep;
    mkLabel(0, IDC_LBL_SCREENMODE, col1X, rY, colW, lblH, true);
    mkCombo(0, IDC_CMB_SCREENMODE, col1X, rY + cmbOff, colW, CBS_DROPDOWNLIST);
    mkLabel(0, IDC_LBL_MAXFPS,     col2X, rY, colW, lblH, true);
    mkCombo(0, IDC_CMB_MAXFPS,     col2X, rY + cmbOff, colW, CBS_DROPDOWN | CBS_AUTOHSCROLL);

    rY += rowStep;
    mkLabel(0, IDC_LBL_GAMELANG,   col1X, rY, fullInW, lblH, true);
    mkCombo(0, IDC_CMB_GAMELANG,   col1X, rY + cmbOff, fullInW, CBS_DROPDOWNLIST);

    // Card 2: Launch Options
    int c2Top = g_app.t0CardDisplay.bottom + S(12);
    g_app.t0CardLaunch = { pad, c2Top, g_app.clientW - pad, c2Top + S(98) };
    mkCheck(0, IDC_CHK_NOMOVIES,  col1X, c2Top + S(38), colW, S(24), true);
    mkCheck(0, IDC_CHK_NOSOUND,   col2X, c2Top + S(38), colW, S(24), true);
    mkCheck(0, IDC_CHK_NOATTRACT, col1X, c2Top + S(66), fullInW, S(24), true);

    // =========================================================================
    // TAB 1: Patch & Mouse
    // =========================================================================
    int chkStep = S(24);
    g_app.t1CardGraphics = { pad, contentTop, g_app.clientW - pad, contentTop + S(186) };
    int gy = contentTop + S(36);
    mkCheck(1, IDC_CHK_DISABLE_VSYNC, col1X, gy, fullInW, S(22), true); gy += chkStep;
    mkCheck(1, IDC_CHK_SMOOTH_CAM,    col1X, gy, fullInW, S(22), true); gy += chkStep;
    mkCheck(1, IDC_CHK_SMOOTH_PRED,   col1X + S(22), gy, fullInW - S(22), S(22), true); gy += chkStep;
    mkCheck(1, IDC_CHK_BG_MUTE,       col1X, gy, fullInW, S(22), true); gy += chkStep;
    mkCheck(1, IDC_CHK_DXGI_FLIP,     col1X, gy, fullInW, S(22), true); gy += chkStep;
    mkCheck(1, IDC_CHK_ULTRAWIDE,     col1X, gy, fullInW, S(22), true);

    int mTop = g_app.t1CardGraphics.bottom + S(10);
    g_app.t1CardMouse = { pad, mTop, g_app.clientW - pad, mTop + S(142) };
    int my = mTop + S(36);
    mkCheck(1, IDC_CHK_MF_ENABLE, col1X, my, fullInW, S(22), true);
    my += S(26);

    int spdLblW = S(72);
    int spdEdtW = S(58);
    int spdGap  = S(8);
    mkLabel(1, IDC_LBL_MF_SPEED, col1X, my, spdLblW, S(24), true);
    HWND hEdt = CreateWindowExW(
        0, L"EDIT", L"",
        WS_CHILD | WS_BORDER | ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP,
        col1X + spdLblW + S(4), my, spdEdtW, S(24),
        hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDT_MF_SPEED)), hInst, nullptr);
    if (hEdt) {
        SendMessageW(hEdt, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
        g_app.allEdits.push_back(hEdt);
        addCtrl(1, hEdt);
    }

    int sldX = col1X + spdLblW + S(4) + spdEdtW + spdGap;
    int sldW = (col1X + fullInW) - sldX;
    HWND hSld = CreateWindowExW(
        0, TRACKBAR_CLASSW, L"",
        WS_CHILD | TBS_HORZ | TBS_NOTICKS | WS_TABSTOP,
        sldX, my, sldW, S(24),
        hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SLD_MF_SPEED)), hInst, nullptr);
    if (hSld) {
        SendMessageW(hSld, TBM_SETRANGE, TRUE, MAKELPARAM(10, 400));
        SendMessageW(hSld, TBM_SETPAGESIZE, 0, 25);
        Theme::SubclassSlider(hSld);
        addCtrl(1, hSld);
    }

    my += S(28);
    mkCheck(1, IDC_CHK_MF_HW_CURSOR, col1X, my, fullInW, S(22), true); my += chkStep;
    mkCheck(1, IDC_CHK_MF_RAWINPUT,  col1X, my, fullInW, S(22), true);

    int advY = g_app.t1CardMouse.bottom + S(10);
    mkBtn(1, IDC_BTN_ADVANCED, g_app.clientW - pad - S(214), advY, S(214), S(30), false, false);

    // =========================================================================
    // TAB 2: Plugins
    // =========================================================================
    g_app.t2ListFrame = { pad, contentTop, g_app.clientW - pad, contentTop + S(304) };
    HWND hLv = CreateWindowExW(
        0, WC_LISTVIEWW, L"",
        WS_CHILD | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
        g_app.t2ListFrame.left + 1, g_app.t2ListFrame.top + 1,
        (g_app.t2ListFrame.right - g_app.t2ListFrame.left) - 2,
        (g_app.t2ListFrame.bottom - g_app.t2ListFrame.top) - 2,
        hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LV_PLUGINS)), hInst, nullptr);
    if (hLv) {
        SendMessageW(hLv, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
        ListView_SetExtendedListViewStyle(hLv, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        LVCOLUMNW col{};
        col.mask = LVCF_WIDTH;
        col.cx   = (g_app.t2ListFrame.right - g_app.t2ListFrame.left) - 6;
        ListView_InsertColumn(hLv, 0, &col);
        addCtrl(2, hLv);
    }

    HWND hPlugStatus = mkLabel(2, IDC_LBL_PLUG_STATUS, pad, g_app.t2ListFrame.bottom + S(8), innerW, S(20), false, SS_ENDELLIPSIS);
    if (hPlugStatus) SendMessageW(hPlugStatus, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hSmallFont), TRUE);

    int pBtnY = g_app.t2ListFrame.bottom + S(34);
    mkBtn(2, IDC_BTN_PLUG_CONFIG,  pad, pBtnY, S(142), S(30), false, false);
    mkBtn(2, IDC_BTN_PLUG_OPEN,    pad + S(150), pBtnY, S(146), S(30), false, false);
    mkBtn(2, IDC_BTN_PLUG_REFRESH, g_app.clientW - pad - S(112), pBtnY, S(112), S(30), false, false);

    // =========================================================================
    // TAB 3: Launcher
    // =========================================================================
    g_app.t3CardAppearance = { pad, contentTop, g_app.clientW - pad, contentTop + S(152) };
    int ly = contentTop + S(38);
    mkLabel(3, IDC_LBL_THEME,  col1X, ly, colW, lblH, true);
    mkCombo(3, IDC_CMB_THEME,  col1X, ly + cmbOff, colW, CBS_DROPDOWNLIST);
    mkLabel(3, IDC_LBL_UILANG, col2X, ly, colW, lblH, true);
    mkCombo(3, IDC_CMB_UILANG, col2X, ly + cmbOff, colW, CBS_DROPDOWNLIST);

    mkBtn(3, IDC_BTN_RESET, col1X, contentTop + S(106), S(254), S(30), false, true);

    int abTop = g_app.t3CardAppearance.bottom + S(12);
    g_app.t3CardAbout = { pad, abTop, g_app.clientW - pad, abTop + S(188) };
    HWND hAbout = CreateWindowExW(
        0, L"STATIC", L"", WS_CHILD | SS_LEFT,
        col1X, abTop + S(38), fullInW, S(92),
        hWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LBL_ABOUT_DESC)), hInst, nullptr);
    if (hAbout) {
        SendMessageW(hAbout, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
        g_app.cardStatics.push_back(hAbout);
        addCtrl(3, hAbout);
    }

    int abBtnY = abTop + S(142);
    mkBtn(3, IDC_BTN_OPEN_GAMEDIR, col1X, abBtnY, S(180), S(30), false, true);
    mkBtn(3, IDC_BTN_OPEN_LOG,     col1X + S(190), abBtnY, S(194), S(30), false, true);

    // =========================================================================
    // Footer (always visible: Play + Close)
    // =========================================================================
    int footLineY = g_app.clientH - S(54);
    g_app.footerLineRect = { 0, footLineY, g_app.clientW, footLineY + 1 };
    int fBtnY = footLineY + S(11);
    int fBtnH = S(32);
    int fGap  = S(12);
    int fBtnW = (innerW - fGap) / 2;

    mkBtn(-1, IDC_BTN_PLAY,   pad, fBtnY, fBtnW, fBtnH, true,  false);
    mkBtn(-1, IDC_BTN_CANCEL, pad + fBtnW + fGap, fBtnY, innerW - fBtnW - fGap, fBtnH, false, false);
}

LRESULT CALLBACK MainWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hWnd, &ps);
        RECT rc{};
        GetClientRect(hWnd, &rc);

        // Double-buffer static window background, header, tabs, and cards
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ oldB = SelectObject(mem, bmp);

        FillRect(mem, &rc, Theme::Get().brWindow);
        PaintHeaderAndTabs(mem);
        PaintActiveTabCards(mem);

        BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldB);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        int newHover = -1;
        for (int i = 0; i < kTabCount; ++i) {
            if (PtInRect(&g_app.tabRects[i], pt)) { newHover = i; break; }
        }
        if (newHover != g_app.hoverTab) {
            g_app.hoverTab = newHover;
            if (newHover >= 0) {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hWnd, 0 };
                TrackMouseEvent(&tme);
            }
            InvalidateRect(hWnd, &g_app.tabStripRect, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (g_app.hoverTab >= 0) {
            g_app.hoverTab = -1;
            InvalidateRect(hWnd, &g_app.tabStripRect, FALSE);
        }
        return 0;

    case WM_SETCURSOR: {
        if (LOWORD(lParam) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hWnd, &pt);
            for (int i = 0; i < kTabCount; ++i) {
                if (PtInRect(&g_app.tabRects[i], pt)) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
        }
        break;
    }

    case WM_LBUTTONDOWN: {
        POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        for (int i = 0; i < kTabCount; ++i) {
            if (PtInRect(&g_app.tabRects[i], pt)) {
                if (g_app.activeTab != i) SwitchTab(i);
                return 0;
            }
        }
        break;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        HWND hCtrl = reinterpret_cast<HWND>(lParam);
        const auto& th = Theme::Get();
        bool onCard = std::find(g_app.cardStatics.begin(), g_app.cardStatics.end(), hCtrl) != g_app.cardStatics.end();
        bool isMuted = (GetDlgCtrlID(hCtrl) == IDC_LBL_PLUG_STATUS || GetDlgCtrlID(hCtrl) == IDC_LBL_ABOUT_DESC);
        bool enabled = IsWindowEnabled(hCtrl) != FALSE;

        SetBkColor(hdc, onCard ? th.pal.cardBg : th.pal.windowBg);
        SetTextColor(hdc, !enabled ? th.pal.textDisabled : (isMuted ? th.pal.textMuted : th.pal.text));
        return reinterpret_cast<LRESULT>(onCard ? th.brCard : th.brWindow);
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        const auto& th = Theme::Get();
        SetBkColor(hdc, th.pal.controlBg);
        SetTextColor(hdc, th.pal.text);
        return reinterpret_cast<LRESULT>(th.brControl);
    }

    case WM_SETTINGCHANGE: {
        if (_wcsicmp(g_app.cfg.launcherTheme.c_str(), L"auto") == 0) {
            bool wantDark = Theme::SystemPrefersDark();
            if (wantDark != g_app.isDark) ApplyLiveTheme(wantDark);
        }
        return 0;
    }

    case WM_HSCROLL: {
        HWND hSld = GetDlgItem(hWnd, IDC_SLD_MF_SPEED);
        if (hSld && reinterpret_cast<HWND>(lParam) == hSld && !g_app.syncingUi && !g_app.syncingSpeed) {
            int pos = static_cast<int>(SendMessageW(hSld, TBM_GETPOS, 0, 0));
            g_app.cfg.speed = pos / 100.0f;
            wchar_t buf[32]{};
            FormatSpeedText(g_app.cfg.speed, buf, 32);
            g_app.syncingSpeed = true;
            SetDlgItemTextW(hWnd, IDC_EDT_MF_SPEED, buf);
            g_app.syncingSpeed = false;
            AutoSave();
            return 0;
        }
        break;
    }

    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (!nm) break;

        if (nm->idFrom == IDC_LV_PLUGINS) {
            if (nm->code == LVN_ITEMCHANGED && !g_app.populatingPlugins) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lParam);
                if ((lv->uChanged & LVIF_STATE) &&
                    ((lv->uNewState ^ lv->uOldState) & LVIS_STATEIMAGEMASK))
                {
                    if (lv->iItem >= 0 && lv->iItem < static_cast<int>(g_app.pluginPaths.size())) {
                        bool chk = ListView_GetCheckState(nm->hwndFrom, lv->iItem) != FALSE;
                        Config::SetPluginEnabled(g_app.cfg, g_app.pluginPaths[static_cast<size_t>(lv->iItem)].c_str(), chk);
                        AutoSave();
                    }
                }
                UpdatePluginButtonsAndStatus();
            } else if (nm->code == NM_DBLCLK) {
                auto* act = reinterpret_cast<NMITEMACTIVATE*>(lParam);
                if (act->iItem >= 0 && act->iItem < static_cast<int>(g_app.pluginPaths.size())) {
                    std::wstring cfgPath = PluginConfigDlg::FindConfigFile(
                        g_app.exeDir, g_app.pluginPaths[static_cast<size_t>(act->iItem)].c_str());
                    if (!cfgPath.empty()) {
                        OpenPluginConfigForIndex(act->iItem);
                    } else {
                        BOOL cur = ListView_GetCheckState(nm->hwndFrom, act->iItem);
                        ListView_SetCheckState(nm->hwndFrom, act->iItem, !cur);
                    }
                }
            }
        }
        break;
    }

    case WM_CONTEXTMENU: {
        HWND hLv = GetDlgItem(hWnd, IDC_LV_PLUGINS);
        if (hLv && reinterpret_cast<HWND>(wParam) == hLv) {
            POINT pt = { static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            int idx = -1;
            if (pt.x == -1 && pt.y == -1) {
                idx = ListView_GetNextItem(hLv, -1, LVNI_SELECTED);
                if (idx >= 0) {
                    RECT rc{};
                    ListView_GetItemRect(hLv, idx, &rc, LVIR_BOUNDS);
                    pt = { rc.left + S(20), rc.bottom };
                    ClientToScreen(hLv, &pt);
                }
            } else {
                POINT cpt = pt;
                ScreenToClient(hLv, &cpt);
                LVHITTESTINFO hti{};
                hti.pt = cpt;
                idx = ListView_HitTest(hLv, &hti);
                if (idx >= 0) {
                    ListView_SetItemState(hLv, idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                }
            }
            if (idx >= 0) {
                ShowPluginContextMenu(idx, pt);
                return 0;
            }
        }
        break;
    }

    case WM_APP_OPEN_PLUG_CFG: {
        if (!g_app.pendingCfgPath.empty()) {
            std::wstring disp = g_app.pendingCfgDisplay;
            std::wstring path = g_app.pendingCfgPath;
            g_app.pendingCfgDisplay.clear();
            g_app.pendingCfgPath.clear();
            PluginConfigDlg::ShowModal(hWnd, g_app.hFont, disp.c_str(), path.c_str(), g_app.isRu);
        }
        return 0;
    }

    case WM_COMMAND: {
        int id   = LOWORD(wParam);
        int code = HIWORD(wParam);

        if (id == IDC_BTN_PLAY && code == BN_CLICKED) {
            LaunchGameAndExit();
            return 0;
        }
        if ((id == IDC_BTN_CANCEL || id == IDCANCEL) && code == BN_CLICKED) {
            CancelAndExit();
            return 0;
        }
        if (g_app.syncingUi) break;

        // Tab 0 combos & checkboxes
        if (id == IDC_CMB_RES && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(g_app.resolutions.size())) {
                g_app.localCfg.width  = g_app.resolutions[static_cast<size_t>(sel)].w;
                g_app.localCfg.height = g_app.resolutions[static_cast<size_t>(sel)].h;
                g_app.syncingUi = true;
                PopulateRefreshCombo();
                g_app.syncingUi = false;
                AutoSave();
            }
            return 0;
        }
        if (id == IDC_CMB_REFRESH && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < static_cast<int>(g_app.refreshRates.size())) {
                g_app.localCfg.refresh = g_app.refreshRates[static_cast<size_t>(sel)];
                AutoSave();
            }
            return 0;
        }
        if (id == IDC_CMB_SHADOWS && code == CBN_SELCHANGE) {
            static const int kVals[4] = { 1024, 2048, 4096, 8192 };
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < 4) {
                g_app.localCfg.shadowMap = kVals[sel];
                AutoSave();
            }
            return 0;
        }
        if (id == IDC_CMB_AA && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel <= 4) {
                g_app.localCfg.aaMode = static_cast<LocalCfg::AaMode>(sel);
                AutoSave();
            }
            return 0;
        }
        if (id == IDC_CMB_SCREENMODE && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel == 0) {
                g_app.localCfg.fullscreen = false;
                g_app.cfg.borderless      = true;
            } else if (sel == 1) {
                g_app.localCfg.fullscreen = false;
                g_app.cfg.borderless      = false;
            } else if (sel == 2) {
                g_app.localCfg.fullscreen = true;
            }
            UpdateDependentStates(false);
            g_app.cfg.dxgiFlipPresent = g_app.localCfg.fullscreen ? g_app.savedDxgiFlip : GetChk(IDC_CHK_DXGI_FLIP);
            AutoSave();
            return 0;
        }
        if (id == IDC_CMB_MAXFPS && (code == CBN_SELCHANGE || code == CBN_EDITCHANGE)) {
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel < static_cast<int>(g_app.fpsPresetValues.size())) {
                    g_app.cfg.maxFps = g_app.fpsPresetValues[static_cast<size_t>(sel)];
                    AutoSave();
                }
            } else {
                wchar_t buf[64]{};
                GetDlgItemTextW(hWnd, IDC_CMB_MAXFPS, buf, 64);
                wchar_t* end = nullptr;
                long v = std::wcstol(buf, &end, 10);
                if (end != buf && (v == 0 || (v >= 15 && v <= 1000))) {
                    g_app.cfg.maxFps = static_cast<int>(v);
                    AutoSave();
                }
            }
            return 0;
        }
        if (id == IDC_CMB_GAMELANG && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel <= 0) {
                g_app.cfg.gameLanguage.clear();
            } else if (sel - 1 < static_cast<int>(g_app.gameLangs.size())) {
                g_app.cfg.gameLanguage = g_app.gameLangs[static_cast<size_t>(sel - 1)].code;
            }
            AutoSave();
            return 0;
        }
        if (code == BN_CLICKED && (id == IDC_CHK_NOMOVIES || id == IDC_CHK_NOSOUND || id == IDC_CHK_NOATTRACT)) {
            g_app.localCfg.noMovies  = GetChk(IDC_CHK_NOMOVIES);
            g_app.localCfg.noSound   = GetChk(IDC_CHK_NOSOUND);
            g_app.localCfg.noAttract = GetChk(IDC_CHK_NOATTRACT);
            AutoSave();
            return 0;
        }

        // Tab 1: Patch & Mouse
        if (code == BN_CLICKED && id >= IDC_CHK_DISABLE_VSYNC && id <= IDC_CHK_MF_RAWINPUT) {
            g_app.cfg.disableVSync       = GetChk(IDC_CHK_DISABLE_VSYNC);
            g_app.cfg.smoothCamera       = GetChk(IDC_CHK_SMOOTH_CAM);
            g_app.cfg.muteInBackground   = GetChk(IDC_CHK_BG_MUTE);
            if (!g_app.localCfg.fullscreen) {
                g_app.cfg.dxgiFlipPresent = GetChk(IDC_CHK_DXGI_FLIP);
                g_app.savedDxgiFlip       = g_app.cfg.dxgiFlipPresent;
            }
            bool uw = GetChk(IDC_CHK_ULTRAWIDE);
            g_app.cfg.hudAspectRatioFix  = uw;
            g_app.cfg.disableLetterbox   = uw;

            g_app.cfg.mouseFixEnabled    = GetChk(IDC_CHK_MF_ENABLE);
            g_app.cfg.hardwareMenuCursor = GetChk(IDC_CHK_MF_HW_CURSOR);
            g_app.cfg.rawInputCamera     = GetChk(IDC_CHK_MF_RAWINPUT);

            UpdateDependentStates(false);
            bool predAvail = g_app.cfg.smoothCamera && g_app.cfg.mouseFixEnabled && g_app.cfg.rawInputCamera;
            if (predAvail) {
                g_app.cfg.smoothCameraPredict = GetChk(IDC_CHK_SMOOTH_PRED);
                g_app.savedSmoothPredict      = g_app.cfg.smoothCameraPredict;
            } else {
                g_app.cfg.smoothCameraPredict = g_app.savedSmoothPredict;
            }

            // Preserve user's SmoothCursor preference when HardwareMenuCursor toggles
            g_app.cfg.smoothCursor = g_app.savedSmoothCursor;
            AutoSave();
            return 0;
        }
        if (id == IDC_EDT_MF_SPEED && code == EN_CHANGE && !g_app.syncingSpeed) {
            wchar_t buf[64]{};
            GetDlgItemTextW(hWnd, IDC_EDT_MF_SPEED, buf, 64);
            double spd = Config::ParseFloatLocaleInvariant(buf, -1.0);
            if (spd >= 0.05 && spd <= 20.0) {
                g_app.cfg.speed = static_cast<float>(spd);
                int pos = static_cast<int>(spd * 100.0 + 0.5);
                if (pos < 10) pos = 10;
                if (pos > 400) pos = 400;
                g_app.syncingSpeed = true;
                if (HWND hSld = GetDlgItem(hWnd, IDC_SLD_MF_SPEED)) {
                    SendMessageW(hSld, TBM_SETPOS, TRUE, pos);
                }
                g_app.syncingSpeed = false;
                AutoSave();
            }
            return 0;
        }
        if (id == IDC_BTN_ADVANCED && code == BN_CLICKED) {
            AdvancedDlg::ShowModal(
                hWnd, g_app.hFont, g_app.hBoldFont,
                g_app.cfg, g_app.localCfg, g_app.isRu,
                g_app.savedSmoothCursor,
                []() {
                    UpdateDependentStates(false);
                    AutoSave();
                });
            UpdateDependentStates(false);
            AutoSave();
            return 0;
        }

        // Tab 2: Plugins
        if (id == IDC_BTN_PLUG_CONFIG && code == BN_CLICKED) {
            HWND hLv = GetDlgItem(hWnd, IDC_LV_PLUGINS);
            if (hLv) {
                int sel = ListView_GetNextItem(hLv, -1, LVNI_SELECTED);
                if (sel >= 0) OpenPluginConfigForIndex(sel);
            }
            return 0;
        }
        if (id == IDC_BTN_PLUG_OPEN && code == BN_CLICKED) {
            std::wstring plugDir = std::wstring(g_app.exeDir) + L"plugins\\";
            CreateDirectoryW(plugDir.c_str(), nullptr);
            ShellExecuteW(hWnd, L"open", plugDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_BTN_PLUG_REFRESH && code == BN_CLICKED) {
            PopulatePluginsList();
            InvalidateRect(hWnd, &g_app.headerRect, FALSE);
            return 0;
        }

        // Tab 3: Launcher
        if (id == IDC_CMB_THEME && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel == 1)      g_app.cfg.launcherTheme = L"dark";
            else if (sel == 2) g_app.cfg.launcherTheme = L"light";
            else               g_app.cfg.launcherTheme = L"auto";
            ApplyLiveTheme(Theme::ResolveIsDark(g_app.cfg.launcherTheme));
            AutoSave();
            return 0;
        }
        if (id == IDC_CMB_UILANG && code == CBN_SELCHANGE) {
            int sel = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
            if (sel == 1)      g_app.cfg.launcherLanguage = L"ru";
            else if (sel == 2) g_app.cfg.launcherLanguage = L"en";
            else               g_app.cfg.launcherLanguage = L"auto";
            g_app.isRu = Strings::ResolveIsRussian(g_app.cfg.launcherLanguage);
            ApplyLanguageStrings();
            AutoSave();
            return 0;
        }
        if (id == IDC_BTN_RESET && code == BN_CLICKED) {
            const auto& d = Strings::Get(g_app.isRu);
            if (MessageBoxW(hWnd, d.resetConfirmBody, d.resetConfirmTitle, MB_YESNO | MB_ICONQUESTION) == IDYES) {
                std::wstring keepTheme = g_app.cfg.launcherTheme;
                std::wstring keepLang  = g_app.cfg.launcherLanguage;
                auto keepPlugins       = g_app.cfg.plugins;
                auto keepExtras        = g_app.localCfg.extraTokens;

                g_app.cfg = PatchConfig{};
                g_app.cfg.launcherTheme    = keepTheme;
                g_app.cfg.launcherLanguage = keepLang;
                g_app.cfg.plugins          = keepPlugins;

                g_app.localCfg = LocalCfg::Settings{};
                LocalCfg::FillDefaultDisplay(g_app.localCfg);
                g_app.localCfg.extraTokens = keepExtras;

                ApplyConfigToUi();
                AutoSave();
            }
            return 0;
        }
        if (id == IDC_BTN_OPEN_GAMEDIR && code == BN_CLICKED) {
            ShellExecuteW(hWnd, L"open", g_app.exeDir, nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_BTN_OPEN_LOG && code == BN_CLICKED) {
            std::wstring logPath = std::wstring(g_app.exeDir) + L"WUM.Patch.log";
            DWORD attr = GetFileAttributesW(logPath.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                ShellExecuteW(hWnd, L"open", logPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else {
                const auto& d = Strings::Get(g_app.isRu);
                MessageBoxW(hWnd, d.logMissingMsg, d.winTitle, MB_OK | MB_ICONINFORMATION);
            }
            return 0;
        }
        break;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

int DetectPrimaryDpi() {
    HDC hdc = GetDC(nullptr);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return (dpi >= 96 && dpi <= 384) ? dpi : 96;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    Config::GetExeDirW(g_app.exeDir, MAX_PATH);
    Config::GetIniPathW(g_app.iniPath, MAX_PATH);
    swprintf_s(g_app.localCfgPath, L"%slocal.cfg", g_app.exeDir);

    g_app.hadOrigIni      = ReadFileBytes(g_app.iniPath, g_app.origIniBytes);
    g_app.hadOrigLocalCfg = ReadFileBytes(g_app.localCfgPath, g_app.origLocalCfgBytes);

    Config::Load(g_app.iniPath, g_app.cfg);
    LocalCfg::Load(g_app.localCfgPath, g_app.localCfg);

    g_app.isRu   = Strings::ResolveIsRussian(g_app.cfg.launcherLanguage);
    g_app.isDark = Theme::ResolveIsDark(g_app.cfg.launcherTheme);

    Theme::Get().dpi = DetectPrimaryDpi();
    Theme::SetProcessDarkMode(g_app.isDark);
    Theme::Get().Apply(g_app.isDark);

    g_app.hIconBig   = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
                                                     GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
    g_app.hIconSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
                                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    g_app.hBanner    = static_cast<HBITMAP>(LoadImageW(hInst, MAKEINTRESOURCEW(IDB_BANNER), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = MainWndProc;
    wc.hInstance     = hInst;
    wc.hIcon         = g_app.hIconBig;
    wc.hIconSm       = g_app.hIconSmall;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMainClassName;
    if (!RegisterClassExW(&wc)) return 1;

    g_app.clientW = S(540);
    g_app.clientH = S(616);

    DWORD style   = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    DWORD exStyle = 0;
    RECT wr = { 0, 0, g_app.clientW, g_app.clientH };
    AdjustWindowRectEx(&wr, style, FALSE, exStyle);
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;

    // Center on primary monitor work area
    POINT cursorPt{};
    GetCursorPos(&cursorPt);
    HMONITOR mon = MonitorFromPoint(cursorPt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    int posX = CW_USEDEFAULT, posY = CW_USEDEFAULT;
    if (GetMonitorInfoW(mon, &mi)) {
        posX = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - winW) / 2;
        posY = mi.rcWork.top  + ((mi.rcWork.bottom - mi.rcWork.top) - winH) / 2;
    }

    CreateFonts();

    const auto& d = Strings::Get(g_app.isRu);
    HWND hWnd = CreateWindowExW(
        exStyle, kMainClassName, d.winTitle, style,
        posX, posY, winW, winH, nullptr, nullptr, hInst, nullptr);
    if (!hWnd) return 1;

    g_app.syncingUi = true;
    g_app.syncingSpeed = true;
    BuildControls(hWnd);
    ApplyLiveTheme(g_app.isDark);
    ApplyConfigToUi();
    ApplyLanguageStrings();
    SwitchTab(0);
    g_app.syncingSpeed = false;
    g_app.syncingUi = false;

    ShowWindow(hWnd, nCmdShow ? nCmdShow : SW_SHOW);
    UpdateWindow(hWnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            CancelAndExit();
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            // Allow Enter to launch unless a combo dropdown is open
            HWND hFoc = GetFocus();
            wchar_t cls[32]{};
            if (hFoc) GetClassNameW(hFoc, cls, 32);
            if (_wcsicmp(cls, L"Edit") != 0 && _wcsicmp(cls, L"ComboBox") != 0) {
                LaunchGameAndExit();
                continue;
            }
        }
        if (!IsDialogMessageW(hWnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    Theme::Get().DestroyBrushes();
    if (g_app.hFont)      DeleteObject(g_app.hFont);
    if (g_app.hBoldFont)  DeleteObject(g_app.hBoldFont);
    if (g_app.hTitleFont) DeleteObject(g_app.hTitleFont);
    if (g_app.hSmallFont) DeleteObject(g_app.hSmallFont);
    if (g_app.hBanner)    DeleteObject(g_app.hBanner);
    if (g_app.hLvChecks)  ImageList_Destroy(g_app.hLvChecks);
    if (g_app.hIconBig)   DestroyIcon(g_app.hIconBig);
    if (g_app.hIconSmall) DestroyIcon(g_app.hIconSmall);
    return 0;
}
