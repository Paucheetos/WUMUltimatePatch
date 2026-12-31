#include "../common/config.h"
#include "crash_handler.h"
#include "wum_patch.h"
#include "dxgi_present.h"
#include "wum_mousefix.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <unknwn.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {
    volatile LONG g_loadingDinput = 0;
    HMODULE g_realDInput8 = nullptr;
    using FnDirectInput8Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    FnDirectInput8Create g_realDirectInput8Create = nullptr;

    HANDLE g_logFile = INVALID_HANDLE_VALUE;
    wchar_t g_exeDir[MAX_PATH]{};
    PatchConfig g_loadedCfg{};
    std::vector<std::wstring> g_enabledPluginsToLoad;

    void PatchLog(const char* fmt, ...) {
        if (g_logFile == INVALID_HANDLE_VALUE) return;
        char buf[1024]{};
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
        va_end(ap);
        if (n > 0) {
            buf[n++] = '\r';
            buf[n++] = '\n';
            DWORD written = 0;
            WriteFile(g_logFile, buf, static_cast<DWORD>(n), &written, nullptr);
        }
    }

    void EnsureRealDInput8() {
        if (g_realDInput8) return;
        while (InterlockedCompareExchange(&g_loadingDinput, 1, 0) != 0) {
            Sleep(0);
        }
        if (!g_realDInput8) {
            wchar_t sysDir[MAX_PATH]{};
            UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
            if (n > 0 && n + 14 < MAX_PATH) {
                wcscat_s(sysDir, L"\\dinput8.dll");
                HMODULE mod = LoadLibraryW(sysDir);
                if (mod) {
                    g_realDirectInput8Create = reinterpret_cast<FnDirectInput8Create>(
                        GetProcAddress(mod, "DirectInput8Create"));
                    MemoryBarrier();
                    g_realDInput8 = mod;
                }
            }
        }
        InterlockedExchange(&g_loadingDinput, 0);
    }

    bool IsGameProcess() {
        wchar_t exePath[MAX_PATH]{};
        DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) return false;
        const wchar_t* base = wcsrchr(exePath, L'\\');
        if (!base) base = wcsrchr(exePath, L'/');
        base = base ? (base + 1) : exePath;
        return _wcsicmp(base, L"wormsmayhem.exe") == 0;
    }

    std::string WideToUtf8(const std::wstring& w) {
        if (w.empty()) return std::string();
        int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (needed <= 0) return std::string();
        std::string out(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], needed, nullptr, nullptr);
        return out;
    }

    void AppendLateLog(const char* fmt, ...) {
        if (!g_exeDir[0]) return;
        std::wstring logPath = std::wstring(g_exeDir) + L"WUM.Patch.log";
        HANDLE h = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        char buf[1024]{};
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
        va_end(ap);
        if (n > 0) {
            buf[n++] = '\r';
            buf[n++] = '\n';
            DWORD written = 0;
            WriteFile(h, buf, static_cast<DWORD>(n), &written, nullptr);
        }
        CloseHandle(h);
    }

    DWORD WINAPI CompanionAsiThread(LPVOID) {
        for (const auto& full : g_enabledPluginsToLoad) {
            SetLastError(0);
            HMODULE hPlug = LoadLibraryW(full.c_str());
            if (hPlug) {
                DxgiPresent::PatchPluginWindowFromDC(hPlug);
            } else {
                DWORD err = GetLastError();
                std::string pathUtf8 = WideToUtf8(full);
                AppendLateLog("[Plugins] FAILED to load %s (GetLastError=%lu / 0x%lX)",
                              pathUtf8.c_str(), static_cast<unsigned long>(err), static_cast<unsigned long>(err));
            }
        }
        return 0;
    }

    void InitPatchSync() {
        if (!Config::GetExeDirW(g_exeDir, MAX_PATH)) return;

        std::wstring logPath = std::wstring(g_exeDir) + L"WUM.Patch.log";
        g_logFile = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

        wchar_t iniPath[MAX_PATH]{};
        Config::GetIniPathW(iniPath, MAX_PATH);

        bool iniFound = Config::Load(iniPath, g_loadedCfg);

        PatchLog("=== WUM Ultimate Patch (unified WUMPatch + WUM.Loader + WUMMouseFix v1.12) ===");
        PatchLog("Process base: 0x%p", GetModuleHandleW(nullptr));
        PatchLog("Config loaded: %s", iniFound ? "yes (WUM.Patch.ini)" : "defaults");

        CrashHandler::Install(g_exeDir, PatchLog);
        WumPatch::Apply(g_loadedCfg, PatchLog);
        WumMouseFix::Install(g_loadedCfg, g_exeDir, PatchLog);

        g_enabledPluginsToLoad.clear();
        std::wstring baseDir(g_exeDir);
        auto discovered = Config::ScanPlugins(g_exeDir);
        if (discovered.empty()) {
            PatchLog("[Plugins] No external .asi plugins found");
        } else {
            for (const auto& rel : discovered) {
                std::string relUtf8 = WideToUtf8(rel);
                if (Config::IsPluginEnabled(g_loadedCfg, rel.c_str())) {
                    PatchLog("[Plugins] Enabled: %s", relUtf8.c_str());
                    g_enabledPluginsToLoad.push_back(baseDir + rel);
                } else {
                    PatchLog("[Plugins] Disabled (skipped): %s", relUtf8.c_str());
                }
            }
        }

        if (g_logFile != INVALID_HANDLE_VALUE) {
            CloseHandle(g_logFile);
            g_logFile = INVALID_HANDLE_VALUE;
        }
    }
}

extern "C" HRESULT WINAPI DirectInput8Create(
    HINSTANCE hinst,
    DWORD dwVersion,
    REFIID riidltf,
    LPVOID* ppvOut,
    LPUNKNOWN punkOuter)
{
    EnsureRealDInput8();
    if (!g_realDirectInput8Create) return E_FAIL;
    return g_realDirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpvReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        if (IsGameProcess()) {
            // Synchronous lock-free patch install so WUM.Loader, Borderless & XSceneCameraFix
            // take effect BEFORE WormsMayhem.exe startup runs.
            InitPatchSync();

            // Load optional third-party .asi plugins outside the loader lock.
            HANDLE t = CreateThread(nullptr, 0, CompanionAsiThread, nullptr, 0, nullptr);
            if (t) CloseHandle(t);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        WumPatch::Shutdown(lpvReserved != nullptr);
    }
    return TRUE;
}
