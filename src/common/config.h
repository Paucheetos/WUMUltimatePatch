#pragma once

#include <cstddef>
#include <string>
#include <vector>

struct PluginToggle {
    std::wstring relPath;
    bool enabled = true;
};

struct PatchConfig {
    // [Main] - WUM.Patch
    int maxFps = 0;                // 0 = uncapped, or 15..1000
    bool disableVSync = true;
    bool smoothCamera = true;
    bool smoothCameraPredict = false; // Zero-latency render-camera mouse prediction
    bool disableEquipSfxCooldown = true;
    bool hudAspectRatioFix = false;
    bool disableLetterbox = false;
    bool xSceneCameraFix = true;
    bool landmineLodFix = true;
    bool unlockAllLanguages = true;
    bool unlockLoyaltyItems = true;
    std::wstring gameLanguage;     // empty = game default, or English/Russian/etc.

    // [Window] - WUM.Patch
    bool borderless = true;
    bool fixWindowKeys = true;
    bool dxgiFlipPresent = false;
    bool muteInBackground = false;

    // [Loader] - WUM.Loader
    bool enableLoader = true;

    // [MouseFix] - WUMMouseFix v1.12
    bool mouseFixEnabled = true;
    bool hardwareMenuCursor = true;
    bool rawInputCamera = true;
    bool oneToOne = true;
    float speed = 1.0f;            // 0.05..20.0
    bool fixScale = true;
    bool keepReference = true;
    bool smoothCursor = true;
    bool matchSensitivity = true;
    bool fixRecenter = true;
    int mouseFixLog = 0;           // 0 = off, 1 = summary, 2 = verbose

    // [Launcher] - Launcher.exe UI preferences
    std::wstring launcherTheme = L"auto";    // "auto", "dark", "light"
    std::wstring launcherLanguage = L"auto"; // "auto", "ru", "en"

    // [Plugins] - third-party .asi toggles
    std::vector<PluginToggle> plugins;
};

namespace Config {
    bool GetExeDirW(wchar_t* outBuf, size_t cap);
    bool GetIniPathW(wchar_t* outBuf, size_t cap);
    void Clamp(PatchConfig& cfg);
    int GameLanguageNameToId(const wchar_t* name);
    double ParseFloatLocaleInvariant(const wchar_t* text, double fallback);
    bool IsBuiltinDuplicateAsi(const wchar_t* fileName);
    std::vector<std::wstring> ScanPlugins(const wchar_t* exeDir);
    bool IsPluginEnabled(const PatchConfig& cfg, const wchar_t* relPath);
    void SetPluginEnabled(PatchConfig& cfg, const wchar_t* relPath, bool enabled);
    bool Load(const wchar_t* iniPath, PatchConfig& cfg);
    bool Save(const wchar_t* iniPath, const PatchConfig& cfg);
}
