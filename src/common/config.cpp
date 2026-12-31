#include "config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {
    bool FileExistsW(const wchar_t* path) {
        DWORD attr = GetFileAttributesW(path);
        return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
    }

    bool HasIniSectionW(const wchar_t* iniPath, const wchar_t* section) {
        wchar_t buf[64]{};
        DWORD n = GetPrivateProfileSectionW(section, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])), iniPath);
        return n > 0;
    }

    void ReadMouseFixKeys(const wchar_t* iniPath, PatchConfig& cfg) {
        cfg.mouseFixEnabled    = GetPrivateProfileIntW(L"MouseFix", L"Enabled", cfg.mouseFixEnabled ? 1 : 0, iniPath) != 0;
        cfg.hardwareMenuCursor = GetPrivateProfileIntW(L"MouseFix", L"HardwareMenuCursor", cfg.hardwareMenuCursor ? 1 : 0, iniPath) != 0;
        cfg.rawInputCamera     = GetPrivateProfileIntW(L"MouseFix", L"RawInput", cfg.rawInputCamera ? 1 : 0, iniPath) != 0;
        cfg.oneToOne           = GetPrivateProfileIntW(L"MouseFix", L"OneToOne", cfg.oneToOne ? 1 : 0, iniPath) != 0;

        wchar_t speedBuf[64]{};
        GetPrivateProfileStringW(L"MouseFix", L"Speed", L"1.00", speedBuf,
                                 static_cast<DWORD>(sizeof(speedBuf) / sizeof(speedBuf[0])), iniPath);
        cfg.speed = static_cast<float>(Config::ParseFloatLocaleInvariant(speedBuf, cfg.speed));

        cfg.fixScale         = GetPrivateProfileIntW(L"MouseFix", L"FixScale", cfg.fixScale ? 1 : 0, iniPath) != 0;
        cfg.keepReference    = GetPrivateProfileIntW(L"MouseFix", L"KeepReference", cfg.keepReference ? 1 : 0, iniPath) != 0;
        cfg.smoothCursor     = GetPrivateProfileIntW(L"MouseFix", L"SmoothCursor", cfg.smoothCursor ? 1 : 0, iniPath) != 0;
        cfg.matchSensitivity = GetPrivateProfileIntW(L"MouseFix", L"MatchSensitivity", cfg.matchSensitivity ? 1 : 0, iniPath) != 0;
        cfg.fixRecenter      = GetPrivateProfileIntW(L"MouseFix", L"FixRecenter", cfg.fixRecenter ? 1 : 0, iniPath) != 0;
        cfg.mouseFixLog      = GetPrivateProfileIntW(L"MouseFix", L"Log", cfg.mouseFixLog, iniPath);
    }

    std::wstring TrimW(const std::wstring& s) {
        size_t start = 0;
        while (start < s.size() && (s[start] == L' ' || s[start] == L'\t' || s[start] == L'\r' || s[start] == L'\n')) {
            ++start;
        }
        size_t end = s.size();
        while (end > start && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\r' || s[end - 1] == L'\n')) {
            --end;
        }
        return s.substr(start, end - start);
    }

    std::string WideToAcp(const std::wstring& w) {
        if (w.empty()) return std::string();
        int needed = WideCharToMultiByte(CP_ACP, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (needed <= 0) return std::string();
        std::string out(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_ACP, 0, w.c_str(), static_cast<int>(w.size()), &out[0], needed, nullptr, nullptr);
        return out;
    }

    void ScanPluginsInSubdir(const std::wstring& exeDir, const wchar_t* subDir, std::vector<std::wstring>& out) {
        std::wstring dir = exeDir + subDir + L"\\";
        std::wstring pattern = dir + L"*.asi";
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) return;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (Config::IsBuiltinDuplicateAsi(fd.cFileName)) continue;
            out.push_back(std::wstring(subDir) + L"\\" + fd.cFileName);
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }

    void ReadPluginsSection(const wchar_t* iniPath, PatchConfig& cfg) {
        std::vector<wchar_t> buf(16384, L'\0');
        DWORD n = GetPrivateProfileSectionW(L"Plugins", buf.data(), static_cast<DWORD>(buf.size()), iniPath);
        if (n == 0) return;
        const wchar_t* p = buf.data();
        while (*p != L'\0') {
            std::wstring entry(p);
            size_t len = entry.size();
            size_t eq = entry.find(L'=');
            if (eq != std::wstring::npos) {
                std::wstring key = TrimW(entry.substr(0, eq));
                std::wstring val = TrimW(entry.substr(eq + 1));
                if (!key.empty()) {
                    bool enabled = (_wtoi(val.c_str()) != 0);
                    Config::SetPluginEnabled(cfg, key.c_str(), enabled);
                }
            }
            p += len + 1;
        }
    }
}

namespace Config {
    bool GetExeDirW(wchar_t* outBuf, size_t cap) {
        if (!outBuf || cap == 0) return false;
        DWORD len = GetModuleFileNameW(nullptr, outBuf, static_cast<DWORD>(cap));
        if (len == 0 || len >= cap) {
            outBuf[0] = L'\0';
            return false;
        }
        wchar_t* slash = wcsrchr(outBuf, L'\\');
        if (!slash) slash = wcsrchr(outBuf, L'/');
        if (slash) {
            slash[1] = L'\0';
        } else {
            outBuf[0] = L'\0';
            return false;
        }
        return true;
    }

    bool GetIniPathW(wchar_t* outBuf, size_t cap) {
        if (!GetExeDirW(outBuf, cap)) return false;
        const wchar_t* name = L"WUM.Patch.ini";
        if (wcslen(outBuf) + wcslen(name) + 1 > cap) return false;
        wcscat_s(outBuf, cap, name);
        return true;
    }

    void Clamp(PatchConfig& cfg) {
        if (cfg.maxFps < 0) cfg.maxFps = 0;
        if (cfg.maxFps > 0 && cfg.maxFps < 15) cfg.maxFps = 15;
        if (cfg.maxFps > 1000) cfg.maxFps = 1000;

        if (cfg.speed < 0.05f || cfg.speed > 20.0f || !(cfg.speed == cfg.speed)) {
            if (cfg.speed < 0.05f && cfg.speed > 0.0f) cfg.speed = 0.05f;
            else if (cfg.speed > 20.0f) cfg.speed = 20.0f;
            else cfg.speed = 1.0f;
        }

        if (cfg.mouseFixLog < 0) cfg.mouseFixLog = 0;
        if (cfg.mouseFixLog > 2) cfg.mouseFixLog = 2;

        cfg.gameLanguage = TrimW(cfg.gameLanguage);
        if (!cfg.gameLanguage.empty() && GameLanguageNameToId(cfg.gameLanguage.c_str()) < 0) {
            cfg.gameLanguage.clear();
        }

        cfg.launcherTheme = TrimW(cfg.launcherTheme);
        if (_wcsicmp(cfg.launcherTheme.c_str(), L"dark") == 0) cfg.launcherTheme = L"dark";
        else if (_wcsicmp(cfg.launcherTheme.c_str(), L"light") == 0) cfg.launcherTheme = L"light";
        else cfg.launcherTheme = L"auto";

        cfg.launcherLanguage = TrimW(cfg.launcherLanguage);
        if (_wcsicmp(cfg.launcherLanguage.c_str(), L"ru") == 0) cfg.launcherLanguage = L"ru";
        else if (_wcsicmp(cfg.launcherLanguage.c_str(), L"en") == 0) cfg.launcherLanguage = L"en";
        else cfg.launcherLanguage = L"auto";
    }

    int GameLanguageNameToId(const wchar_t* name) {
        if (!name || name[0] == L'\0') return -1;
        // Exact order of WormsMayhem.exe language table at 0x91E15C (0..12)
        static const wchar_t* const kNames[13] = {
            L"English", L"American", L"Czech", L"French", L"German",
            L"Italian", L"Japanese", L"Polish", L"Russian", L"Spanish",
            L"Slovak", L"Korean", L"Chinese"
        };
        for (int i = 0; i < 13; ++i) {
            if (_wcsicmp(name, kNames[i]) == 0) return i;
        }
        return -1;
    }

    double ParseFloatLocaleInvariant(const wchar_t* text, double fallback) {
        if (!text) return fallback;
        // Skip leading whitespace
        while (*text == L' ' || *text == L'\t' || *text == L'\r' || *text == L'\n') ++text;
        if (*text == L'\0') return fallback;

        // Copy leading numeric token, normalizing ',' -> '.'
        char buf[64]{};
        size_t out = 0;
        bool hasDigit = false;
        bool hasDot = false;
        for (const wchar_t* p = text; *p && out + 1 < sizeof(buf); ++p) {
            if (*p >= L'0' && *p <= L'9') {
                buf[out++] = static_cast<char>(*p);
                hasDigit = true;
            } else if ((*p == L'.' || *p == L',') && !hasDot) {
                buf[out++] = '.';
                hasDot = true;
            } else if ((*p == L'-' || *p == L'+') && out == 0) {
                buf[out++] = static_cast<char>(*p);
            } else {
                break;
            }
        }
        if (!hasDigit) return fallback;
        char* endPtr = nullptr;
        double val = std::strtod(buf, &endPtr);
        if (endPtr == buf) return fallback;
        return val;
    }

    bool IsBuiltinDuplicateAsi(const wchar_t* fileName) {
        if (!fileName) return false;
        return _wcsicmp(fileName, L"wum.patch.asi") == 0 ||
               _wcsicmp(fileName, L"wum.loader.asi") == 0 ||
               _wcsicmp(fileName, L"mousefix.asi") == 0 ||
               _wcsicmp(fileName, L"worms4uhd.mousefix.asi") == 0;
    }

    std::vector<std::wstring> ScanPlugins(const wchar_t* exeDir) {
        std::vector<std::wstring> list;
        if (!exeDir || exeDir[0] == L'\0') return list;
        std::wstring base(exeDir);
        if (base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
        ScanPluginsInSubdir(base, L"plugins", list);
        ScanPluginsInSubdir(base, L"scripts", list);
        std::sort(list.begin(), list.end(), [](const std::wstring& a, const std::wstring& b) {
            return _wcsicmp(a.c_str(), b.c_str()) < 0;
        });
        return list;
    }

    bool IsPluginEnabled(const PatchConfig& cfg, const wchar_t* relPath) {
        if (!relPath || relPath[0] == L'\0') return true;
        for (const auto& entry : cfg.plugins) {
            if (_wcsicmp(entry.relPath.c_str(), relPath) == 0) {
                return entry.enabled;
            }
        }
        return true;
    }

    void SetPluginEnabled(PatchConfig& cfg, const wchar_t* relPath, bool enabled) {
        if (!relPath || relPath[0] == L'\0') return;
        for (auto& entry : cfg.plugins) {
            if (_wcsicmp(entry.relPath.c_str(), relPath) == 0) {
                entry.enabled = enabled;
                return;
            }
        }
        cfg.plugins.push_back({ relPath, enabled });
    }

    bool Load(const wchar_t* iniPath, PatchConfig& cfg) {
        cfg = PatchConfig{};
        if (!iniPath || iniPath[0] == L'\0') return false;

        bool mainExists = FileExistsW(iniPath);
        if (mainExists) {
            wchar_t maxFpsBuf[32]{};
            GetPrivateProfileStringW(L"Main", L"MaxFPS", L"", maxFpsBuf,
                                     static_cast<DWORD>(sizeof(maxFpsBuf) / sizeof(maxFpsBuf[0])), iniPath);
            if (maxFpsBuf[0] != L'\0') {
                cfg.maxFps = GetPrivateProfileIntW(L"Main", L"MaxFPS", cfg.maxFps, iniPath);
            } else {
                // Smooth migration from legacy FrameInterval
                wchar_t fiBuf[32]{};
                GetPrivateProfileStringW(L"Main", L"FrameInterval", L"", fiBuf,
                                         static_cast<DWORD>(sizeof(fiBuf) / sizeof(fiBuf[0])), iniPath);
                if (fiBuf[0] != L'\0') {
                    int fi = GetPrivateProfileIntW(L"Main", L"FrameInterval", 0, iniPath);
                    if (fi <= 0) cfg.maxFps = 0;
                    else if (fi <= 66) cfg.maxFps = (fi == 16) ? 60 : (1000 / fi);
                    else cfg.maxFps = 0;
                }
            }

            cfg.disableVSync            = GetPrivateProfileIntW(L"Main", L"DisableVSync", cfg.disableVSync ? 1 : 0, iniPath) != 0;
            cfg.smoothCamera            = GetPrivateProfileIntW(L"Main", L"SmoothCamera", cfg.smoothCamera ? 1 : 0, iniPath) != 0;
            cfg.smoothCameraPredict     = GetPrivateProfileIntW(L"Main", L"SmoothCameraPredict", cfg.smoothCameraPredict ? 1 : 0, iniPath) != 0;
            cfg.disableEquipSfxCooldown = GetPrivateProfileIntW(L"Main", L"DisableEquipSfxCooldown", cfg.disableEquipSfxCooldown ? 1 : 0, iniPath) != 0;
            cfg.hudAspectRatioFix       = GetPrivateProfileIntW(L"Main", L"HudAspectRatioFix", cfg.hudAspectRatioFix ? 1 : 0, iniPath) != 0;
            cfg.disableLetterbox   = GetPrivateProfileIntW(L"Main", L"DisableLetterbox", cfg.disableLetterbox ? 1 : 0, iniPath) != 0;
            cfg.xSceneCameraFix    = GetPrivateProfileIntW(L"Main", L"XSceneCameraFix", cfg.xSceneCameraFix ? 1 : 0, iniPath) != 0;
            cfg.landmineLodFix     = GetPrivateProfileIntW(L"Main", L"LandmineLodFix", cfg.landmineLodFix ? 1 : 0, iniPath) != 0;
            cfg.unlockAllLanguages = GetPrivateProfileIntW(L"Main", L"UnlockAllLanguages", cfg.unlockAllLanguages ? 1 : 0, iniPath) != 0;
            cfg.unlockLoyaltyItems = GetPrivateProfileIntW(L"Main", L"UnlockLoyaltyItems", cfg.unlockLoyaltyItems ? 1 : 0, iniPath) != 0;
            {
                wchar_t langBuf[64]{};
                GetPrivateProfileStringW(L"Main", L"GameLanguage", L"", langBuf,
                                         static_cast<DWORD>(sizeof(langBuf) / sizeof(langBuf[0])), iniPath);
                cfg.gameLanguage = TrimW(langBuf);
            }

            cfg.borderless         = GetPrivateProfileIntW(L"Window", L"Borderless", cfg.borderless ? 1 : 0, iniPath) != 0;
            cfg.fixWindowKeys      = GetPrivateProfileIntW(L"Window", L"FixWindowKeys", cfg.fixWindowKeys ? 1 : 0, iniPath) != 0;
            cfg.dxgiFlipPresent    = GetPrivateProfileIntW(L"Window", L"DxgiFlipPresent", cfg.dxgiFlipPresent ? 1 : 0, iniPath) != 0;
            cfg.muteInBackground   = GetPrivateProfileIntW(L"Window", L"MuteInBackground", cfg.muteInBackground ? 1 : 0, iniPath) != 0;
            cfg.enableLoader    = GetPrivateProfileIntW(L"Loader", L"Enable", cfg.enableLoader ? 1 : 0, iniPath) != 0;

            {
                wchar_t thmBuf[32]{};
                GetPrivateProfileStringW(L"Launcher", L"Theme", L"auto", thmBuf,
                                         static_cast<DWORD>(sizeof(thmBuf) / sizeof(thmBuf[0])), iniPath);
                cfg.launcherTheme = TrimW(thmBuf);

                wchar_t uiLangBuf[32]{};
                GetPrivateProfileStringW(L"Launcher", L"Language", L"auto", uiLangBuf,
                                         static_cast<DWORD>(sizeof(uiLangBuf) / sizeof(uiLangBuf[0])), iniPath);
                cfg.launcherLanguage = TrimW(uiLangBuf);
            }
            ReadPluginsSection(iniPath, cfg);
        }

        if (mainExists && HasIniSectionW(iniPath, L"MouseFix")) {
            ReadMouseFixKeys(iniPath, cfg);
        } else {
            // Optional one-time migration from standalone mousefix.ini
            wchar_t dir[MAX_PATH]{};
            wcscpy_s(dir, iniPath);
            wchar_t* slash = wcsrchr(dir, L'\\');
            if (!slash) slash = wcsrchr(dir, L'/');
            if (slash) {
                slash[1] = L'\0';
                std::wstring rootMouse = std::wstring(dir) + L"mousefix.ini";
                std::wstring plugMouse = std::wstring(dir) + L"plugins\\mousefix.ini";
                if (FileExistsW(rootMouse.c_str())) {
                    ReadMouseFixKeys(rootMouse.c_str(), cfg);
                } else if (FileExistsW(plugMouse.c_str())) {
                    ReadMouseFixKeys(plugMouse.c_str(), cfg);
                }
            }
        }

        Clamp(cfg);
        return mainExists;
    }

    bool Save(const wchar_t* iniPath, const PatchConfig& inCfg) {
        if (!iniPath || iniPath[0] == L'\0') return false;
        PatchConfig cfg = inCfg;
        Clamp(cfg);

        // Format speed with '.' decimal separator regardless of OS locale
        int speedHundredths = static_cast<int>(cfg.speed * 100.0f + 0.5f);
        int speedWhole = speedHundredths / 100;
        int speedFrac = speedHundredths % 100;

        std::string gameLangAcp = WideToAcp(cfg.gameLanguage);
        std::string themeAcp    = WideToAcp(cfg.launcherTheme);
        std::string uiLangAcp   = WideToAcp(cfg.launcherLanguage);

        char header[2560]{};
        int len = std::snprintf(
            header, sizeof(header),
            "; WUM Ultimate Patch configuration (managed by Launcher.exe)\r\n"
            "; Changes take effect on next game launch.\r\n"
            "\r\n"
            "[Main]\r\n"
            "MaxFPS = %d\r\n"
            "DisableVSync = %d\r\n"
            "SmoothCamera = %d\r\n"
            "SmoothCameraPredict = %d\r\n"
            "DisableEquipSfxCooldown = %d\r\n"
            "HudAspectRatioFix = %d\r\n"
            "DisableLetterbox = %d\r\n"
            "XSceneCameraFix = %d\r\n"
            "LandmineLodFix = %d\r\n"
            "UnlockAllLanguages = %d\r\n"
            "UnlockLoyaltyItems = %d\r\n"
            "GameLanguage = %s\r\n"
            "\r\n"
            "[Window]\r\n"
            "Borderless = %d\r\n"
            "FixWindowKeys = %d\r\n"
            "DxgiFlipPresent = %d\r\n"
            "MuteInBackground = %d\r\n"
            "\r\n"
            "[Loader]\r\n"
            "Enable = %d\r\n"
            "\r\n"
            "[MouseFix]\r\n"
            "Enabled = %d\r\n"
            "HardwareMenuCursor = %d\r\n"
            "RawInput = %d\r\n"
            "OneToOne = %d\r\n"
            "Speed = %d.%02d\r\n"
            "FixScale = %d\r\n"
            "KeepReference = %d\r\n"
            "SmoothCursor = %d\r\n"
            "MatchSensitivity = %d\r\n"
            "FixRecenter = %d\r\n"
            "Log = %d\r\n"
            "\r\n"
            "[Launcher]\r\n"
            "Theme = %s\r\n"
            "Language = %s\r\n",
            cfg.maxFps,
            cfg.disableVSync ? 1 : 0,
            cfg.smoothCamera ? 1 : 0,
            cfg.smoothCameraPredict ? 1 : 0,
            cfg.disableEquipSfxCooldown ? 1 : 0,
            cfg.hudAspectRatioFix ? 1 : 0,
            cfg.disableLetterbox ? 1 : 0,
            cfg.xSceneCameraFix ? 1 : 0,
            cfg.landmineLodFix ? 1 : 0,
            cfg.unlockAllLanguages ? 1 : 0,
            cfg.unlockLoyaltyItems ? 1 : 0,
            gameLangAcp.c_str(),
            cfg.borderless ? 1 : 0,
            cfg.fixWindowKeys ? 1 : 0,
            cfg.dxgiFlipPresent ? 1 : 0,
            cfg.muteInBackground ? 1 : 0,
            cfg.enableLoader ? 1 : 0,
            cfg.mouseFixEnabled ? 1 : 0,
            cfg.hardwareMenuCursor ? 1 : 0,
            cfg.rawInputCamera ? 1 : 0,
            cfg.oneToOne ? 1 : 0,
            speedWhole, speedFrac,
            cfg.fixScale ? 1 : 0,
            cfg.keepReference ? 1 : 0,
            cfg.smoothCursor ? 1 : 0,
            cfg.matchSensitivity ? 1 : 0,
            cfg.fixRecenter ? 1 : 0,
            cfg.mouseFixLog,
            themeAcp.c_str(),
            uiLangAcp.c_str()
        );
        if (len <= 0 || len >= static_cast<int>(sizeof(header))) return false;

        std::string content(header, static_cast<size_t>(len));
        if (!cfg.plugins.empty()) {
            content += "\r\n[Plugins]\r\n";
            for (const auto& entry : cfg.plugins) {
                std::string keyAcp = WideToAcp(entry.relPath);
                if (keyAcp.empty()) continue;
                content += keyAcp;
                content += entry.enabled ? " = 1\r\n" : " = 0\r\n";
            }
        }

        HANDLE hFile = CreateFileW(iniPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        BOOL ok = WriteFile(hFile, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
        CloseHandle(hFile);
        return ok && written == static_cast<DWORD>(content.size());
    }
}
