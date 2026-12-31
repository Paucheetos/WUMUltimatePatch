// Exact port of emiwum/WUMMouseFix v1.12 integrated into WUM Ultimate Patch.
#include "wum_mousefix.h"
#include "hw_cursor_art.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma intrinsic(_ReturnAddress)

namespace {
    // Settings
    float g_sens            = 1.0f;
    int   g_fixScale        = 1;
    int   g_oneToOne        = 1;
    int   g_keepRef         = 1;
    int   g_logOn           = 0;
    int   g_smooth          = 1;
    int   g_fixRecenter     = 1;
    int   g_matchSens       = 1;
    bool  g_hwCursorMode    = false;
    bool  g_rawInputMode    = false;
    bool  g_hudAspectFix    = false;
    volatile LONG g_rawAccumX = 0;
    volatile LONG g_rawAccumY = 0;
    volatile bool g_rawInputSeen = false;
    LONG   g_pushedInFlightX = 0;
    LONG   g_pushedInFlightY = 0;
    double g_uiScaledPendingX = 0.0;
    double g_uiScaledPendingY = 0.0;
    bool   g_trackAimQueue    = false;
    LONG   g_queuedAimX       = 0;
    LONG   g_queuedAimY       = 0;

    // Game addresses (VA) for WormsMayhem.exe (Steam/GOG #1077)
    constexpr DWORD VA_POINTER_AXIS    = 0x6920CC;
    constexpr DWORD VA_MOUSE_RESET     = 0x70098E;
    constexpr DWORD VA_MOUSE_UPDATE    = 0x700524;
    constexpr DWORD VA_GAME_HWND       = 0x9668DC;
    constexpr DWORD VA_POINTER_DEV     = 0x96D188;
    constexpr DWORD VA_UI_MOUSEMSG     = 0x506570;
    constexpr DWORD VA_RECENTER        = 0x701D92;
    constexpr DWORD VA_PUSH_EVENT      = 0x700B45;
    constexpr DWORD VA_FIND_MOUSE      = 0x701348;
    constexpr DWORD VA_MOUSE_TICK      = 0x744C0E;
    constexpr DWORD VA_MOUSE_INIT      = 0x744CFC;
    constexpr DWORD VA_MOUSE_DTOR      = 0x744A2F;
    constexpr DWORD VA_MOUSE_SWITCH    = 0x744AF7;
    constexpr DWORD VA_WP_MOUSE_SELECT = 0x603A00;
    constexpr DWORD VA_UI_MANAGER_PTR  = 0x95B2A4;
    constexpr DWORD VA_BOUNDS_MIN_X    = 0x94966C;
    constexpr DWORD VA_BOUNDS_MIN_Y    = 0x949670;
    constexpr DWORD VA_BOUNDS_MAX_X    = 0x949678;
    constexpr DWORD VA_BOUNDS_MAX_Y    = 0x94967C;

    // Hardware menu cursor state
    WumMouseFix::FnRawShowCursor g_rawShowCursor = nullptr;
    void*            g_mouseEntityPtr   = nullptr;
    volatile DWORD   g_lastMouseTickMs  = 0;
    volatile DWORD   g_lastRecenter     = 0;
    volatile DWORD   g_suppressWmUntilMs = 0;
    volatile bool    g_recSeen          = false;
    bool             g_hwCursorShown    = false;
    bool             g_hwCursorClipped  = false;
    bool             g_suppressNextRecenterDelta = false;
    bool             g_isLoadingCursor  = false;
    int              g_busyFrame        = 0;
    bool             g_forceNextSync    = false;
    POINT            g_lastSyncedPt     = { -99999, -99999 };
    HCURSOR          g_arrowCursor      = nullptr;
    HCURSOR          g_busyCursor       = nullptr;
    HCURSOR          g_customArrow      = nullptr;
    HCURSOR          g_customBusy[4]    = { nullptr, nullptr, nullptr, nullptr };
    int              g_cursorBuiltForH  = 0;
    bool             g_customCursorLogged = false;
    wchar_t          g_patchLogPath[MAX_PATH]{};

    void AppendPatchLog(const char* fmt, ...) {
        if (!g_patchLogPath[0]) return;
        HANDLE h = CreateFileW(g_patchLogPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        char buf[512]{};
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

    // Diagnostics logging
    CRITICAL_SECTION g_cs;
    bool             g_csInit = false;
    FILE*            g_log = nullptr;
    LARGE_INTEGER    g_freq{}, g_t0{};
    volatile LONG    g_lines = 0;
    constexpr LONG   MAX_LINES = 60000;
    HMODULE          g_exe = nullptr;
    DWORD            g_exeSize = 0;

    double NowMs() {
        LARGE_INTEGER n{};
        QueryPerformanceCounter(&n);
        return (double)(n.QuadPart - g_t0.QuadPart) * 1000.0 / (double)g_freq.QuadPart;
    }

    void MfLog(const char* fmt, ...) {
        if (!g_log) return;
        if (InterlockedIncrement(&g_lines) > MAX_LINES) return;
        double ms = NowMs();
        EnterCriticalSection(&g_cs);
        std::fprintf(g_log, "%10.3f T%lu ", ms, (unsigned long)GetCurrentThreadId());
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(g_log, fmt, ap);
        va_end(ap);
        std::fputc('\n', g_log);
        std::fflush(g_log);
        LeaveCriticalSection(&g_cs);
    }

    unsigned Rva(void* p) {
        DWORD_PTR a = (DWORD_PTR)p, b = (DWORD_PTR)g_exe;
        return (a >= b && a < b + g_exeSize) ? (unsigned)(a - b) : 0xFFFFFFFFu;
    }

    struct RateStat {
        const char* name;
        LONG   calls;
        double last, minGap, maxGap, windowStart;
        unsigned caller;
    };

    void RateHit(RateStat& s, void* ra) {
        if (!g_logOn) return;
        double t = NowMs();
        if (s.calls == 0) {
            s.windowStart = t;
            s.minGap = 1e9;
            s.maxGap = 0;
        } else {
            double g = t - s.last;
            if (g < s.minGap) s.minGap = g;
            if (g > s.maxGap) s.maxGap = g;
        }
        s.last = t;
        s.caller = Rva(ra);
        ++s.calls;
        if (t - s.windowStart >= 1000.0) {
            MfLog("%-12s %4ld calls in %.0f ms  gap %.1f..%.1f ms  last caller exe+0x%X",
                  s.name, s.calls, t - s.windowStart, s.calls > 1 ? s.minGap : 0.0, s.maxGap, s.caller);
            s.calls = 0;
        }
    }

    RateStat st_axis     = { "PointerAxis" };
    RateStat st_reset    = { "MouseReset" };
    RateStat st_update   = { "MouseUpdate" };
    RateStat st_tick     = { "CursorTick" };
    RateStat st_recenter = { "Recenter" };

    HWND GetGameHwnd() {
        return *reinterpret_cast<HWND*>(MemUtil::VaToPtr(VA_GAME_HWND));
    }

    void GameSize(double& w, double& h) {
        w = 640.0;
        h = 480.0;
        HWND hw = GetGameHwnd();
        RECT rc{};
        if (hw && GetClientRect(hw, &rc) && rc.right > 0 && rc.bottom > 0) {
            w = rc.right;
            h = rc.bottom;
        }
    }

    bool IsMenuCursorLogicallyActive() {
        if (!g_hwCursorMode || !g_mouseEntityPtr) return false;
        DWORD now = GetTickCount();
        if (g_lastMouseTickMs == 0 || (now - g_lastMouseTickMs) > 200u) return false;
        return true;
    }

    bool IsUiCursorRecentlyActive() {
        DWORD now = GetTickCount();
        return g_lastMouseTickMs != 0 && (now - g_lastMouseTickMs) <= 200u;
    }

    void ClampRawShowCursor(bool show) {
        auto fn = g_rawShowCursor ? g_rawShowCursor : &ShowCursor;
        int c = fn(show ? TRUE : FALSE);
        constexpr int kMaxSteps = 32;
        if (show) {
            for (int i = 0; i < kMaxSteps && c < 0; ++i) {
                int next = fn(TRUE);
                if (next == c) break;
                c = next;
            }
            for (int i = 0; i < kMaxSteps && c > 0; ++i) {
                int next = fn(FALSE);
                if (next == c) break;
                c = next;
            }
        } else {
            for (int i = 0; i < kMaxSteps && c >= 0; ++i) {
                int next = fn(FALSE);
                if (next == c) break;
                c = next;
            }
            for (int i = 0; i < kMaxSteps && c < -1; ++i) {
                int next = fn(TRUE);
                if (next == c) break;
                c = next;
            }
        }
    }

    HCURSOR CreateArgbCursorFromRgba(
        const uint8_t* srcRgba, int srcW, int srcH,
        int dstW, int dstH, int hotX, int hotY)
    {
        if (!srcRgba || srcW <= 0 || srcH <= 0 || dstW < 8 || dstH < 8) return nullptr;
        if (dstW > 128) dstW = 128;
        if (dstH > 128) dstH = 128;
        if (hotX < 0) hotX = 0;
        if (hotX >= dstW) hotX = dstW - 1;
        if (hotY < 0) hotY = 0;
        if (hotY >= dstH) hotY = dstH - 1;

        BITMAPV5HEADER bi{};
        bi.bV5Size        = sizeof(bi);
        bi.bV5Width       = dstW;
        bi.bV5Height      = -dstH; // top-down
        bi.bV5Planes      = 1;
        bi.bV5BitCount    = 32;
        bi.bV5Compression = BI_BITFIELDS;
        bi.bV5RedMask     = 0x00FF0000u;
        bi.bV5GreenMask   = 0x0000FF00u;
        bi.bV5BlueMask    = 0x000000FFu;
        bi.bV5AlphaMask   = 0xFF000000u;

        HDC hdc = GetDC(nullptr);
        void* bits = nullptr;
        HBITMAP hbmColor = CreateDIBSection(hdc, reinterpret_cast<const BITMAPINFO*>(&bi),
                                            DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, hdc);
        if (!hbmColor || !bits) {
            if (hbmColor) DeleteObject(hbmColor);
            return nullptr;
        }

        auto* dst = reinterpret_cast<uint32_t*>(bits);
        const float scaleX = static_cast<float>(srcW) / static_cast<float>(dstW);
        const float scaleY = static_cast<float>(srcH) / static_cast<float>(dstH);

        auto samplePre = [&](int x, int y, float& pr, float& pg, float& pb, float& pa) {
            x = (x < 0) ? 0 : (x >= srcW ? srcW - 1 : x);
            y = (y < 0) ? 0 : (y >= srcH ? srcH - 1 : y);
            const uint8_t* p = srcRgba + (y * srcW + x) * 4;
            float a = static_cast<float>(p[3]);
            float af = a * (1.0f / 255.0f);
            pr = static_cast<float>(p[0]) * af;
            pg = static_cast<float>(p[1]) * af;
            pb = static_cast<float>(p[2]) * af;
            pa = a;
        };

        for (int dy = 0; dy < dstH; ++dy) {
            float sy = (static_cast<float>(dy) + 0.5f) * scaleY - 0.5f;
            int y0 = static_cast<int>(std::floor(sy));
            float fy = sy - static_cast<float>(y0);
            int y1 = y0 + 1;

            for (int dx = 0; dx < dstW; ++dx) {
                float sx = (static_cast<float>(dx) + 0.5f) * scaleX - 0.5f;
                int x0 = static_cast<int>(std::floor(sx));
                float fx = sx - static_cast<float>(x0);
                int x1 = x0 + 1;

                float r00, g00, b00, a00, r10, g10, b10, a10;
                float r01, g01, b01, a01, r11, g11, b11, a11;
                samplePre(x0, y0, r00, g00, b00, a00);
                samplePre(x1, y0, r10, g10, b10, a10);
                samplePre(x0, y1, r01, g01, b01, a01);
                samplePre(x1, y1, r11, g11, b11, a11);

                float w00 = (1.0f - fx) * (1.0f - fy);
                float w10 = fx * (1.0f - fy);
                float w01 = (1.0f - fx) * fy;
                float w11 = fx * fy;

                float pr = r00 * w00 + r10 * w10 + r01 * w01 + r11 * w11;
                float pg = g00 * w00 + g10 * w10 + g01 * w01 + g11 * w11;
                float pb = b00 * w00 + b10 * w10 + b01 * w01 + b11 * w11;
                float pa = a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11;

                uint32_t px = 0;
                if (pa >= 1.5f) {
                    float invA = 255.0f / pa;
                    int r = static_cast<int>(std::lround(pr * invA));
                    int g = static_cast<int>(std::lround(pg * invA));
                    int b = static_cast<int>(std::lround(pb * invA));
                    int a = static_cast<int>(std::lround(pa));
                    r = (r < 0) ? 0 : (r > 255 ? 255 : r);
                    g = (g < 0) ? 0 : (g > 255 ? 255 : g);
                    b = (b < 0) ? 0 : (b > 255 ? 255 : b);
                    a = (a < 0) ? 0 : (a > 255 ? 255 : a);
                    px = (static_cast<uint32_t>(a) << 24) |
                         (static_cast<uint32_t>(r) << 16) |
                         (static_cast<uint32_t>(g) << 8)  |
                         static_cast<uint32_t>(b);
                }
                dst[dy * dstW + dx] = px;
            }
        }

        // Monochrome 1bpp AND mask (all 0s -> DWM uses 32-bit alpha channel in hbmColor)
        int maskStride = ((dstW + 15) / 16) * 2;
        std::vector<BYTE> zeroMask(static_cast<size_t>(maskStride * dstH), 0);
        HBITMAP hbmMask = CreateBitmap(dstW, dstH, 1, 1, zeroMask.data());
        if (!hbmMask) {
            DeleteObject(hbmColor);
            return nullptr;
        }

        ICONINFO ii{};
        ii.fIcon    = FALSE;
        ii.xHotspot = static_cast<DWORD>(hotX);
        ii.yHotspot = static_cast<DWORD>(hotY);
        ii.hbmMask  = hbmMask;
        ii.hbmColor = hbmColor;
        HCURSOR hCur = CreateIconIndirect(&ii);

        DeleteObject(hbmColor);
        DeleteObject(hbmMask);
        return hCur;
    }

    void EnsureCustomCursorsForWindow(HWND hw) {
        if (!hw) return;
        RECT rc{};
        if (!GetClientRect(hw, &rc) || rc.bottom <= 0) return;
        int clientH = rc.bottom;
        if (g_cursorBuiltForH == clientH && g_customArrow) return;

        // Destroy previous custom cursors before rebuilding for a new resolution
        if (g_customArrow) {
            DestroyIcon(g_customArrow);
            g_customArrow = nullptr;
        }
        for (int i = 0; i < 4; ++i) {
            if (g_customBusy[i]) {
                DestroyIcon(g_customBusy[i]);
                g_customBusy[i] = nullptr;
            }
        }

        // Match exact in-game FE.MouseSize (40.0 HUD units out of 480.0 vertical HUD height),
        // keeping within WDDM MPO hardware cursor plane limits (<= 128 px).
        float quadPx = static_cast<float>(clientH) * (HwCursorArt::kQuadHudSize / HwCursorArt::kHudHeight);
        float arrowW = quadPx * (static_cast<float>(HwCursorArt::kArrowW) / HwCursorArt::kArrowQuadW);
        float arrowH = quadPx * (static_cast<float>(HwCursorArt::kArrowH) / HwCursorArt::kArrowQuadH);
        if (arrowH > 128.0f) {
            float k = 128.0f / arrowH;
            arrowW *= k;
            arrowH *= k;
        }
        int dstArrowW = std::max(16, std::min(128, static_cast<int>(std::lround(arrowW))));
        int dstArrowH = std::max(16, std::min(128, static_cast<int>(std::lround(arrowH))));
        int hotX = static_cast<int>(std::lround(HwCursorArt::kArrowHotX * static_cast<float>(dstArrowW) / static_cast<float>(HwCursorArt::kArrowW)));
        int hotY = static_cast<int>(std::lround(HwCursorArt::kArrowHotY * static_cast<float>(dstArrowH) / static_cast<float>(HwCursorArt::kArrowH)));

        g_customArrow = CreateArgbCursorFromRgba(
            HwCursorArt::kArrowRgba, HwCursorArt::kArrowW, HwCursorArt::kArrowH,
            dstArrowW, dstArrowH, hotX, hotY);

        float busyW = quadPx * (static_cast<float>(HwCursorArt::kBusyW) / HwCursorArt::kBusyQuadW);
        float busyH = quadPx * (static_cast<float>(HwCursorArt::kBusyH) / HwCursorArt::kBusyQuadH);
        if (busyH > 128.0f) {
            float k = 128.0f / busyH;
            busyW *= k;
            busyH *= k;
        }
        int dstBusyW = std::max(16, std::min(128, static_cast<int>(std::lround(busyW))));
        int dstBusyH = std::max(16, std::min(128, static_cast<int>(std::lround(busyH))));
        int busyHotX = dstBusyW / 2;
        int busyHotY = dstBusyH / 2;
        for (int i = 0; i < HwCursorArt::kBusyFrames; ++i) {
            g_customBusy[i] = CreateArgbCursorFromRgba(
                HwCursorArt::kBusyRgba[i], HwCursorArt::kBusyW, HwCursorArt::kBusyH,
                dstBusyW, dstBusyH, busyHotX, busyHotY);
        }

        g_cursorBuiltForH = clientH;
        if (!g_customCursorLogged) {
            g_customCursorLogged = true;
            AppendPatchLog("[WUMMouseFix] Custom FE.Mouse hardware cursor built for %dp: arrow=%dx%d hot=(%d,%d) busy=%dx%d ok=%d",
                           clientH, dstArrowW, dstArrowH, hotX, hotY, dstBusyW, dstBusyH, g_customArrow ? 1 : 0);
        }
    }

    HCURSOR CurrentHwCursorHandle() {
        HWND hw = GetGameHwnd();
        if (hw) EnsureCustomCursorsForWindow(hw);

        if (g_isLoadingCursor) {
            HCURSOR hBusy = g_customBusy[g_busyFrame & 3];
            if (hBusy) return hBusy;
            if (!g_busyCursor) g_busyCursor = LoadCursorW(nullptr, IDC_APPSTARTING);
            return g_busyCursor;
        }
        if (g_customArrow) return g_customArrow;
        if (!g_arrowCursor) g_arrowCursor = LoadCursorW(nullptr, IDC_ARROW);
        return g_arrowCursor;
    }

    void ReleaseHardwareCursorClip() {
        if (g_hwCursorClipped) {
            ClipCursor(nullptr);
            g_hwCursorClipped = false;
        }
    }

    void ApplyHardwareCursorVisibility(bool show) {
        if (!g_hwCursorMode) return;
        HWND hw = GetGameHwnd();
        if (!hw || !IsWindow(hw)) return;
        if (GetCurrentThreadId() != GetWindowThreadProcessId(hw, nullptr)) return;

        // Never hide cursor while game window is not foreground (desktop / 2nd monitor)
        if (!show && GetForegroundWindow() != hw) {
            ReleaseHardwareCursorClip();
            g_hwCursorShown = false;
            return;
        }

        if (show) {
            if (!g_hwCursorShown) {
                ClampRawShowCursor(true);
                g_hwCursorShown = true;
            }
            SetCursor(CurrentHwCursorHandle());
        } else {
            ReleaseHardwareCursorClip();
            if (g_hwCursorShown) {
                ClampRawShowCursor(false);
                SetCursor(nullptr);
                g_hwCursorShown = false;
            } else {
                // Ensure cursor stays hidden if Windows/OS re-showed it over the match viewport
                SetCursor(nullptr);
            }
        }
    }

    struct HudLayout {
        double clientW;
        double clientH;
        double effLeft;
        double effW;
        double fullHalfW;
        double fullHalfH;
    };

    bool ComputeHudLayout(HWND hw, HudLayout& out) {
        if (!hw) return false;
        RECT rc{};
        if (!GetClientRect(hw, &rc) || rc.right <= 0 || rc.bottom <= 0) return false;

        double w = static_cast<double>(rc.right);
        double h = static_cast<double>(rc.bottom);
        double aspect = w / h;
        double effLeft = 0.0;
        double effW = w;
        double hudScaleX = aspect * 0.75;
        double hudScaleY = 1.0;

        constexpr double kMaxHudAspect = 16.0 / 9.0;
        constexpr double kMinHudAspect = 4.0 / 3.0;
        if (!g_hudAspectFix && aspect > kMaxHudAspect + 0.01) {
            effW = h * kMaxHudAspect;
            effLeft = (w - effW) * 0.5;
            hudScaleX = 4.0 / 3.0;
            hudScaleY = 1.0;
        } else if (aspect < kMinHudAspect - 0.01) {
            hudScaleY = aspect / kMinHudAspect;
            hudScaleX = hudScaleY;
        }

        out.clientW   = w;
        out.clientH   = h;
        out.effLeft   = effLeft;
        out.effW      = effW;
        out.fullHalfW = hudScaleX * 320.0;
        out.fullHalfH = hudScaleY * 240.0;
        return true;
    }

    void UpdateWeaponPanelClip(HWND hw) {
        if (!g_hwCursorMode) return;
        if (!hw || !IsMenuCursorLogicallyActive() || GetForegroundWindow() != hw) {
            ReleaseHardwareCursorClip();
            return;
        }

        HudLayout hud{};
        if (!ComputeHudLayout(hw, hud)) {
            ReleaseHardwareCursorClip();
            return;
        }

        const float minX = *reinterpret_cast<const float*>(MemUtil::VaToPtr(VA_BOUNDS_MIN_X));
        const float minY = *reinterpret_cast<const float*>(MemUtil::VaToPtr(VA_BOUNDS_MIN_Y));
        const float maxX = *reinterpret_cast<const float*>(MemUtil::VaToPtr(VA_BOUNDS_MAX_X));
        const float maxY = *reinterpret_cast<const float*>(MemUtil::VaToPtr(VA_BOUNDS_MAX_Y));

        if (!std::isfinite(minX) || !std::isfinite(minY) ||
            !std::isfinite(maxX) || !std::isfinite(maxY) ||
            (maxX - minX) < 10.0f || (maxY - minY) < 10.0f)
        {
            ReleaseHardwareCursorClip();
            return;
        }

        // Only confine hardware cursor when the game actively narrows cursor bounds to a
        // sub-rectangle (e.g. RMB Weapon Panel in match). Full-screen menus stay unclipped
        // so the 2nd monitor remains freely accessible.
        const double fullW = hud.fullHalfW * 2.0;
        const double fullH = hud.fullHalfH * 2.0;
        const bool isSubRect = (static_cast<double>(maxX - minX) < fullW * 0.96) ||
                               (static_cast<double>(maxY - minY) < fullH * 0.96);
        if (!isSubRect) {
            ReleaseHardwareCursorClip();
            return;
        }

        double nMinX = std::max(-1.0, std::min(1.0, static_cast<double>(minX) / hud.fullHalfW));
        double nMaxX = std::max(-1.0, std::min(1.0, static_cast<double>(maxX) / hud.fullHalfW));
        double nMinY = std::max(-1.0, std::min(1.0, static_cast<double>(minY) / hud.fullHalfH));
        double nMaxY = std::max(-1.0, std::min(1.0, static_cast<double>(maxY) / hud.fullHalfH));

        LONG cLeft   = static_cast<LONG>(std::floor(hud.effLeft + (nMinX + 1.0) * 0.5 * hud.effW));
        LONG cRight  = static_cast<LONG>(std::ceil (hud.effLeft + (nMaxX + 1.0) * 0.5 * hud.effW)) + 1;
        LONG cTop    = static_cast<LONG>(std::floor((1.0 - nMaxY) * 0.5 * hud.clientH));
        LONG cBottom = static_cast<LONG>(std::ceil ((1.0 - nMinY) * 0.5 * hud.clientH)) + 1;

        cLeft   = std::max<LONG>(0, std::min<LONG>(cLeft, static_cast<LONG>(hud.clientW) - 1));
        cRight  = std::max<LONG>(cLeft + 1, std::min<LONG>(cRight, static_cast<LONG>(hud.clientW)));
        cTop    = std::max<LONG>(0, std::min<LONG>(cTop, static_cast<LONG>(hud.clientH) - 1));
        cBottom = std::max<LONG>(cTop + 1, std::min<LONG>(cBottom, static_cast<LONG>(hud.clientH)));

        POINT tl = { cLeft, cTop };
        POINT br = { cRight, cBottom };
        if (!ClientToScreen(hw, &tl) || !ClientToScreen(hw, &br)) return;

        RECT clipRect = { tl.x, tl.y, br.x, br.y };
        RECT curClip{};
        if (!g_hwCursorClipped || !GetClipCursor(&curClip) || !EqualRect(&curClip, &clipRect)) {
            bool wasClipped = g_hwCursorClipped;
            if (ClipCursor(&clipRect)) {
                g_hwCursorClipped = true;
                if (!wasClipped) {
                    g_forceNextSync = true;
                }
            }
        }
    }

    bool ComputeCursorNormalized(HWND hw, float& outNx, float& outNy) {
        if (!hw) return false;
        POINT pt{};
        if (!GetCursorPos(&pt)) return false;
        if (!ScreenToClient(hw, &pt)) return false;
        HudLayout hud{};
        if (!ComputeHudLayout(hw, hud)) return false;

        double nx = (2.0 * (static_cast<double>(pt.x) - hud.effLeft) / hud.effW) - 1.0;
        double ny = 1.0 - (2.0 * static_cast<double>(pt.y) / hud.clientH);
        if (nx < -1.0) nx = -1.0;
        if (nx >  1.0) nx =  1.0;
        if (ny < -1.0) ny = -1.0;
        if (ny >  1.0) ny =  1.0;
        outNx = static_cast<float>(nx);
        outNy = static_cast<float>(ny);
        return true;
    }

    double SpeedRatio() {
        if (!g_oneToOne) return (double)g_sens;
        double w, h;
        GameSize(w, h);
        return (double)g_sens * 640.0 / w;
    }

    double EffectiveMatchScaleRatio() {
        BYTE* uiMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_UI_MANAGER_PTR));
        double gameScale = 1.0;
        if (uiMgr) {
            float gs = *reinterpret_cast<const float*>(uiMgr + 0xA4);
            if (std::isfinite(gs) && gs > 0.0f && gs < 100.0f) {
                gameScale = static_cast<double>(gs);
            }
        }
        if (!g_fixScale) return gameScale;
        return gameScale * (g_matchSens ? SpeedRatio() : 1.0);
    }

    void ClearPredictionAccumulators() {
        g_pushedInFlightX  = 0;
        g_pushedInFlightY  = 0;
        g_uiScaledPendingX = 0.0;
        g_uiScaledPendingY = 0.0;
        g_queuedAimX       = 0;
        g_queuedAimY       = 0;
    }

    // ------------------------------------------------------------------ fix 1: pointer step size
    using PointerAxis_t = void(__fastcall*)(void* self, void* edx, int dev, int axis, int delta);
    PointerAxis_t orig_PointerAxis = nullptr;

    void __fastcall Hook_PointerAxis(void* self, void* edx, int dev, int axis, int delta) {
        RateHit(st_axis, _ReturnAddress());
        if (g_hwCursorMode && self && (axis == 0 || axis == 1) && IsMenuCursorLogicallyActive()) {
            HWND hw = GetGameHwnd();
            if (hw && GetForegroundWindow() == hw) {
                UpdateWeaponPanelClip(hw);
                float nx = 0.0f, ny = 0.0f;
                if (ComputeCursorNormalized(hw, nx, ny)) {
                    float savedSX = *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x34);
                    float savedSY = *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x38);
                    *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x28) = nx;
                    *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x2C) = ny;
                    *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x34) = 0.0f;
                    *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x38) = 0.0f;
                    orig_PointerAxis(self, edx, dev, axis, delta);
                    *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x34) = savedSX;
                    *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(self) + 0x38) = savedSY;
                    GetCursorPos(&g_lastSyncedPt);
                    g_forceNextSync = false;
                    return;
                }
            }
        }
        if (g_fixScale && self) {
            if (g_oneToOne) {
                double w, h;
                GameSize(w, h);
                *(float*)((BYTE*)self + 0x34) = (float)(g_sens * 2.0 / w);
                *(float*)((BYTE*)self + 0x38) = (float)(g_sens * 2.0 / h);
            } else {
                *(float*)((BYTE*)self + 0x34) = g_sens / 320.0f;
                *(float*)((BYTE*)self + 0x38) = g_sens / 240.0f;
            }
        }
        float bx = 0, by = 0;
        if (g_logOn >= 2 && self) {
            bx = *(float*)((BYTE*)self + 0x28);
            by = *(float*)((BYTE*)self + 0x2C);
        }
        orig_PointerAxis(self, edx, dev, axis, delta);
        if (g_logOn >= 2 && self && axis <= 1) {
            float ax = *(float*)((BYTE*)self + 0x28);
            float ay = *(float*)((BYTE*)self + 0x2C);
            MfLog("Axis %c %+4d  pos x %.4f -> %.4f  y %.4f -> %.4f",
                  axis == 0 ? 'x' : 'y', delta, (double)bx, (double)ax, (double)by, (double)ay);
        }
    }

    // ------------------------------------------------------------------ fix 2: keep last mouse position
    using MouseReset_t = HRESULT(__stdcall*)(void* dev, int index);
    MouseReset_t orig_MouseReset = nullptr;
    void* g_resetDev = nullptr;

    HRESULT __stdcall Hook_MouseReset(void* dev, int index) {
        RateHit(st_reset, _ReturnAddress());
        BYTE* d = (BYTE*)dev;
        int oldX = *(int*)(d + 0xB0), oldY = *(int*)(d + 0xB4);
        HRESULT r = orig_MouseReset(dev, index);
        if (g_keepRef) {
            if (g_resetDev == dev) {
                *(int*)(d + 0xB0) = oldX;
                *(int*)(d + 0xB4) = oldY;
            } else {
                g_resetDev = dev;
            }
        }
        return r;
    }

    // ------------------------------------------------------------------ diagnostics only
    using MouseUpdate_t = HRESULT(__stdcall*)(void* dev, void* out);
    MouseUpdate_t orig_MouseUpdate = nullptr;

    HRESULT __stdcall Hook_MouseUpdate(void* dev, void* out) {
        RateHit(st_update, _ReturnAddress());
        return orig_MouseUpdate(dev, out);
    }

    // ------------------------------------------------------------------ fix 3: cursor sprite / hardware menu cursor
    struct Vec3 { float x, y, z; };
    using SetPos_t         = void(__stdcall*)(void* sprite, Vec3* pos, int flag);
    using MouseTick_t      = HRESULT(__stdcall*)(void* ent, int arg);
    using MouseInit_t      = void(__fastcall*)(void* ent, void* edx);
    using MouseDtor_t      = void(__fastcall*)(void* ent, void* edx);
    using MouseSwitch_t    = void(__fastcall*)(void* ent, void* edx, uint8_t isLoading);

    MouseTick_t   orig_MouseTick   = nullptr;
    MouseInit_t   orig_MouseInit   = nullptr;
    MouseDtor_t   orig_MouseDtor   = nullptr;
    MouseSwitch_t orig_MouseSwitch = nullptr;

    void HideSoftwareSprite(void* ent) {
        if (!ent) return;
        void* sprite = *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(ent) + 0x24);
        if (!sprite) return;
        void** vt = *reinterpret_cast<void***>(sprite);
        if (!vt) return;
        Vec3 offscreen = { -10000.0f, -10000.0f, 0.0f };
        Vec3 zeroScale = { 0.0f, 0.0f, 0.0f };
        auto setPos   = reinterpret_cast<SetPos_t>(vt[0x50 / 4]);
        auto setScale = reinterpret_cast<SetPos_t>(vt[0x58 / 4]);
        if (setPos)   setPos(sprite, &offscreen, 0);
        if (setScale) setScale(sprite, &zeroScale, 0);
    }

    void SyncAbsolutePointerToGame() {
        if (!g_hwCursorMode || !orig_PointerAxis || !IsMenuCursorLogicallyActive()) return;
        HWND hw = GetGameHwnd();
        if (!hw || GetForegroundWindow() != hw) return;

        POINT pt{};
        if (!GetCursorPos(&pt)) return;
        if (!g_forceNextSync && pt.x == g_lastSyncedPt.x && pt.y == g_lastSyncedPt.y) return;

        void* ptrDev = *reinterpret_cast<void**>(MemUtil::VaToPtr(VA_POINTER_DEV));
        if (!ptrDev) return;

        float nx = 0.0f, ny = 0.0f;
        if (!ComputeCursorNormalized(hw, nx, ny)) return;

        float savedSX = *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x34);
        float savedSY = *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x38);
        *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x28) = nx;
        *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x2C) = ny;
        *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x34) = 0.0f;
        *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x38) = 0.0f;
        orig_PointerAxis(ptrDev, nullptr, 0, 0, 0);
        *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x34) = savedSX;
        *reinterpret_cast<float*>(reinterpret_cast<BYTE*>(ptrDev) + 0x38) = savedSY;

        g_lastSyncedPt = pt;
        g_forceNextSync = false;
    }

    void __fastcall Hook_MouseInit(void* ent, void* edx) {
        orig_MouseInit(ent, edx);
        if (g_rawInputMode) {
            InterlockedExchange(&g_rawAccumX, 0);
            InterlockedExchange(&g_rawAccumY, 0);
        }
        ClearPredictionAccumulators();
        if (g_hwCursorMode && ent) {
            g_mouseEntityPtr  = ent;
            g_lastMouseTickMs = GetTickCount();
            g_suppressNextRecenterDelta = true;
            g_isLoadingCursor = (*reinterpret_cast<BYTE*>(reinterpret_cast<BYTE*>(ent) + 0x20) != 0);
            g_busyFrame       = (*reinterpret_cast<BYTE*>(reinterpret_cast<BYTE*>(ent) + 0x48)) & 3;
            g_forceNextSync   = true;
            HideSoftwareSprite(ent);
            HWND hw = GetGameHwnd();
            if (hw && GetForegroundWindow() == hw) {
                ApplyHardwareCursorVisibility(true);
                UpdateWeaponPanelClip(hw);
                SyncAbsolutePointerToGame();
            }
        }
    }

    void __fastcall Hook_MouseDtor(void* ent, void* edx) {
        if (g_rawInputMode) {
            InterlockedExchange(&g_rawAccumX, 0);
            InterlockedExchange(&g_rawAccumY, 0);
        }
        ClearPredictionAccumulators();
        if (g_hwCursorMode && ent == g_mouseEntityPtr) {
            g_mouseEntityPtr  = nullptr;
            g_lastMouseTickMs = 0;
            g_isLoadingCursor = false;
            g_suppressNextRecenterDelta = true;
            DWORD now = GetTickCount();
            g_lastRecenter = now;
            g_suppressWmUntilMs = now + 80u;
            g_recSeen = true;
            ReleaseHardwareCursorClip();
            ApplyHardwareCursorVisibility(false);
        }
        orig_MouseDtor(ent, edx);
    }

    void __fastcall Hook_MouseSwitch(void* ent, void* edx, uint8_t isLoading) {
        orig_MouseSwitch(ent, edx, isLoading);
        if (g_hwCursorMode && ent) {
            g_isLoadingCursor = (isLoading != 0);
            g_busyFrame       = (*reinterpret_cast<BYTE*>(reinterpret_cast<BYTE*>(ent) + 0x48)) & 3;
            HideSoftwareSprite(ent);
            if (IsMenuCursorLogicallyActive()) {
                HWND hw = GetGameHwnd();
                if (hw && GetForegroundWindow() == hw) {
                    ApplyHardwareCursorVisibility(true);
                }
            }
        }
    }

    HRESULT __stdcall Hook_MouseTick(void* ent, int arg) {
        RateHit(st_tick, _ReturnAddress());
        HRESULT r = orig_MouseTick(ent, arg);
        if (ent) {
            g_lastMouseTickMs = GetTickCount();
            if (g_rawInputMode) {
                InterlockedExchange(&g_rawAccumX, 0);
                InterlockedExchange(&g_rawAccumY, 0);
            }
            ClearPredictionAccumulators();
        }
        if (g_hwCursorMode && ent) {
            g_mouseEntityPtr  = ent;
            g_isLoadingCursor = (*reinterpret_cast<BYTE*>(reinterpret_cast<BYTE*>(ent) + 0x20) != 0);
            g_busyFrame       = (*reinterpret_cast<BYTE*>(reinterpret_cast<BYTE*>(ent) + 0x48)) & 3;
            HideSoftwareSprite(ent);
            if (IsMenuCursorLogicallyActive()) {
                HWND hw = GetGameHwnd();
                if (hw && GetForegroundWindow() == hw) {
                    ApplyHardwareCursorVisibility(true);
                    UpdateWeaponPanelClip(hw);
                    SyncAbsolutePointerToGame();
                } else {
                    ReleaseHardwareCursorClip();
                }
            } else {
                ApplyHardwareCursorVisibility(false);
            }
        } else if (g_smooth && ent) {
            BYTE* e = (BYTE*)ent;
            void* sprite = *(void**)(e + 0x24);
            if (sprite) {
                Vec3 v = { *(float*)(e + 0x28) + 14.0f, *(float*)(e + 0x2C) - 14.0f, *(float*)(e + 0x30) };
                SetPos_t setPos = (SetPos_t)(*(void***)sprite)[0x50 / 4];
                setPos(sprite, &v, 0);
            }
        }
        return r;
    }

    // ------------------------------------------------------------------ fix 4b: exact Weapon Panel grid hit-test
    // Vanilla FUN_00603A00 hardcodes col = floor(mx / 46.0), row = floor((186.0 - my) / 50.0),
    // which drifts far off the actual icon grid (center=(140,-10), pitch=41.8, -2.5 deg In_WP tilt,
    // and an 18-unit gap before utility rows 5..6). Map the real HUD cursor through the exact inverse
    // icon-grid transform so hovering any icon's visual bounds selects that exact slot.
    using WeaponPanelSelect_t = void(__fastcall*)(void* self, void* edx);
    WeaponPanelSelect_t orig_WeaponPanelSelect = nullptr;

    void __fastcall Hook_WeaponPanelSelect(void* self, void* edx) {
        if (!self) {
            orig_WeaponPanelSelect(self, edx);
            return;
        }
        BYTE* uiMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_UI_MANAGER_PTR));
        if (!uiMgr) {
            orig_WeaponPanelSelect(self, edx);
            return;
        }

        float* pMx = reinterpret_cast<float*>(uiMgr + 0x9C);
        float* pMy = reinterpret_cast<float*>(uiMgr + 0xA0);
        const float origMx = *pMx;
        const float origMy = *pMy;

        // In hardware cursor mode, (origMx, origMy) IS the exact arrow tip.
        // In vanilla software cursor mode, MouseEntity::Tick draws FE.Mouse centered at (+14, -14),
        // putting the rotated arrow tip ~(+4.0, +0.7) HUD units from (origMx, origMy).
        const float tipMx = g_hwCursorMode ? origMx : (origMx + 4.0f);
        const float tipMy = g_hwCursorMode ? origMy : (origMy + 0.7f);

        // Exact icon layout from WXWeaponPanelLogicEntity::Init (0x6016B0) + In_WP rest rotZ (-0.04360962 rad):
        // Panel root at (140.0, -10.0); local icon centers:
        //   lx(col) = col * 41.8 - 105.9  (col 0..5, cell half-width 20.9 -> left edge -126.8)
        //   ly(row) = 148.5 - row * 41.8  (row 0..4, top edge +169.4)
        //   ly(row) = 130.5 - row * 41.8  (row 5..6, 18.0-unit gap below row 4 -> top edge -57.6, gap mid -48.6)
        constexpr float kPanelCx = 140.0f;
        constexpr float kPanelCy = -10.0f;
        constexpr float kTiltRad = 0.04360962f; // inverse of In_WP -0.04360962 rad CW tilt
        const float cosT = std::cos(kTiltRad);
        const float sinT = std::sin(kTiltRad);

        const float dx = tipMx - kPanelCx;
        const float dy = tipMy - kPanelCy;
        const float lx = dx * cosT - dy * sinT;
        const float ly = dx * sinT + dy * cosT;

        int col = static_cast<int>(std::floor((lx + 126.8f) / 41.8f));
        if (col < 0) col = 0;
        if (col > 5) col = 5;

        int row = 0;
        if (ly < -48.6f) {
            row = 5 + static_cast<int>(std::floor((-57.6f - ly) / 41.8f));
            if (row < 5) row = 5;
            if (row > 6) row = 6;
        } else {
            row = static_cast<int>(std::floor((169.4f - ly) / 41.8f));
            if (row < 0) row = 0;
            if (row > 4) row = 4;
        }

        // Feed exact cell center in vanilla 0x603A00's coordinate space so all original
        // highlight/tooltip/sound logic runs untouched for our exact (col, row).
        *pMx = (static_cast<float>(col) + 0.5f) * 46.0f;
        *pMy = 186.0f - (static_cast<float>(row) + 0.5f) * 50.0f;
        orig_WeaponPanelSelect(self, edx);
        *pMx = origMx;
        *pMy = origMy;
    }

    // ------------------------------------------------------------------ fix 4: in-match speed
    using UiMouseMsg_t = DWORD(__fastcall*)(void* self, void* edx, void* msg);
    UiMouseMsg_t orig_UiMouseMsg = nullptr;
    double g_carryX = 0.0, g_carryY = 0.0;

    short ScaleDelta(short d, double ratio, double& carry) {
        double v = d * ratio + carry;
        double r = (v >= 0) ? (double)(long)(v + 0.5) : -(double)(long)(-v + 0.5);
        carry = v - r;
        if (r > 32767) r = 32767;
        if (r < -32768) r = -32768;
        return (short)r;
    }

    DWORD __fastcall Hook_UiMouseMsg(void* self, void* edx, void* msg) {
        BYTE* m = (BYTE*)msg;
        BYTE* mgr = (BYTE*)self;
        if (g_hwCursorMode && m && *(DWORD*)(m + 0x08) == 2 && IsMenuCursorLogicallyActive()) {
            g_forceNextSync = true;
            SyncAbsolutePointerToGame();
        }
        if (!m || !mgr || *(DWORD*)(m + 0x08) != 0)
            return orig_UiMouseMsg(self, edx, msg);

        short ox = *(short*)(m + 0x10), oy = *(short*)(m + 0x12);
        const bool trackPred = g_rawInputMode && g_rawInputSeen && !IsUiCursorRecentlyActive();
        if (trackPred) {
            if (ox) g_pushedInFlightX -= ox;
            if (oy) g_pushedInFlightY -= oy;
            // Guard against any sign flip/drift if an input event was dropped mid-transition
            if (std::abs(g_pushedInFlightX) > 4096) g_pushedInFlightX = 0;
            if (std::abs(g_pushedInFlightY) > 4096) g_pushedInFlightY = 0;
        }

        if (!g_fixScale) {
            if (trackPred) {
                float gs = *(float*)(mgr + 0xA4);
                double gsd = (std::isfinite(gs) && gs > 0.0f && gs < 100.0f) ? (double)gs : 1.0;
                double sxd = (double)ox * gsd;
                double syd = (double)oy * gsd;
                g_uiScaledPendingX += sxd;
                g_uiScaledPendingY += syd;
                if (g_trackAimQueue) {
                    g_queuedAimX += static_cast<LONG>(std::lround(sxd));
                    g_queuedAimY += static_cast<LONG>(std::lround(syd));
                }
            }
            return orig_UiMouseMsg(self, edx, msg);
        }

        float gameScale = *(float*)(mgr + 0xA4);
        double ratio = (double)gameScale * (g_matchSens ? SpeedRatio() : 1.0);
        if (ratio == 1.0) {
            if (trackPred) {
                g_uiScaledPendingX += (double)ox;
                g_uiScaledPendingY += (double)oy;
                if (g_trackAimQueue) {
                    g_queuedAimX += ox;
                    g_queuedAimY += oy;
                }
            }
            return orig_UiMouseMsg(self, edx, msg);
        }

        short sx = ox ? ScaleDelta(ox, ratio, g_carryX) : 0;
        short sy = oy ? ScaleDelta(oy, ratio, g_carryY) : 0;
        if (trackPred) {
            g_uiScaledPendingX += (double)sx;
            g_uiScaledPendingY += (double)sy;
            if (g_trackAimQueue) {
                g_queuedAimX += sx;
                g_queuedAimY += sy;
            }
        }
        if (ox) *(short*)(m + 0x10) = sx;
        if (oy) *(short*)(m + 0x12) = sy;
        *(float*)(mgr + 0xA4) = 1.0f;
        DWORD r = orig_UiMouseMsg(self, edx, msg);
        *(float*)(mgr + 0xA4) = gameScale;
        *(short*)(m + 0x10) = ox;
        *(short*)(m + 0x12) = oy;
        return r;
    }

    // ------------------------------------------------------------------ fix 6: backward jumps in matches
    struct MouseEvent { BYTE kind; BYTE pad[3]; int axis; int value; };
    using PushEvent_t = void(__fastcall*)(void* dev, void* edx, MouseEvent* ev);
    using Recenter_t = HRESULT(__stdcall*)(void* obj, int cx, int cy);
    using GetSub_t = void*(__stdcall*)(void* obj, int which);
    using FindMouse_t = void*(__cdecl*)(void* x);

    PushEvent_t orig_PushEvent = nullptr;
    Recenter_t  orig_Recenter  = nullptr;
    bool g_ownPush = false;

    struct {
        DWORD t0;
        long wmX, wmY, dropX, dropY, ownX, ownY, devNull, recCalls;
        long posX, negX, posY, negY, negXev;
    } g_mv{};

    void MoveStatsTick() {
        if (!g_logOn) return;
        DWORD now = GetTickCount();
        if (!g_mv.t0) g_mv.t0 = now;
        if (now - g_mv.t0 >= 1000) {
            if (g_mv.wmX || g_mv.wmY || g_mv.ownX || g_mv.ownY || g_mv.dropX || g_mv.dropY) {
                MfLog("Moves/s  WM_MOUSEMOVE x=%ld y=%ld (dropped x=%ld y=%ld)  ours x=%ld y=%ld  recentres=%ld noDevice=%ld"
                      "  | to game: right=%ld left=%ld (left events=%ld) down=%ld up=%ld",
                      g_mv.wmX, g_mv.wmY, g_mv.dropX, g_mv.dropY, g_mv.ownX, g_mv.ownY, g_mv.recCalls, g_mv.devNull,
                      g_mv.posX, g_mv.negX, g_mv.negXev, g_mv.posY, g_mv.negY);
            }
            std::memset(&g_mv, 0, sizeof(g_mv));
            g_mv.t0 = now;
        }
    }

    void __fastcall Hook_PushEvent(void* dev, void* edx, MouseEvent* ev) {
        bool move = ev && ev->kind == 0 && (ev->axis == 0 || ev->axis == 1);
        if (move && !g_ownPush) {
            if (ev->axis == 0) g_mv.wmX += ev->value; else g_mv.wmY += ev->value;
            DWORD now = GetTickCount();
            if (g_hwCursorMode && g_suppressWmUntilMs && static_cast<int>(g_suppressWmUntilMs - now) > 0) {
                if (ev->axis == 0) g_mv.dropX += ev->value; else g_mv.dropY += ev->value;
                MoveStatsTick();
                return;
            }
            if ((g_fixRecenter || (g_rawInputMode && g_rawInputSeen)) &&
                g_recSeen && (DWORD)(now - g_lastRecenter) < 200)
            {
                if (g_logOn >= 2) MfLog("Drop WM  %c %+d", ev->axis == 0 ? 'x' : 'y', ev->value);
                if (ev->axis == 0) g_mv.dropX += ev->value; else g_mv.dropY += ev->value;
                MoveStatsTick();
                return;
            }
        }
        if (move && g_logOn >= 2)
            MfLog("Push %s %c %+d", g_ownPush ? "own" : "WM ", ev->axis == 0 ? 'x' : 'y', ev->value);
        if (move) {
            if (ev->axis == 0) {
                if (ev->value > 0) g_mv.posX += ev->value;
                else { g_mv.negX -= ev->value; ++g_mv.negXev; }
            } else {
                if (ev->value > 0) g_mv.posY += ev->value;
                else g_mv.negY -= ev->value;
            }
        }
        MoveStatsTick();
        orig_PushEvent(dev, edx, ev);
    }

    HRESULT __stdcall Hook_Recenter(void* obj, int cx, int cy) {
        RateHit(st_recenter, _ReturnAddress());
        ++g_mv.recCalls;
        MoveStatsTick();
        if (g_hwCursorMode) {
            if (IsMenuCursorLogicallyActive()) {
                // UI cursor is active (main menu / pause / weapon panel):
                // Do NOT snap Windows cursor back to center; let hardware cursor roam freely!
                // Arm delta suppression so the first recenter after leaving UI never jerks the 3D camera.
                g_suppressNextRecenterDelta = true;
                InterlockedExchange(&g_rawAccumX, 0);
                InterlockedExchange(&g_rawAccumY, 0);
                ClearPredictionAccumulators();
                return 0;
            }
            ApplyHardwareCursorVisibility(false);
            if (g_suppressNextRecenterDelta) {
                // First recenter after closing Weapon Panel / Pause Menu / regaining focus:
                // silently snap hidden cursor back to (cx, cy) without injecting (p - center) as camera motion!
                g_suppressNextRecenterDelta = false;
                InterlockedExchange(&g_rawAccumX, 0);
                InterlockedExchange(&g_rawAccumY, 0);
                ClearPredictionAccumulators();
                DWORD now = GetTickCount();
                g_lastRecenter = now;
                g_suppressWmUntilMs = now + 80u;
                g_recSeen = true;
                SetCursorPos(cx, cy);
                return 0;
            }
        }
        const bool useRaw = g_rawInputMode && g_rawInputSeen;
        if ((!g_fixRecenter && !useRaw) || !obj) return orig_Recenter(obj, cx, cy);
        DWORD nowRec = GetTickCount();
        bool staleRecenter = !g_recSeen || (nowRec - g_lastRecenter) > 250u;
        g_lastRecenter = nowRec;
        g_recSeen = true;

        int dx = 0, dy = 0;
        if (useRaw) {
            dx = static_cast<int>(InterlockedExchange(&g_rawAccumX, 0));
            dy = static_cast<int>(InterlockedExchange(&g_rawAccumY, 0));
            POINT p{};
            if (GetCursorPos(&p) && (p.x != cx || p.y != cy)) {
                SetCursorPos(cx, cy);
            }
            if (staleRecenter || (dx == 0 && dy == 0)) {
                if (staleRecenter) ClearPredictionAccumulators();
                return 0;
            }
            if (g_logOn >= 2) MfLog("Recenter RAW delta=(%d,%d)", dx, dy);
        } else {
            POINT p{};
            if (!GetCursorPos(&p) || (p.x == cx && p.y == cy)) return 0;
            if (g_logOn >= 2) MfLog("Recenter cursor=(%ld,%ld) centre=(%d,%d)", p.x, p.y, cx, cy);
            SetCursorPos(cx, cy);
            dx = p.x - cx;
            dy = p.y - cy;
        }

        void* sub = ((GetSub_t)(*(void***)obj)[0x3C / 4])(obj, 1);
        void* dev = ((FindMouse_t)MemUtil::VaToPtr(VA_FIND_MOUSE))(sub);
        if (!dev) ++g_mv.devNull;
        if (dev) {
            g_mv.ownX += dx;
            g_mv.ownY += dy;
            if (useRaw) {
                g_pushedInFlightX += dx;
                g_pushedInFlightY += dy;
            }
            g_ownPush = true;
            if (dx) { MouseEvent e = { 0, {0,0,0}, 0, dx }; Hook_PushEvent(dev, nullptr, &e); }
            if (dy) { MouseEvent e = { 0, {0,0,0}, 1, dy }; Hook_PushEvent(dev, nullptr, &e); }
            g_ownPush = false;
        }
        return 0;
    }
}

namespace WumMouseFix {
    void SetRawShowCursorFn(FnRawShowCursor fn) {
        g_rawShowCursor = fn;
    }

    bool IsHardwareCursorEnabled() {
        return g_hwCursorMode;
    }

    bool IsHardwareCursorActive() {
        return IsMenuCursorLogicallyActive();
    }

    bool IsRawInputEnabled() {
        return g_rawInputMode;
    }

    bool IsMatchMouseActive() {
        if (!g_rawInputMode || !g_rawInputSeen) return false;
        HWND hw = GetGameHwnd();
        if (!hw || GetForegroundWindow() != hw) return false;
        if (IsUiCursorRecentlyActive() || g_suppressNextRecenterDelta) return false;
        DWORD now = GetTickCount();
        if (g_suppressWmUntilMs && static_cast<int>(g_suppressWmUntilMs - now) > 0) return false;
        if (!g_recSeen || (now - g_lastRecenter) > 250u) return false;
        return true;
    }

    void GetPendingMatchPixels(double& outScaledX, double& outScaledY) {
        if (!IsMatchMouseActive()) {
            outScaledX = 0.0;
            outScaledY = 0.0;
            return;
        }
        const double scale = EffectiveMatchScaleRatio();
        const LONG rawX = InterlockedCompareExchange(&g_rawAccumX, 0, 0);
        const LONG rawY = InterlockedCompareExchange(&g_rawAccumY, 0, 0);
        outScaledX = g_uiScaledPendingX + static_cast<double>(rawX + g_pushedInFlightX) * scale;
        outScaledY = g_uiScaledPendingY + static_cast<double>(rawY + g_pushedInFlightY) * scale;
    }

    void GetHeadUnbakedPixels(double& outScaledX, double& outScaledY) {
        if (!IsMatchMouseActive()) {
            outScaledX = 0.0;
            outScaledY = 0.0;
            return;
        }
        const double scale  = EffectiveMatchScaleRatio();
        const LONG   rawX   = InterlockedCompareExchange(&g_rawAccumX, 0, 0);
        const LONG   rawY   = InterlockedCompareExchange(&g_rawAccumY, 0, 0);
        const double carryX = g_fixScale ? g_carryX : 0.0;
        const double carryY = g_fixScale ? g_carryY : 0.0;
        outScaledX = static_cast<double>(g_queuedAimX) + carryX + static_cast<double>(rawX + g_pushedInFlightX) * scale;
        outScaledY = static_cast<double>(g_queuedAimY) + carryY + static_cast<double>(rawY + g_pushedInFlightY) * scale;
    }

    void SetAimQueueTracking(bool active) {
        if (g_trackAimQueue != active) {
            g_trackAimQueue = active;
            g_queuedAimX    = 0;
            g_queuedAimY    = 0;
        }
    }

    void OnAimYawDequeued(int uninvertedDx) {
        if (!g_trackAimQueue) return;
        g_queuedAimX -= uninvertedDx;
        if (std::abs(g_queuedAimX) > 2048) g_queuedAimX = 0;
    }

    void OnAimPitchDequeued(int uninvertedDy) {
        if (!g_trackAimQueue) return;
        g_queuedAimY -= uninvertedDy;
        if (std::abs(g_queuedAimY) > 2048) g_queuedAimY = 0;
    }

    void ConsumeTickMatchPixels(double& outBakedScaledX, double& outBakedScaledY) {
        outBakedScaledX = g_uiScaledPendingX;
        outBakedScaledY = g_uiScaledPendingY;
        g_uiScaledPendingX = 0.0;
        g_uiScaledPendingY = 0.0;
    }

    void ResetPendingMatchPixels() {
        ClearPredictionAccumulators();
    }

    void OnRawMouseDelta(LONG dx, LONG dy) {
        if (!g_rawInputMode) return;
        g_rawInputSeen = true;
        HWND hw = GetGameHwnd();
        if (!hw || GetForegroundWindow() != hw) return;
        if (IsUiCursorRecentlyActive() || g_suppressNextRecenterDelta) return;
        DWORD now = GetTickCount();
        if (g_suppressWmUntilMs && static_cast<int>(g_suppressWmUntilMs - now) > 0) return;
        if (dx) InterlockedExchangeAdd(&g_rawAccumX, dx);
        if (dy) InterlockedExchangeAdd(&g_rawAccumY, dy);
    }

    HCURSOR GetHardwareCursorHandle() {
        return CurrentHwCursorHandle();
    }

    void OnFrameHeartbeat() {
        if (!g_hwCursorMode) return;
        HWND hw = GetGameHwnd();
        if (!hw || GetForegroundWindow() != hw) {
            ReleaseHardwareCursorClip();
            return;
        }

        if (IsMenuCursorLogicallyActive()) {
            ApplyHardwareCursorVisibility(true);
            UpdateWeaponPanelClip(hw);
            SyncAbsolutePointerToGame();
        } else {
            ApplyHardwareCursorVisibility(false);
        }
    }

    void OnWindowActivated(bool active) {
        if (g_rawInputMode) {
            InterlockedExchange(&g_rawAccumX, 0);
            InterlockedExchange(&g_rawAccumY, 0);
        }
        ClearPredictionAccumulators();
        if (!g_hwCursorMode) return;
        if (active) {
            g_forceNextSync = true;
            HWND hw = GetGameHwnd();
            if (IsMenuCursorLogicallyActive()) {
                ApplyHardwareCursorVisibility(true);
                UpdateWeaponPanelClip(hw);
                SyncAbsolutePointerToGame();
            } else {
                g_suppressNextRecenterDelta = true;
                ApplyHardwareCursorVisibility(false);
            }
        } else {
            ReleaseHardwareCursorClip();
            g_hwCursorShown = false;
        }
    }

    void Install(const PatchConfig& cfg, const wchar_t* exeDirW, MemUtil::LogFn patchLog) {
        g_hwCursorMode = false;
        g_rawInputMode = false;
        g_rawInputSeen = false;
        g_rawAccumX    = 0;
        g_rawAccumY    = 0;
        ClearPredictionAccumulators();
        if (exeDirW && exeDirW[0]) {
            wcsncpy_s(g_patchLogPath, exeDirW, _TRUNCATE);
            wcsncat_s(g_patchLogPath, L"WUM.Patch.log", _TRUNCATE);
        }
        if (!cfg.mouseFixEnabled) {
            if (patchLog) patchLog("[WUMMouseFix] Disabled by config");
            return;
        }

        g_sens         = cfg.speed;
        g_oneToOne     = cfg.oneToOne ? 1 : 0;
        g_fixScale     = cfg.fixScale ? 1 : 0;
        g_keepRef      = cfg.keepReference ? 1 : 0;
        g_hwCursorMode = cfg.hardwareMenuCursor;
        g_rawInputMode = cfg.rawInputCamera;
        g_hudAspectFix = cfg.hudAspectRatioFix;
        g_smooth       = g_hwCursorMode ? 0 : (cfg.smoothCursor ? 1 : 0);
        g_matchSens    = cfg.matchSensitivity ? 1 : 0;
        g_fixRecenter  = cfg.fixRecenter ? 1 : 0;
        g_logOn        = cfg.mouseFixLog;

        QueryPerformanceFrequency(&g_freq);
        QueryPerformanceCounter(&g_t0);
        if (!g_csInit) {
            InitializeCriticalSection(&g_cs);
            g_csInit = true;
        }

        g_exe = GetModuleHandleW(nullptr);
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(
            reinterpret_cast<BYTE*>(g_exe) + reinterpret_cast<IMAGE_DOS_HEADER*>(g_exe)->e_lfanew);
        g_exeSize = nt->OptionalHeader.SizeOfImage;

        if (g_logOn && exeDirW) {
            std::wstring logPath = std::wstring(exeDirW) + L"mousefix.log";
            g_log = _wfopen(logPath.c_str(), L"w");
        }

        if (patchLog) {
            patchLog("[WUMMouseFix] v1.12 active: HwMenuCursor=%d RawInput=%d Speed=%.2f OneToOne=%d FixScale=%d KeepRef=%d Smooth=%d MatchSens=%d FixRecenter=%d Log=%d",
                     g_hwCursorMode ? 1 : 0, g_rawInputMode ? 1 : 0, (double)g_sens, g_oneToOne, g_fixScale, g_keepRef, g_smooth, g_matchSens, g_fixRecenter, g_logOn);
        }
        MfLog("mousefix v1.12 (integrated). HwMenuCursor=%d Speed=%.3f OneToOne=%d FixScale=%d KeepReference=%d SmoothCursor=%d MatchSensitivity=%d FixRecenter=%d",
              g_hwCursorMode ? 1 : 0, (double)g_sens, g_oneToOne, g_fixScale, g_keepRef, g_smooth, g_matchSens, g_fixRecenter);

        static const BYTE exp_6920CC[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x74 };
        static const BYTE exp_70098E[] = { 0x55, 0x8B, 0xEC, 0x51, 0x51 };
        static const BYTE exp_700524[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x58 };
        static const BYTE exp_744C0E[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C };
        static const BYTE exp_744CFC[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x1C };
        static const BYTE exp_744A2F[] = { 0x56, 0x8B, 0xF1, 0xC7, 0x06, 0x08, 0x5F, 0x8A, 0x00 };
        static const BYTE exp_744AF7[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18 };
        static const BYTE exp_603A00[] = { 0x83, 0xEC, 0x08, 0xA1, 0xA4, 0xB2, 0x95, 0x00 };
        static const BYTE exp_506570[] = { 0x83, 0xEC, 0x2C, 0x55, 0x8B, 0x6C, 0x24, 0x34 };
        static const BYTE exp_700B45[] = { 0x56, 0x8B, 0xF1, 0x57, 0x8D, 0xBE, 0xAC, 0x00, 0x00, 0x00 };
        static const BYTE exp_701D92[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10 };

        MemUtil::InstallDetour(VA_POINTER_AXIS, exp_6920CC, 6, (void*)Hook_PointerAxis, (void**)&orig_PointerAxis, patchLog);
        MemUtil::InstallDetour(VA_MOUSE_RESET,  exp_70098E, 5, (void*)Hook_MouseReset,  (void**)&orig_MouseReset,  patchLog);
        MemUtil::InstallDetour(VA_UI_MOUSEMSG,  exp_506570, 8, (void*)Hook_UiMouseMsg,  (void**)&orig_UiMouseMsg,  patchLog);
        if (MemUtil::InstallDetour(VA_PUSH_EVENT, exp_700B45, 10, (void*)Hook_PushEvent, (void**)&orig_PushEvent, patchLog)) {
            MemUtil::InstallDetour(VA_RECENTER, exp_701D92, 6, (void*)Hook_Recenter, (void**)&orig_Recenter, patchLog);
        }
        MemUtil::InstallDetour(VA_MOUSE_TICK, exp_744C0E, 6, (void*)Hook_MouseTick, (void**)&orig_MouseTick, patchLog);
        bool okWpSel = MemUtil::InstallDetour(VA_WP_MOUSE_SELECT, exp_603A00, 8, (void*)Hook_WeaponPanelSelect, (void**)&orig_WeaponPanelSelect, patchLog);
        if (patchLog) {
            patchLog("[WUMMouseFix] Exact WeaponPanel grid hit-test fix: %s", okWpSel ? "active" : "skipped");
        }
        if (g_hwCursorMode) {
            bool okInit   = MemUtil::InstallDetour(VA_MOUSE_INIT,   exp_744CFC, 6, (void*)Hook_MouseInit,   (void**)&orig_MouseInit,   patchLog);
            bool okDtor   = MemUtil::InstallDetour(VA_MOUSE_DTOR,   exp_744A2F, 9, (void*)Hook_MouseDtor,   (void**)&orig_MouseDtor,   patchLog);
            bool okSwitch = MemUtil::InstallDetour(VA_MOUSE_SWITCH, exp_744AF7, 6, (void*)Hook_MouseSwitch, (void**)&orig_MouseSwitch, patchLog);
            if (!okInit || !okDtor || !okSwitch) {
                g_hwCursorMode = false;
                if (patchLog) patchLog("[WUMMouseFix] Hardware menu cursor hooks incomplete (init=%d dtor=%d sw=%d), disabled",
                                       okInit ? 1 : 0, okDtor ? 1 : 0, okSwitch ? 1 : 0);
            } else if (patchLog) {
                patchLog("[WUMMouseFix] Hardware menu cursor active (0 ms MPO cursor plane)");
            }
        }
        if (g_logOn) {
            MemUtil::InstallDetour(VA_MOUSE_UPDATE, exp_700524, 6, (void*)Hook_MouseUpdate, (void**)&orig_MouseUpdate, patchLog);
        }
    }
}
