#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

namespace LocalCfg {

enum class AaMode {
    Off   = 0, // /SSAA:1
    Fxaa  = 1, // /SSAA:1 /FXAA
    Ssaa2 = 2, // /SSAA:2
    Ssaa3 = 3, // /SSAA:3
    Ssaa4 = 4  // /SSAA:4
};

struct Settings {
    int  width             = 0;    // 0 -> fill from current monitor
    int  height            = 0;
    int  refresh           = 0;
    int  shadowMap         = 4096; // 1024, 2048, 4096, 8192
    AaMode aaMode          = AaMode::Fxaa;
    bool fullscreen        = false; // /FS
    bool noMovies          = false; // /NOMOVIES
    bool noSound           = false; // /NOSOUND
    bool noAttract         = false; // /NOATTRACT
    bool logAll            = false; // /LOG:ALL
    bool disableHardwareAA = false; // /DISABLEHARDWAREAA

    // Any unknown switches from local.cfg (e.g. /CONFIG:user.cfg) preserved verbatim
    std::vector<std::wstring> extraTokens;
};

struct Resolution {
    int w = 0;
    int h = 0;
};

struct LangEntry {
    std::wstring code;      // canonical XOM name, e.g. "Russian"
    std::wstring labelRu;
    std::wstring labelEn;
};

inline void FillDefaultDisplay(Settings& s) {
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) {
        if (s.width <= 0 || s.height <= 0) {
            s.width  = static_cast<int>(dm.dmPelsWidth);
            s.height = static_cast<int>(dm.dmPelsHeight);
        }
        if (s.refresh <= 0) {
            s.refresh = static_cast<int>(dm.dmDisplayFrequency);
        }
    }
    if (s.width <= 0 || s.height <= 0) { s.width = 1920; s.height = 1080; }
    if (s.refresh <= 0) s.refresh = 60;
}

inline int GetCurrentMonitorRefresh() {
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmDisplayFrequency >= 30 && dm.dmDisplayFrequency <= 500)
    {
        return static_cast<int>(dm.dmDisplayFrequency);
    }
    return 60;
}

inline std::vector<Resolution> EnumResolutions() {
    std::vector<Resolution> out;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); ++i) {
        if (dm.dmBitsPerPel < 24) continue;
        int w = static_cast<int>(dm.dmPelsWidth);
        int h = static_cast<int>(dm.dmPelsHeight);
        if (w < 640 || h < 480) continue;
        bool exists = false;
        for (const auto& r : out) {
            if (r.w == w && r.h == h) { exists = true; break; }
        }
        if (!exists) out.push_back({ w, h });
    }
    std::sort(out.begin(), out.end(), [](const Resolution& a, const Resolution& b) {
        if (a.w != b.w) return a.w < b.w;
        return a.h < b.h;
    });
    if (out.empty()) {
        out.push_back({ 1920, 1080 });
    }
    return out;
}

inline std::vector<int> EnumRefreshRates(int width, int height) {
    std::vector<int> out;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); ++i) {
        if (dm.dmBitsPerPel < 24) continue;
        if (static_cast<int>(dm.dmPelsWidth) != width ||
            static_cast<int>(dm.dmPelsHeight) != height) continue;
        int hz = static_cast<int>(dm.dmDisplayFrequency);
        if (hz < 30 || hz > 500) continue;
        if (std::find(out.begin(), out.end(), hz) == out.end()) {
            out.push_back(hz);
        }
    }
    std::sort(out.begin(), out.end());
    if (out.empty()) out.push_back(GetCurrentMonitorRefresh());
    return out;
}

inline std::vector<LangEntry> EnumGameLanguages(const wchar_t* exeDir) {
    static const LangEntry kAll[13] = {
        { L"Russian",  L"Русский (Russian)",         L"Russian (Русский)" },
        { L"English",  L"Английский — UK (English)", L"English (UK)" },
        { L"American", L"Английский — US (American)",L"English (US)" },
        { L"German",   L"Немецкий (German)",         L"German (Deutsch)" },
        { L"French",   L"Французский (French)",      L"French (Français)" },
        { L"Spanish",  L"Испанский (Spanish)",       L"Spanish (Español)" },
        { L"Italian",  L"Итальянский (Italian)",     L"Italian (Italiano)" },
        { L"Polish",   L"Польский (Polish)",         L"Polish (Polski)" },
        { L"Czech",    L"Чешский (Czech)",           L"Czech (Čeština)" },
        { L"Slovak",   L"Словацкий (Slovak)",        L"Slovak (Slovenčina)" },
        { L"Japanese", L"Японский (Japanese)",       L"Japanese (日本語)" },
        { L"Korean",   L"Корейский (Korean)",        L"Korean (한국어)" },
        { L"Chinese",  L"Китайский (Chinese)",       L"Chinese (中文)" },
    };

    std::vector<LangEntry> found;
    if (exeDir && exeDir[0]) {
        std::wstring base(exeDir);
        for (const auto& entry : kAll) {
            std::wstring path = base + L"Data\\Language\\PC\\" + entry.code + L".xom";
            DWORD attr = GetFileAttributesW(path.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                found.push_back(entry);
            }
        }
    }
    if (found.empty()) {
        for (const auto& entry : kAll) found.push_back(entry);
    }
    return found;
}

inline bool Load(const wchar_t* path, Settings& out) {
    out = Settings{};
    FillDefaultDisplay(out);
    if (!path || !path[0]) return false;

    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        out.extraTokens.push_back(L"/CONFIG:user.cfg");
        return false;
    }

    DWORD sz = GetFileSize(h, nullptr);
    if (sz == INVALID_FILE_SIZE || sz > 65536) {
        CloseHandle(h);
        return false;
    }
    std::string raw(sz, '\0');
    DWORD rd = 0;
    BOOL ok = (sz == 0) ? TRUE : ReadFile(h, &raw[0], sz, &rd, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    raw.resize(rd);

    // Convert ACP/UTF-8 to wide
    int wlen = MultiByteToWideChar(CP_ACP, 0, raw.c_str(), static_cast<int>(raw.size()), nullptr, 0);
    std::wstring text;
    if (wlen > 0) {
        text.resize(static_cast<size_t>(wlen));
        MultiByteToWideChar(CP_ACP, 0, raw.c_str(), static_cast<int>(raw.size()), &text[0], wlen);
    }

    // Tokenize by whitespace (preserving quoted tokens if any)
    std::vector<std::wstring> tokens;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (text[i] == L' ' || text[i] == L'\t' || text[i] == L'\r' || text[i] == L'\n')) ++i;
        if (i >= text.size()) break;
        size_t start = i;
        bool inQ = false;
        while (i < text.size()) {
            if (text[i] == L'"') inQ = !inQ;
            else if (!inQ && (text[i] == L' ' || text[i] == L'\t' || text[i] == L'\r' || text[i] == L'\n')) break;
            ++i;
        }
        tokens.push_back(text.substr(start, i - start));
    }

    int ssaa = 1;
    bool fxaa = false;
    bool hadConfig = false;

    for (const auto& tok : tokens) {
        if (_wcsnicmp(tok.c_str(), L"/W:", 3) == 0) {
            int v = _wtoi(tok.c_str() + 3);
            if (v >= 640 && v <= 16384) out.width = v;
        } else if (_wcsnicmp(tok.c_str(), L"/H:", 3) == 0) {
            int v = _wtoi(tok.c_str() + 3);
            if (v >= 480 && v <= 16384) out.height = v;
        } else if (_wcsnicmp(tok.c_str(), L"/REFRESH:", 9) == 0) {
            int v = _wtoi(tok.c_str() + 9);
            if (v >= 30 && v <= 500) out.refresh = v;
        } else if (_wcsnicmp(tok.c_str(), L"/SHADOWMAP:", 11) == 0) {
            int v = _wtoi(tok.c_str() + 11);
            if (v == 1024 || v == 2048 || v == 4096 || v == 8192) out.shadowMap = v;
        } else if (_wcsnicmp(tok.c_str(), L"/SSAA:", 6) == 0) {
            int v = _wtoi(tok.c_str() + 6);
            if (v >= 1 && v <= 4) ssaa = v;
        } else if (_wcsicmp(tok.c_str(), L"/FXAA") == 0) {
            fxaa = true;
        } else if (_wcsicmp(tok.c_str(), L"/FS") == 0) {
            out.fullscreen = true;
        } else if (_wcsicmp(tok.c_str(), L"/NOMOVIES") == 0) {
            out.noMovies = true;
        } else if (_wcsicmp(tok.c_str(), L"/NOSOUND") == 0) {
            out.noSound = true;
        } else if (_wcsicmp(tok.c_str(), L"/NOATTRACT") == 0) {
            out.noAttract = true;
        } else if (_wcsicmp(tok.c_str(), L"/LOG:ALL") == 0) {
            out.logAll = true;
        } else if (_wcsicmp(tok.c_str(), L"/DISABLEHARDWAREAA") == 0) {
            out.disableHardwareAA = true;
        } else {
            if (_wcsnicmp(tok.c_str(), L"/CONFIG:", 8) == 0) hadConfig = true;
            out.extraTokens.push_back(tok);
        }
    }

    if (!hadConfig) {
        out.extraTokens.push_back(L"/CONFIG:user.cfg");
    }

    if (ssaa >= 2 && ssaa <= 4) {
        out.aaMode = static_cast<AaMode>(ssaa);
    } else if (fxaa) {
        out.aaMode = AaMode::Fxaa;
    } else {
        out.aaMode = AaMode::Off;
    }
    return true;
}

inline bool Save(const wchar_t* path, const Settings& s) {
    if (!path || !path[0]) return false;

    int ssaa = 1;
    bool fxaa = false;
    switch (s.aaMode) {
    case AaMode::Off:   ssaa = 1; fxaa = false; break;
    case AaMode::Fxaa:  ssaa = 1; fxaa = true;  break;
    case AaMode::Ssaa2: ssaa = 2; fxaa = false; break;
    case AaMode::Ssaa3: ssaa = 3; fxaa = false; break;
    case AaMode::Ssaa4: ssaa = 4; fxaa = false; break;
    }

    wchar_t buf[512]{};
    swprintf_s(buf, L"/W:%d /H:%d /REFRESH:%d /SSAA:%d /SHADOWMAP:%d",
               s.width, s.height, s.refresh, ssaa, s.shadowMap);
    std::wstring line(buf);
    if (s.fullscreen)        line += L" /FS";
    if (s.noMovies)          line += L" /NOMOVIES";
    if (s.noSound)           line += L" /NOSOUND";
    if (s.noAttract)         line += L" /NOATTRACT";
    if (s.logAll)            line += L" /LOG:ALL";
    if (fxaa)                line += L" /FXAA";
    if (s.disableHardwareAA) line += L" /DISABLEHARDWAREAA";

    for (const auto& extra : s.extraTokens) {
        if (!extra.empty()) {
            line += L" ";
            line += extra;
        }
    }

    int len = WideCharToMultiByte(CP_ACP, 0, line.c_str(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return false;
    std::string bytes(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_ACP, 0, line.c_str(), static_cast<int>(line.size()), &bytes[0], len, nullptr, nullptr);

    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wr, nullptr);
    CloseHandle(h);
    return ok && wr == static_cast<DWORD>(bytes.size());
}

} // namespace LocalCfg
