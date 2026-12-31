#include "wum_patch.h"
#include "dxgi_present.h"
#include "smooth_camera.h"
#include "wum_mousefix.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <mmsystem.h>
#include <string>

#pragma comment(lib, "winmm.lib")

// FPS limiter & background audio state (QPC-based SwapBuffers IAT hook)
using FnSwapBuffers = BOOL(WINAPI*)(HDC);
static FnSwapBuffers g_origSwapBuffers = nullptr;
static LARGE_INTEGER g_qpcFreq{};
static double        g_targetTicks = 0.0;
static double        g_nextFrameTime = 0.0;
static bool          g_timerPeriodActive = false;
static bool          g_muteInBgEnabled   = false;
static bool          g_bgAudioMuted      = false;

// GameLanguage startup override (GameApp::SetLanguage at 0x4D43C0)
using FnSetLanguage = void(__thiscall*)(void* thisPtr, int langId);
static FnSetLanguage g_origSetLanguage     = nullptr;
static int           g_forcedGameLangId    = -1;
static bool          g_gameLangApplied     = false;
static uintptr_t     g_startupLangRetAddr  = 0;
static MemUtil::LogFn g_patchLog           = nullptr;

static void __fastcall Hook_SetLanguage(void* thisPtr, void* /*edx*/, int langId) {
    void* retAddr = _ReturnAddress();
    if (g_forcedGameLangId >= 0 && g_forcedGameLangId < 13 &&
        (!g_gameLangApplied || reinterpret_cast<uintptr_t>(retAddr) == g_startupLangRetAddr))
    {
        g_gameLangApplied = true;
        if (g_patchLog && langId != g_forcedGameLangId) {
            g_patchLog("[WUM.Patch] GameLanguage override applied: id=%d (was %d)",
                       g_forcedGameLangId, langId);
        }
        langId = g_forcedGameLangId;
    }
    if (g_origSetLanguage) {
        g_origSetLanguage(thisPtr, langId);
    }
}

static void ApplyBackgroundAudioMute(bool shouldMute);

static bool IsGameWindowUnfocused() {
    HWND gameHw = *reinterpret_cast<HWND*>(MemUtil::VaToPtr(0x9668DC));
    if (!gameHw || !IsWindow(gameHw)) return false;
    return IsIconic(gameHw) || (GetForegroundWindow() != gameHw);
}

static BOOL WINAPI Hook_SwapBuffers(HDC hdc) {
    // Rendering for this frame is complete; restore exact 50 Hz vanilla camera pose before next logic tick
    SmoothCamera::RestoreLogicPose();
    WumMouseFix::OnFrameHeartbeat();
    if (g_muteInBgEnabled) {
        ApplyBackgroundAudioMute(IsGameWindowUnfocused());
    }

    BOOL res = FALSE;
    if (DxgiPresent::IsActiveForDC(hdc)) {
        if (DxgiPresent::EnsureWglHook(hdc)) {
            res = g_origSwapBuffers ? g_origSwapBuffers(hdc) : FALSE;
        } else {
            res = DxgiPresent::PresentNow(hdc);
        }
    } else {
        res = g_origSwapBuffers ? g_origSwapBuffers(hdc) : FALSE;
    }

    if (g_targetTicks > 0.0 && g_qpcFreq.QuadPart > 0) {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        double cur = static_cast<double>(now.QuadPart);
        double next = g_nextFrameTime + g_targetTicks;
        double maxLag = g_targetTicks * 1.5;
        if (g_nextFrameTime == 0.0 || (cur - g_nextFrameTime) > maxLag || (g_nextFrameTime - cur) > maxLag) {
            // First frame or real hitch (>1.5 frames late): reset phase immediately with
            // zero extra stall and zero uncapped catch-up burst above the FPS limit.
            g_nextFrameTime = cur;
        } else {
            g_nextFrameTime = next;
            while (cur < g_nextFrameTime) {
                double remMs = (g_nextFrameTime - cur) * 1000.0 / static_cast<double>(g_qpcFreq.QuadPart);
                if (remMs > 2.5) {
                    Sleep(1);
                } else {
                    _mm_pause();
                }
                QueryPerformanceCounter(&now);
                cur = static_cast<double>(now.QuadPart);
            }
        }
    }
    return res;
}

static bool InstallIatHook(const char* targetDll, const char* targetFunc, void* hookFn, void** origOut) {
    BYTE* base = MemUtil::ExeBase();
    if (!base) return false;
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const auto& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!impDir.VirtualAddress || !impDir.Size) return false;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
    for (; desc->Name; ++desc) {
        const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(dllName, targetDll) != 0) continue;

        auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA32*>(
            base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + desc->FirstThunk);

        for (; origThunk->u1.AddressOfData; ++origThunk, ++iatThunk) {
            if (IMAGE_SNAP_BY_ORDINAL32(origThunk->u1.Ordinal)) continue;
            auto* impByName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                base + origThunk->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(impByName->Name), targetFunc) == 0) {
                DWORD oldProt = 0;
                if (VirtualProtect(&iatThunk->u1.Function, sizeof(DWORD), PAGE_READWRITE, &oldProt)) {
                    if (origOut) *origOut = reinterpret_cast<void*>(iatThunk->u1.Function);
                    iatThunk->u1.Function = reinterpret_cast<DWORD>(hookFn);
                    VirtualProtect(&iatThunk->u1.Function, sizeof(DWORD), oldProt, &oldProt);
                    return true;
                }
                return false;
            }
        }
    }
    return false;
}

static bool InstallSwapBuffersIatHook() {
    return InstallIatHook("GDI32.dll", "SwapBuffers",
                          reinterpret_cast<void*>(&Hook_SwapBuffers),
                          reinterpret_cast<void**>(&g_origSwapBuffers));
}

// FixWindowKeys & HardwareMenuCursor hooks (PrintScreen, Win key, clamped ShowCursor, cursor release)
using FnShowCursor  = int(WINAPI*)(BOOL);
using FnXOglWndProc = LRESULT(CALLBACK*)(HWND, UINT, WPARAM, LPARAM);
static FnShowCursor  g_origShowCursor       = nullptr;
static FnXOglWndProc orig_XOglWndProc       = nullptr;
static bool          g_fixWindowKeysEnabled = false;

static int WINAPI Hook_ShowCursor(BOOL bShow) {
    if (WumMouseFix::IsHardwareCursorEnabled()) {
        if (WumMouseFix::IsHardwareCursorActive()) {
            bShow = TRUE;
        }
    }
    FnShowCursor fn = g_origShowCursor ? g_origShowCursor : &ShowCursor;
    int c = fn(bShow);
    constexpr int kMaxSteps = 32;
    if (bShow) {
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
    return c;
}

static LRESULT CALLBACK Hook_XOglWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    if (WumMouseFix::IsRawInputEnabled() && hWnd) {
        static HWND s_rawRegHwnd = nullptr;
        if (s_rawRegHwnd != hWnd) {
            RAWINPUTDEVICE rid{};
            rid.usUsagePage = 0x01; // HID_USAGE_PAGE_GENERIC
            rid.usUsage     = 0x02; // HID_USAGE_GENERIC_MOUSE
            rid.dwFlags     = 0;
            rid.hwndTarget  = hWnd;
            if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
                s_rawRegHwnd = hWnd;
            }
        }
    }

    switch (uMsg) {
    case WM_INPUT:
        if (WumMouseFix::IsRawInputEnabled()) {
            RAWINPUT ri{};
            UINT sz = sizeof(ri);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT,
                                &ri, &sz, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1))
            {
                if (ri.header.dwType == RIM_TYPEMOUSE &&
                    (ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0 &&
                    (ri.data.mouse.lLastX != 0 || ri.data.mouse.lLastY != 0))
                {
                    WumMouseFix::OnRawMouseDelta(ri.data.mouse.lLastX, ri.data.mouse.lLastY);
                }
            }
        }
        break;

    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
        if (g_fixWindowKeysEnabled &&
            (wParam == VK_SNAPSHOT || wParam == VK_LWIN || wParam == VK_RWIN || wParam == VK_APPS))
        {
            return DefWindowProcW(hWnd, uMsg, wParam, lParam);
        }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            LRESULT res = orig_XOglWndProc ? orig_XOglWndProc(hWnd, uMsg, WA_INACTIVE, lParam) : 0;
            WumMouseFix::OnWindowActivated(false);
            if (g_muteInBgEnabled) {
                ApplyBackgroundAudioMute(true);
            }
            if (g_fixWindowKeysEnabled || WumMouseFix::IsHardwareCursorEnabled()) {
                if (GetCapture() == hWnd) {
                    ReleaseCapture();
                }
                ClipCursor(nullptr);
                Hook_ShowCursor(TRUE);
            }
            return res;
        } else if ((LOWORD(wParam) == WA_ACTIVE || LOWORD(wParam) == WA_CLICKACTIVE) && HIWORD(wParam) == 0) {
            LRESULT res = orig_XOglWndProc ? orig_XOglWndProc(hWnd, uMsg, wParam, lParam) : 0;
            WumMouseFix::OnWindowActivated(true);
            if (g_muteInBgEnabled) {
                ApplyBackgroundAudioMute(false);
            }
            return res;
        }
        break;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            if (GetForegroundWindow() != hWnd) {
                if (g_fixWindowKeysEnabled || WumMouseFix::IsHardwareCursorEnabled()) {
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                    return TRUE;
                }
            } else if (WumMouseFix::IsHardwareCursorEnabled()) {
                if (WumMouseFix::IsHardwareCursorActive()) {
                    SetCursor(WumMouseFix::GetHardwareCursorHandle());
                } else {
                    SetCursor(nullptr);
                }
                return TRUE;
            }
        }
        break;
    }
    return orig_XOglWndProc ? orig_XOglWndProc(hWnd, uMsg, wParam, lParam) : DefWindowProcW(hWnd, uMsg, wParam, lParam);
}

// File-scope globals used directly by MSVC inline __asm code caves
static const char* g_wumDataPath = "Data2";
static DWORD g_XString__XString = 0x638101;
static DWORD g_XString__RemoveInstance = 0x6380B8;
static DWORD g_XString__FreeRep = 0x637DB4;
static DWORD g_XomGetApp = 0x692DA7;

static int   g_wumWidth = 800;
static int   g_wumHeight = 600;
static float g_wumAspectRatioX = 4.0f / 3.0f;
static float g_wumAspectRatioY = 3.0f / 4.0f;
static float g_wumApertureValue = 12.7f;
static float g_wxfeZBufferScaleXY = 2000.0f;
static DWORD g_setFromSceneCameraExit = 0x6E1F83;

// Exact port of heatray/WUMPatch source/loader.cpp
static void __declspec(naked) InitOptionalPathsCodeCave() {
    __asm {
        push    g_wumDataPath
        lea     ecx, dword ptr ss:[esp+0x8]
        call    g_XString__XString
        mov     dword ptr ss:[esp+0x10], 0x1
        call    g_XomGetApp
        mov     ecx, dword ptr ds:[eax]
        lea     edx, dword ptr ss:[esp+0x4]
        push    edx
        push    eax
        mov     eax, dword ptr ds:[ecx+0xC]
        call    eax
        mov     dword ptr ss:[esp+0x10], esi
        lea     ecx, dword ptr ss:[esp+0x4]
        call    g_XString__RemoveInstance
        mov     ecx, dword ptr ss:[esp+0x4]
        add     ecx, 0xFFFFFFFA
        mov     edx, 0xFFFF
        add     word ptr ds:[ecx], dx
        movzx   eax, word ptr ds:[ecx]
        test    eax, eax
        jne     InitPathsEnd
        call    g_XString__FreeRep
    InitPathsEnd:
        mov     ecx, dword ptr ss:[esp+0x8]
        pop     esi
        mov     dword ptr fs:[0x0], ecx
        add     esp, 0x10
        ret
    }
}

// Exact port of heatray/WUMPatch source/patch.cpp
static void __declspec(naked) AspectRatioCodeCave() {
    __asm {
        mov     ecx, dword ptr ds:[0x9795A4]
        mov     ecx, [ecx+0x28]
        mov     g_wumWidth, ecx
        mov     ecx, dword ptr ds:[0x9795A4]
        mov     ecx, [ecx+0x2C]
        mov     g_wumHeight, ecx
        fild    dword ptr ds:[g_wumHeight]
        fild    dword ptr ds:[g_wumWidth]
        fdivp   st(1), st(0)
        fld     dword ptr ds:[g_wumAspectRatioY]
        fcomip  st(0), st(1)
        fstp    st(0)
        jne     Hor
        jmp     Exit

    Hor:
        jb      Vert
        fild    dword ptr ds:[g_wumWidth]
        fild    dword ptr ds:[g_wumHeight]
        fdivp   st(1), st(0)
        fstp    dword ptr ds:[g_wumAspectRatioX]
        jmp     Exit

    Vert:
        fild    dword ptr ds:[g_wumHeight]
        fild    dword ptr ds:[g_wumWidth]
        fdivp   st(1), st(0)
        fstp    dword ptr ds:[g_wumAspectRatioY]

    Exit:
        retn    8
    }
}

// Exact port of heatray/WUMPatch source/patch.cpp
static void __declspec(naked) SetFromSceneCameraCodeCave() {
    // Frustum.X = 25.4/2 * Aperture.Y * W/H
    // Frustum.Y = 25.4/2 * Aperture.X * H/W
    __asm {
        fld     dword ptr ds:[g_wumApertureValue]
        fld     dword ptr ds:[g_wumAspectRatioX]
        fmul    dword ptr ds:[eax+0x30]
        fmul    st(0), st(1)
        fstp    dword ptr ss:[ebp+0xC]
        fld     dword ptr ds:[g_wumAspectRatioY]
        fmul    dword ptr ds:[eax+0x2C]
        fmul    st(0), st(1)
        fstp    dword ptr ss:[ebp-4]
        fstp    st(0)
        push    edi
        mov     ecx, esi
        mov     byte ptr ds:[esi+0x11C], 0
        jmp     g_setFromSceneCameraExit
    }
}

// Weapon charge sound fix (PowerbarMeterEntity::CreateChargeSound / HandleMessage)
namespace {
    constexpr DWORD VA_CREATE_CHARGE_SFX    = 0x5F5C70;
    constexpr DWORD VA_POWERBAR_HANDLE_MSG  = 0x5F6310;
    constexpr DWORD VA_GET_ACTIVE_WORM_DATA = 0x5B26A0;
    constexpr DWORD VA_GET_XSOUND           = 0x6F9050;
    constexpr DWORD VA_XSOUND_CREATE_SOUND  = 0x6F98C0;
    constexpr DWORD VA_XSOUND_PLAY_SOUND_3D = 0x6F9A00;
    constexpr DWORD VA_CURSOR_GONG_PUSH     = 0x55264C;
    constexpr DWORD VA_STR_WEAPONS_GONG     = 0x854484;
    constexpr DWORD VA_STR_GLOBAL_FEERROR   = 0x85B378;

    constexpr DWORD IAT_FMOD_GET_EVENT      = 0x8156FC;
    constexpr DWORD IAT_FMOD_EVENT_START    = 0x815708;
    constexpr DWORD IAT_FMOD_SET_PROP_IDX   = 0x81571C;
    constexpr DWORD IAT_FMOD_GET_PROP_IDX   = 0x815720;
    constexpr DWORD IAT_FMOD_GET_STATE      = 0x815728;
    constexpr DWORD IAT_FMOD_SET_3D_ATTR    = 0x81573C;

    constexpr int   FMOD_EVENTPROPERTY_VOLUME         = 1;
    constexpr int   FMOD_EVENTPROPERTY_MODE           = 14;
    constexpr int   FMOD_EVENTPROPERTY_3D_ROLLOFF     = 16;
    constexpr int   FMOD_EVENTPROPERTY_3D_MAXDISTANCE = 18;
    constexpr unsigned int FMOD_2D                    = 0x00000008u;
    constexpr unsigned int FMOD_3D_LINEARROLLOFF      = 0x00200000u;
    constexpr unsigned int FMOD_EVENT_STATE_PLAYING   = 0x08u;

    using FnGetActiveWormData     = void*(__cdecl*)();
    using FnGetXSound             = void*(__cdecl*)();
    using FnSoundStop             = HRESULT(__stdcall*)(void*);
    using FnSoundRelease          = ULONG(__stdcall*)(void*);

    using FnFmodGetEvent          = int(__stdcall*)(void* evSys, const char* name, unsigned int mode, void** outEvent);
    using FnFmodEventStart        = int(__stdcall*)(void* ev);
    using FnFmodEventSetPropByIdx = int(__stdcall*)(void* ev, int idx, void* val, bool thisInstance);
    using FnFmodEventGetPropByIdx = int(__stdcall*)(void* ev, int idx, void* val, bool thisInstance);
    using FnFmodEventGetState     = int(__stdcall*)(void* ev, unsigned int* state);
    using FnFmodEventSet3DAttr    = int(__stdcall*)(void* ev, const float* pos, const float* vel, const float* orient);

    using FnCreateChargeSound     = void(__fastcall*)(void* self, void* edx);
    using FnPowerbarHandleMessage = HRESULT(__stdcall*)(void* self, void* msg);
    using FnXSoundCreateSound     = HRESULT(__stdcall*)(void* xsound, const char* name, void** outSfx);
    using FnXSoundPlaySound3D     = HRESULT(__stdcall*)(void* xsound, const char* name, const float* pos, float vol);

    FnCreateChargeSound     orig_CreateChargeSound     = nullptr;
    FnPowerbarHandleMessage orig_PowerbarHandleMessage = nullptr;
    FnXSoundCreateSound     orig_XSoundCreateSound     = nullptr;
    FnXSoundPlaySound3D     orig_XSoundPlaySound3D     = nullptr;

    template <typename Fn>
    Fn ReadIatFn(DWORD iatVa) {
        return *reinterpret_cast<Fn*>(MemUtil::VaToPtr(iatVa));
    }

    bool g_chargeSoundPending = false;

    void __fastcall Hook_CreateChargeSound(void* self, void* edx) {
        auto** pSfxSlot = reinterpret_cast<void**>(reinterpret_cast<BYTE*>(self) + 0xC0);
        if (*pSfxSlot != nullptr) {
            void* oldSfx = *pSfxSlot;
            auto** vt = *reinterpret_cast<void***>(oldSfx);
            if (vt) {
                auto stopFn = reinterpret_cast<FnSoundStop>(vt[0x14 / 4]);
                auto releaseFn = reinterpret_cast<FnSoundRelease>(vt[0x08 / 4]);
                if (stopFn) stopFn(oldSfx);
                if (releaseFn) releaseFn(oldSfx);
            }
            *pSfxSlot = nullptr;
        }

        int weaponId = -1;
        auto getWorm = reinterpret_cast<FnGetActiveWormData>(MemUtil::VaToPtr(VA_GET_ACTIVE_WORM_DATA));
        if (getWorm) {
            void* worm = getWorm();
            if (worm) {
                weaponId = *reinterpret_cast<int*>(reinterpret_cast<BYTE*>(worm) + 0xF4);
            }
        }

        const char* fullName = "WormsX/Master/weapons/RocketPowerUp";
        if (weaponId == 0x0D) {
            fullName = "WormsX/Master/weapons/HomingMissilePowerUp";
        } else if (weaponId == 0x1A) {
            fullName = "WormsX/Master/weapons/BowCreak";
        }

        orig_CreateChargeSound(self, edx);

        void* sfx = *pSfxSlot;
        void* ev = sfx ? *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(sfx) + 0x18) : nullptr;

        if (sfx != nullptr && ev == nullptr) {
            auto getXSound = reinterpret_cast<FnGetXSound>(MemUtil::VaToPtr(VA_GET_XSOUND));
            void* xs = getXSound ? getXSound() : nullptr;
            void* evSys = xs ? *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(xs) + 0x14) : nullptr;
            auto fmodGetEvent = ReadIatFn<FnFmodGetEvent>(IAT_FMOD_GET_EVENT);
            if (evSys && fmodGetEvent) {
                void* fetched = nullptr;
                if (fmodGetEvent(evSys, fullName, 0 /* FMOD_EVENT_DEFAULT */, &fetched) == 0 && fetched != nullptr) {
                    ev = fetched;
                    *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(sfx) + 0x18) = ev;
                }
            }
        }

        if (ev != nullptr) {
            auto getProp = ReadIatFn<FnFmodEventGetPropByIdx>(IAT_FMOD_GET_PROP_IDX);
            auto setProp = ReadIatFn<FnFmodEventSetPropByIdx>(IAT_FMOD_SET_PROP_IDX);
            float origVol = -1.0f;
            if (getProp) {
                getProp(ev, FMOD_EVENTPROPERTY_VOLUME, &origVol, true);
            }
            if (setProp) {
                unsigned int mode2d = FMOD_2D;
                setProp(ev, FMOD_EVENTPROPERTY_MODE, &mode2d, true);
                if (origVol >= 0.0f && origVol < 0.99f) {
                    float vol = 1.0f;
                    setProp(ev, FMOD_EVENTPROPERTY_VOLUME, &vol, true);
                }
            }
        }

        g_chargeSoundPending = true;
    }

    HRESULT __stdcall Hook_PowerbarHandleMessage(void* self, void* msg) {
        g_chargeSoundPending = false;
        HRESULT hr = orig_PowerbarHandleMessage(self, msg);
        if (g_chargeSoundPending) {
            g_chargeSoundPending = false;
            void* sfx = *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(self) + 0xC0);
            void* ev = sfx ? *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(sfx) + 0x18) : nullptr;
            if (ev != nullptr) {
                auto getState = ReadIatFn<FnFmodEventGetState>(IAT_FMOD_GET_STATE);
                auto startFn  = ReadIatFn<FnFmodEventStart>(IAT_FMOD_EVENT_START);
                unsigned int state = 0;
                if (getState) getState(ev, &state);
                if ((state & FMOD_EVENT_STATE_PLAYING) == 0 && startFn) {
                    startFn(ev);
                }
            }
        }
        return hr;
    }

    // Per-event FMOD Designer property fixes for confirmed WormsX.fev / entity audio bugs:
    // - weapons/SheepHeld:           LOGROLLOFF + vol 0.346 -> LINEARROLLOFF + vol 1.0 + maxD 1200 (was 2.3% @ d=150)
    // - weapons/SheepRunLoop:        LOGROLLOFF + maxD 500  -> LINEARROLLOFF + maxD 1200 (was 3.3% @ d=150)
    // - weapons/DepthCharge:         LOGROLLOFF + minD 1    -> LINEARROLLOFF (was 0.33% @ d=150)
    // - weapons/SentryGunActivation: maxD 500               -> maxD 1800 (matching weapons/SentryGun maxD 2000)
    // - weapons/SentryGunHeld:       maxD 400               -> maxD 1600 (prevents fade-out while walking)
    // - weapons/ParachuteLoop:       3D without SetPosition -> 2D (matching ParachuteClose; fixes silence away from (0,0,0))
    void ApplyWeaponAudioFixes(const char* name, void* ev) {
        if (!name || !name[0] || !ev) return;
        auto setProp = ReadIatFn<FnFmodEventSetPropByIdx>(IAT_FMOD_SET_PROP_IDX);
        if (!setProp) return;

        if (_stricmp(name, "weapons/SheepHeld") == 0) {
            unsigned int linRoll = FMOD_3D_LINEARROLLOFF;
            float vol  = 1.0f;
            float maxD = 1200.0f;
            setProp(ev, FMOD_EVENTPROPERTY_3D_ROLLOFF, &linRoll, true);
            setProp(ev, FMOD_EVENTPROPERTY_VOLUME, &vol, true);
            setProp(ev, FMOD_EVENTPROPERTY_3D_MAXDISTANCE, &maxD, true);
        } else if (_stricmp(name, "weapons/SheepRunLoop") == 0) {
            unsigned int linRoll = FMOD_3D_LINEARROLLOFF;
            float maxD = 1200.0f;
            setProp(ev, FMOD_EVENTPROPERTY_3D_ROLLOFF, &linRoll, true);
            setProp(ev, FMOD_EVENTPROPERTY_3D_MAXDISTANCE, &maxD, true);
        } else if (_stricmp(name, "weapons/DepthCharge") == 0) {
            unsigned int linRoll = FMOD_3D_LINEARROLLOFF;
            setProp(ev, FMOD_EVENTPROPERTY_3D_ROLLOFF, &linRoll, true);
        } else if (_stricmp(name, "weapons/SentryGunActivation") == 0) {
            float maxD = 1800.0f;
            setProp(ev, FMOD_EVENTPROPERTY_3D_MAXDISTANCE, &maxD, true);
        } else if (_stricmp(name, "weapons/SentryGunHeld") == 0) {
            float maxD = 1600.0f;
            setProp(ev, FMOD_EVENTPROPERTY_3D_MAXDISTANCE, &maxD, true);
        } else if (_stricmp(name, "weapons/ParachuteLoop") == 0) {
            unsigned int mode2d = FMOD_2D;
            setProp(ev, FMOD_EVENTPROPERTY_MODE, &mode2d, true);
        }
    }

    HRESULT __stdcall Hook_XSoundCreateSound(void* xsound, const char* name, void** outSfx) {
        HRESULT hr = orig_XSoundCreateSound(xsound, name, outSfx);
        if (!xsound || !name || !name[0] || !outSfx || !*outSfx) {
            return hr;
        }
        BYTE* sfxBytes = reinterpret_cast<BYTE*>(*outSfx);
        void* ev = *reinterpret_cast<void**>(sfxBytes + 0x18);
        if (ev == nullptr) {
            void* evSys = *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(xsound) + 0x14);
            auto fmodGetEvent = ReadIatFn<FnFmodGetEvent>(IAT_FMOD_GET_EVENT);
            if (evSys && fmodGetEvent) {
                const char* prefix = *reinterpret_cast<const char**>(reinterpret_cast<BYTE*>(xsound) + 0x18);
                if (!prefix || !prefix[0]) prefix = "WormsX/Master/";
                char fullName[256]{};
                int n = std::snprintf(fullName, sizeof(fullName), "%s%s", prefix, name);
                if (n > 0 && n < static_cast<int>(sizeof(fullName))) {
                    void* fetched = nullptr;
                    if (fmodGetEvent(evSys, fullName, 0 /* FMOD_EVENT_DEFAULT */, &fetched) == 0 && fetched) {
                        ev = fetched;
                        *reinterpret_cast<void**>(sfxBytes + 0x18) = ev;
                    }
                }
            }
        }
        if (ev != nullptr) {
            ApplyWeaponAudioFixes(name, ev);
        }
        return hr;
    }

    HRESULT __stdcall Hook_XSoundPlaySound3D(void* xsound, const char* name, const float* pos, float vol) {
        if (!xsound || !name || !name[0]) {
            return orig_XSoundPlaySound3D(xsound, name, pos, vol);
        }
        void* evSys = *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(xsound) + 0x14);
        auto fmodGetEvent = ReadIatFn<FnFmodGetEvent>(IAT_FMOD_GET_EVENT);
        auto fmodSet3D    = ReadIatFn<FnFmodEventSet3DAttr>(IAT_FMOD_SET_3D_ATTR);
        auto fmodStart    = ReadIatFn<FnFmodEventStart>(IAT_FMOD_EVENT_START);
        if (!evSys || !fmodGetEvent || !fmodStart) {
            return orig_XSoundPlaySound3D(xsound, name, pos, vol);
        }

        const char* prefix = *reinterpret_cast<const char**>(reinterpret_cast<BYTE*>(xsound) + 0x18);
        if (!prefix || !prefix[0]) prefix = "WormsX/Master/";
        char fullName[256]{};
        int n = std::snprintf(fullName, sizeof(fullName), "%s%s", prefix, name);
        if (n <= 0 || n >= static_cast<int>(sizeof(fullName))) {
            return orig_XSoundPlaySound3D(xsound, name, pos, vol);
        }

        void* ev = nullptr;
        int res = fmodGetEvent(evSys, fullName, 2 /* FMOD_EVENT_ERROR_ON_DISKACCESS */, &ev);
        if (res != 0 || ev == nullptr) {
            ev = nullptr;
            res = fmodGetEvent(evSys, fullName, 0 /* FMOD_EVENT_DEFAULT */, &ev);
        }
        if (res == 0 && ev != nullptr) {
            ApplyWeaponAudioFixes(name, ev);
            if (pos != nullptr && fmodSet3D != nullptr) {
                float localPos[3] = { pos[0], pos[1], pos[2] };
                fmodSet3D(ev, localPos, nullptr, nullptr);
            }
            fmodStart(ev);
        }
        return S_OK;
    }

    using FnFmodEvSysGetSystem       = int(__stdcall*)(void* evSys, void** outSys);
    using FnFmodEvSysGetCategory     = int(__stdcall*)(void* evSys, const char* name, void** outCat);
    using FnFmodEvSysGetMusicCat     = int(__stdcall*)(void* evSys, void** outCat);
    using FnFmodEvCatSetMute         = int(__stdcall*)(void* cat, int mute);
    using FnFmodSysGetMasterGroup    = int(__stdcall*)(void* sys, void** outGroup);
    using FnFmodChannelGroupSetMute  = int(__stdcall*)(void* group, int mute);
    using FnFmodChannelGroupGetVol   = int(__stdcall*)(void* group, float* outVol);
    using FnFmodChannelGroupSetVol   = int(__stdcall*)(void* group, float vol);

    FnFmodEvSysGetSystem      p_fmodEvSysGetSystem      = nullptr;
    FnFmodEvSysGetCategory    p_fmodEvSysGetCategory    = nullptr;
    FnFmodEvSysGetMusicCat    p_fmodEvSysGetMusicCat    = nullptr;
    FnFmodEvCatSetMute        p_fmodEvCatSetMute        = nullptr;
    FnFmodSysGetMasterGroup   p_fmodSysGetMasterGroup   = nullptr;
    FnFmodChannelGroupSetMute p_fmodChannelGroupSetMute = nullptr;
    FnFmodChannelGroupGetVol  p_fmodChannelGroupGetVol  = nullptr;
    FnFmodChannelGroupSetVol  p_fmodChannelGroupSetVol  = nullptr;
    bool                      g_fmodMuteProcsResolved   = false;
    float                     g_savedMasterVol          = 1.0f;
    bool                      g_savedMasterVolValid     = false;
    bool                      g_masterCatMuted          = false;

    bool ResolveFmodMuteProcs() {
        if (g_fmodMuteProcsResolved) {
            return (p_fmodEvSysGetSystem && p_fmodSysGetMasterGroup && p_fmodChannelGroupSetVol) ||
                   (p_fmodEvSysGetCategory && p_fmodEvCatSetMute);
        }
        HMODULE hEv = GetModuleHandleW(L"fmod_event.dll");
        HMODULE hEx = GetModuleHandleW(L"fmodex.dll");
        if (!hEv || !hEx) return false;

        p_fmodEvSysGetSystem = reinterpret_cast<FnFmodEvSysGetSystem>(
            GetProcAddress(hEv, "_FMOD_EventSystem_GetSystemObject@8"));
        if (!p_fmodEvSysGetSystem) {
            p_fmodEvSysGetSystem = reinterpret_cast<FnFmodEvSysGetSystem>(
                GetProcAddress(hEv, "FMOD_EventSystem_GetSystemObject"));
        }
        p_fmodEvSysGetCategory = reinterpret_cast<FnFmodEvSysGetCategory>(
            GetProcAddress(hEv, "_FMOD_EventSystem_GetCategory@12"));
        p_fmodEvSysGetMusicCat = reinterpret_cast<FnFmodEvSysGetMusicCat>(
            GetProcAddress(hEv, "_FMOD_EventSystem_GetMusicCategory@8"));
        p_fmodEvCatSetMute = reinterpret_cast<FnFmodEvCatSetMute>(
            GetProcAddress(hEv, "_FMOD_EventCategory_SetMute@8"));

        p_fmodSysGetMasterGroup = reinterpret_cast<FnFmodSysGetMasterGroup>(
            GetProcAddress(hEx, "FMOD_System_GetMasterChannelGroup"));
        p_fmodChannelGroupSetMute = reinterpret_cast<FnFmodChannelGroupSetMute>(
            GetProcAddress(hEx, "FMOD_ChannelGroup_SetMute"));
        p_fmodChannelGroupGetVol = reinterpret_cast<FnFmodChannelGroupGetVol>(
            GetProcAddress(hEx, "FMOD_ChannelGroup_GetVolume"));
        p_fmodChannelGroupSetVol = reinterpret_cast<FnFmodChannelGroupSetVol>(
            GetProcAddress(hEx, "FMOD_ChannelGroup_SetVolume"));

        g_fmodMuteProcsResolved = true;
        return (p_fmodEvSysGetSystem && p_fmodSysGetMasterGroup && p_fmodChannelGroupSetVol) ||
               (p_fmodEvSysGetCategory && p_fmodEvCatSetMute);
    }
}

static void ApplyBackgroundAudioMute(bool shouldMute) {
    if (!g_muteInBgEnabled) return;
    // If already muted, still retry EventCategory mute once categories finish loading after startup
    if (shouldMute == g_bgAudioMuted && (!shouldMute || g_masterCatMuted)) return;
    if (!ResolveFmodMuteProcs()) return;

    auto getXSound = reinterpret_cast<FnGetXSound>(MemUtil::VaToPtr(VA_GET_XSOUND));
    void* xs = getXSound ? getXSound() : nullptr;
    if (!xs) return;
    void* evSys = *reinterpret_cast<void**>(reinterpret_cast<BYTE*>(xs) + 0x14);
    if (!evSys) return;

    bool anyApplied = false;

    // 1. Mute/unmute FMOD EventSystem "master" & music categories (persists across EventSystem::update and new events)
    if (p_fmodEvSysGetCategory && p_fmodEvCatSetMute) {
        void* masterCat = nullptr;
        if (p_fmodEvSysGetCategory(evSys, "master", &masterCat) == 0 && masterCat) {
            if (p_fmodEvCatSetMute(masterCat, shouldMute ? 1 : 0) == 0) {
                g_masterCatMuted = shouldMute;
                anyApplied = true;
            }
        }
    }
    if (p_fmodEvSysGetMusicCat && p_fmodEvCatSetMute) {
        void* musicCat = nullptr;
        if (p_fmodEvSysGetMusicCat(evSys, &musicCat) == 0 && musicCat) {
            if (p_fmodEvCatSetMute(musicCat, shouldMute ? 1 : 0) == 0) {
                anyApplied = true;
            }
        }
    }

    // 2. Also zero/restore FMOD Ex master ChannelGroup mixer gain (guarantees 0.0000 output for all channels & PlaySound)
    if (p_fmodEvSysGetSystem && p_fmodSysGetMasterGroup) {
        void* fmodSys = nullptr;
        if (p_fmodEvSysGetSystem(evSys, &fmodSys) == 0 && fmodSys) {
            void* masterGrp = nullptr;
            if (p_fmodSysGetMasterGroup(fmodSys, &masterGrp) == 0 && masterGrp) {
                if (shouldMute) {
                    if (!g_savedMasterVolValid && p_fmodChannelGroupGetVol) {
                        float curVol = 1.0f;
                        if (p_fmodChannelGroupGetVol(masterGrp, &curVol) == 0 && curVol > 0.001f) {
                            g_savedMasterVol = curVol;
                            g_savedMasterVolValid = true;
                        }
                    }
                    if (p_fmodChannelGroupSetVol && p_fmodChannelGroupSetVol(masterGrp, 0.0f) == 0) {
                        anyApplied = true;
                    }
                    if (p_fmodChannelGroupSetMute && p_fmodChannelGroupSetMute(masterGrp, 1) == 0) {
                        anyApplied = true;
                    }
                } else {
                    if (p_fmodChannelGroupSetMute && p_fmodChannelGroupSetMute(masterGrp, 0) == 0) {
                        anyApplied = true;
                    }
                    float restoreVol = g_savedMasterVolValid ? g_savedMasterVol : 1.0f;
                    if (p_fmodChannelGroupSetVol && p_fmodChannelGroupSetVol(masterGrp, restoreVol) == 0) {
                        anyApplied = true;
                    }
                    g_savedMasterVolValid = false;
                }
            }
        }
    }

    if (anyApplied) {
        g_bgAudioMuted = shouldMute;
        if (!shouldMute) g_masterCatMuted = false;
    }
}

namespace WumPatch {
    void Apply(const PatchConfig& cfg, MemUtil::LogFn log) {
        using namespace MemUtil;

        // Rebase absolute targets if the EXE was loaded at a non-default base
        uintptr_t baseDiff = reinterpret_cast<uintptr_t>(ExeBase()) - 0x400000u;
        g_XString__XString        = static_cast<DWORD>(0x638101u + baseDiff);
        g_XString__RemoveInstance = static_cast<DWORD>(0x6380B8u + baseDiff);
        g_XString__FreeRep        = static_cast<DWORD>(0x637DB4u + baseDiff);
        g_XomGetApp               = static_cast<DWORD>(0x692DA7u + baseDiff);
        g_setFromSceneCameraExit  = static_cast<DWORD>(0x6E1F83u + baseDiff);

        // 1. WUM.Loader
        if (cfg.enableLoader) {
            static const BYTE expCrc[]  = { 0x75, 0x4D };
            static const BYTE expPath[] = { 0x8B, 0x4C, 0x24, 0x08, 0x5E };

            if (MatchBytes(0x635618, expCrc, sizeof(expCrc))) {
                WriteValue<WORD>(0x635618, 0x00EB);
                if (log) log("[WUM.Loader] CRC check disabled (0x635618)");
            } else if (log) {
                log("[WUM.Loader] CRC check byte mismatch (0x635618), skipped");
            }

            if (MatchBytes(0x4D75DF, expPath, sizeof(expPath))) {
                MakeJMP(0x4D75DF, reinterpret_cast<void*>(&InitOptionalPathsCodeCave));
                if (log) log("[WUM.Loader] Data2 search path enabled (0x4D75DF)");
            } else if (log) {
                log("[WUM.Loader] Data2 path byte mismatch (0x4D75DF), skipped");
            }
        }

        // 2. Always bypass the game's coarse Sleep(16) limiter so FPS is controlled cleanly
        //    by either VSync/uncapped mode or our precise QPC FPS limiter below.
        {
            static const BYTE expCmp[] = { 0x83, 0xF8, 0x10 };
            static const BYTE expMov[] = { 0xB9, 0x10, 0x00, 0x00, 0x00 };
            if (MatchBytes(0x4D9199, expCmp, sizeof(expCmp)) &&
                MatchBytes(0x4D919E, expMov, sizeof(expMov)))
            {
                WriteValue<uint8_t>(0x4D919B, 0);
                WriteValue<uint8_t>(0x4D919F, 0);
                if (log) log("[WUM.Patch] Native Sleep(16) limiter disabled");
            } else if (log) {
                log("[WUM.Patch] FrameInterval byte mismatch, skipped");
            }
        }

        // 2b. Disable native OpenGL VSync (wglSwapIntervalEXT(0))
        if (cfg.disableVSync) {
            static const BYTE expVsync[] = { 0xFF, 0xB6, 0x40, 0x01, 0x00, 0x00, 0xFF, 0xD0 };
            static const BYTE expLog[]   = { 0xFF, 0xB6, 0x40, 0x01, 0x00, 0x00 };
            static const BYTE patchPush0[] = { 0x6A, 0x00, 0x90, 0x90, 0x90, 0x90 };

            if (MatchBytes(0x6F5CB2, expVsync, sizeof(expVsync))) {
                WriteBytes(0x6F5CB2, patchPush0, sizeof(patchPush0));
                if (MatchBytes(0x6F5CD4, expLog, sizeof(expLog))) {
                    WriteBytes(0x6F5CD4, patchPush0, sizeof(patchPush0));
                }
                if (log) log("[WUM.Patch] Native VSync disabled (wglSwapIntervalEXT(0))");
            } else if (log) {
                log("[WUM.Patch] Native VSync byte mismatch (0x6F5CB2), skipped");
            }
        }

        // 2c. Remove 9-second weapon equip sound cooldown (0x595249: jbe 0x595271)
        if (cfg.disableEquipSfxCooldown) {
            static const BYTE expCd[] = { 0x81, 0xC1, 0x28, 0x23, 0x00, 0x00, 0x3B, 0xF1, 0x76, 0x26 };
            if (MatchBytes(0x595241, expCd, sizeof(expCd))) {
                MakeNOP(0x595249, 2);
                if (log) log("[WUM.Patch] EquipSfx 9s cooldown disabled (0x595249)");
            } else if (log) {
                log("[WUM.Patch] EquipSfx cooldown byte mismatch (0x595241), skipped");
            }
        }

        // 2c-2. Fix missing weapon charging sound (force FMOD_2D, cleanup stale slot, disk-access fallback)
        {
            static const BYTE expCreate[] = { 0x83, 0xB9, 0xC0, 0x00, 0x00, 0x00, 0x00 };
            static const BYTE expHandle[] = { 0x83, 0xEC, 0x0C, 0x53, 0x8B, 0x5C, 0x24, 0x18 };
            bool okCreate = InstallDetour(VA_CREATE_CHARGE_SFX, expCreate, sizeof(expCreate),
                                          reinterpret_cast<void*>(&Hook_CreateChargeSound),
                                          reinterpret_cast<void**>(&orig_CreateChargeSound), log);
            bool okHandle = InstallDetour(VA_POWERBAR_HANDLE_MSG, expHandle, sizeof(expHandle),
                                          reinterpret_cast<void*>(&Hook_PowerbarHandleMessage),
                                          reinterpret_cast<void**>(&orig_PowerbarHandleMessage), log);
            if (log) {
                if (okCreate && okHandle) {
                    log("[WUM.Patch] Weapon charge sound fix installed (0x5F5C70, 0x5F6310)");
                } else {
                    log("[WUM.Patch] Weapon charge sound fix partial/skipped (create=%d handle=%d)",
                        okCreate ? 1 : 0, okHandle ? 1 : 0);
                }
            }
        }

        // 2c-3. Weapon audio fixes:
        //  - XSound::CreateSound (0x6F98C0) & XSound::PlaySound3D (0x6F9A00): disk-access fallback + FMOD fixes
        //    for SheepHeld, SheepRunLoop, DepthCharge, SentryGunActivation, SentryGunHeld, and ParachuteLoop
        //  - CursorGraphicEntity::vt[20] (0x55264C): replace weapons/Gong with global/FEError on invalid target
        {
            static const BYTE expXCreate[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x1C };
            static const BYTE expXPlay3D[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x1C };

            bool okXC = InstallDetour(VA_XSOUND_CREATE_SOUND, expXCreate, sizeof(expXCreate),
                                      reinterpret_cast<void*>(&Hook_XSoundCreateSound),
                                      reinterpret_cast<void**>(&orig_XSoundCreateSound), log);
            bool okXP = InstallDetour(VA_XSOUND_PLAY_SOUND_3D, expXPlay3D, sizeof(expXPlay3D),
                                      reinterpret_cast<void*>(&Hook_XSoundPlaySound3D),
                                      reinterpret_cast<void**>(&orig_XSoundPlaySound3D), log);

            bool okCursorErr = false;
            DWORD expGongVa  = static_cast<DWORD>(VA_STR_WEAPONS_GONG + baseDiff);
            DWORD newErrVa   = static_cast<DWORD>(VA_STR_GLOBAL_FEERROR + baseDiff);
            BYTE  expCursor[6] = { 0x57, 0x68, 0, 0, 0, 0 };
            std::memcpy(expCursor + 2, &expGongVa, 4);
            if (MatchBytes(VA_CURSOR_GONG_PUSH, expCursor, sizeof(expCursor))) {
                WriteValue<DWORD>(VA_CURSOR_GONG_PUSH + 2, newErrVa);
                okCursorErr = true;
            }

            if (log) {
                log("[WUM.Patch] Weapon audio fixes installed (xsCreate=%d xsPlay3D=%d cursorFEError=%d)",
                    okXC ? 1 : 0, okXP ? 1 : 0, okCursorErr ? 1 : 0);
            }
        }

        // Detect exclusive fullscreen launch switch (/FS) so windowed-only patches self-bypass
        // even though WUM.Patch.ini preserves the user's saved windowed preferences across restarts.
        auto isExclusiveFullscreen = []() -> bool {
            const wchar_t* cmd = GetCommandLineW();
            if (!cmd) return false;
            for (const wchar_t* p = cmd; *p; ++p) {
                if ((p[0] == L'/' || p[0] == L'-') &&
                    (p[1] == L'F' || p[1] == L'f') &&
                    (p[2] == L'S' || p[2] == L's') &&
                    (p[3] == L'\0' || p[3] == L' ' || p[3] == L'\t' || p[3] == L'"'))
                {
                    if (p == cmd || p[-1] == L' ' || p[-1] == L'\t' || p[-1] == L'"') {
                        return true;
                    }
                }
            }
            return false;
        };
        const bool isFs = isExclusiveFullscreen();
        if (isFs && log) {
            log("[WUM.Patch] Exclusive fullscreen (/FS) detected: bypassing Borderless, FixWindowKeys, and DXGI Flip-Model");
        }
        const bool effBorderless    = !isFs && cfg.borderless;
        const bool effFixWindowKeys = !isFs && cfg.fixWindowKeys;
        const bool effDxgiFlip      = !isFs && cfg.dxgiFlipPresent;

        // 2d. DXGI Flip-Model zero-latency presenter (OpenGL -> D3D11) + QPC FPS limiter + background mute + HW cursor heartbeat + SmoothCamera
        bool wantHwCursor  = cfg.mouseFixEnabled && cfg.hardwareMenuCursor;
        bool wantRawInput  = cfg.mouseFixEnabled && cfg.rawInputCamera;
        g_muteInBgEnabled   = cfg.muteInBackground;
        g_bgAudioMuted      = false;

        SmoothCamera::Install(cfg.smoothCamera, cfg.smoothCameraPredict && wantRawInput, log);

        bool dxgiArmed = DxgiPresent::Install(effDxgiFlip, cfg.disableVSync, log);
        bool needSwapHook = (cfg.maxFps > 0) || dxgiArmed || wantHwCursor || g_muteInBgEnabled || cfg.smoothCamera;
        bool swapHooked = false;
        if (needSwapHook) {
            swapHooked = InstallSwapBuffersIatHook();
            if (!swapHooked && log) {
                log("[WUM.Patch] SwapBuffers IAT hook failed");
            }
        }

        if (swapHooked && QueryPerformanceFrequency(&g_qpcFreq) && g_qpcFreq.QuadPart > 0) {
            if (cfg.maxFps > 0) {
                int fps = cfg.maxFps;
                if (fps < 15) fps = 15;
                if (fps > 1000) fps = 1000;
                g_targetTicks = static_cast<double>(g_qpcFreq.QuadPart) / static_cast<double>(fps);
                g_nextFrameTime = 0.0;
                if (timeBeginPeriod(1) == TIMERR_NOERROR) {
                    g_timerPeriodActive = true;
                }
                if (log) log("[WUM.Patch] FPS Limiter enabled: %d FPS (SwapBuffers IAT hook)", fps);
            } else if (log) {
                log("[WUM.Patch] FPS Limiter: uncapped (MaxFPS = 0)");
            }
        } else if (cfg.maxFps <= 0 && log) {
            log("[WUM.Patch] FPS Limiter: uncapped (MaxFPS = 0)");
        }
        if (g_muteInBgEnabled && log) {
            log("[WUM.Patch] Mute in background enabled (FMOD master channel group)");
        }

        // 3. HudAspectRatioFix
        if (cfg.hudAspectRatioFix) {
            static const BYTE exp[] = { 0x75, 0x09 };
            if (MatchBytes(0x4D4D22, exp, sizeof(exp))) {
                WriteValue<BYTE>(0x4D4D22, 0xEB);
                if (log) log("[WUM.Patch] HudAspectRatioFix enabled");
            } else if (log) {
                log("[WUM.Patch] HudAspectRatioFix byte mismatch, skipped");
            }
        }

        // 4. DisableLetterbox
        if (cfg.disableLetterbox) {
            static const BYTE expLb[] = { 0x8B, 0x3D };
            static const BYTE expZb[] = { 0xD9, 0x05 };
            if (MatchBytes(0x6F6E37, expLb, sizeof(expLb))) {
                MakeJMPVa(0x6F6E37, 0x6F6ED0);
                if (log) log("[WUM.Patch] DisableLetterbox render patch enabled");
            } else if (log) {
                log("[WUM.Patch] DisableLetterbox render byte mismatch, skipped");
            }
            if (MatchBytes(0x7298AF, expZb, sizeof(expZb))) {
                WriteValue<float*>(0x7298B1, &g_wxfeZBufferScaleXY);
                if (log) log("[WUM.Patch] DisableLetterbox ZBuffer scale enabled");
            } else if (log) {
                log("[WUM.Patch] DisableLetterbox ZBuffer byte mismatch, skipped");
            }
        }

        // 5. XSceneCameraFix
        if (cfg.xSceneCameraFix) {
            static const BYTE expInit[] = { 0xC2, 0x08, 0x00 };
            static const BYTE expCam[]  = { 0xD9, 0x40, 0x2C };
            if (MatchBytes(0x510FA7, expInit, sizeof(expInit)) &&
                MatchBytes(0x6E1F59, expCam, sizeof(expCam)))
            {
                MakeJMP(0x510FA7, reinterpret_cast<void*>(&AspectRatioCodeCave));
                MakeJMP(0x6E1F59, reinterpret_cast<void*>(&SetFromSceneCameraCodeCave));
                if (log) log("[WUM.Patch] XSceneCameraFix enabled");
            } else if (log) {
                log("[WUM.Patch] XSceneCameraFix byte mismatch, skipped");
            }
        }

        // 6. LandmineLodFix
        if (cfg.landmineLodFix) {
            static const BYTE exp[] = { 0x75, 0x1A };
            if (MatchBytes(0x57CC46, exp, sizeof(exp))) {
                WriteValue<BYTE>(0x57CC46, 0xEB);
                if (log) log("[WUM.Patch] LandmineLodFix enabled");
            } else if (log) {
                log("[WUM.Patch] LandmineLodFix byte mismatch, skipped");
            }
        }

        // 7. UnlockAllLanguages
        if (cfg.unlockAllLanguages) {
            static const BYTE exp[] = { 0x83, 0xFF, 0x09 };
            if (MatchBytes(0x6239D3, exp, sizeof(exp))) {
                WriteValue<BYTE>(0x6239D5, 0x0C);
                MakeNOP(0x6239DC, 27);
                WriteValue<WORD>(0x6239F7, 0x01B3); // mov bl, 1
                if (log) log("[WUM.Patch] UnlockAllLanguages enabled");
            } else if (log) {
                log("[WUM.Patch] UnlockAllLanguages byte mismatch, skipped");
            }
        }

        // 7b. GameLanguage startup override (empty = keep game/profile setting)
        g_patchLog = log;
        g_forcedGameLangId = Config::GameLanguageNameToId(cfg.gameLanguage.c_str());
        g_gameLangApplied = false;
        g_startupLangRetAddr = 0x4D7899u + baseDiff;
        if (g_forcedGameLangId >= 0) {
            static const BYTE expSetLang[] = { 0x56, 0x8B, 0x74, 0x24, 0x08, 0x83, 0xFE, 0x0D };
            if (InstallDetour(0x4D43C0, expSetLang, sizeof(expSetLang),
                              reinterpret_cast<void*>(&Hook_SetLanguage),
                              reinterpret_cast<void**>(&g_origSetLanguage), log))
            {
                if (log) {
                    char langA[64]{};
                    WideCharToMultiByte(CP_ACP, 0, cfg.gameLanguage.c_str(), -1, langA, sizeof(langA), nullptr, nullptr);
                    log("[WUM.Patch] GameLanguage override armed: %s (id=%d)", langA, g_forcedGameLangId);
                }
            } else if (log) {
                log("[WUM.Patch] GameLanguage hook byte mismatch (0x4D43C0), skipped");
            }
        }

        // 8. UnlockLoyaltyItems
        if (cfg.unlockLoyaltyItems) {
            static const BYTE exp[] = { 0x57, 0x8B, 0x3D };
            if (MatchBytes(0x622D8A, exp, sizeof(exp))) {
                MakeNOP(0x622D8A, 27);
                MakeNOP(0x622DAA, 20);
                MakeNOP(0x622DC1, 20);
                MakeNOP(0x622DD8, 21);
                if (log) log("[WUM.Patch] UnlockLoyaltyItems enabled");
            } else if (log) {
                log("[WUM.Patch] UnlockLoyaltyItems byte mismatch, skipped");
            }
        }

        // 9. Borderless (windowed mode only)
        if (effBorderless) {
            static const BYTE exp1[] = { 0x68, 0x00, 0x00, 0xC8, 0x80 };
            static const BYTE exp2[] = { 0x34, 0x00, 0x00, 0xC8, 0x96 };
            if (MatchBytes(0x795CA9, exp1, sizeof(exp1)) &&
                MatchBytes(0x795CB9, exp2, sizeof(exp2)))
            {
                WriteValue<BYTE>(0x795CAC, 0x08);
                WriteValue<BYTE>(0x795CBC, 0x08);
                if (log) log("[WUM.Patch] Borderless enabled");
            } else if (log) {
                log("[WUM.Patch] Borderless byte mismatch, skipped");
            }
        }

        // 10. FixWindowKeys & HardwareMenuCursor window/cursor hooks
        g_fixWindowKeysEnabled = effFixWindowKeys;
        if (effFixWindowKeys) {
            static const BYTE expKb[]  = { 0x8B, 0x06, 0x8B, 0x38, 0x6A, 0x16, 0xE8, 0xED, 0xDB, 0xF3, 0xFF };
            static const BYTE expMs[]  = { 0x8B, 0x06, 0x8B, 0x18, 0x6A, 0x15, 0x83, 0xC3, 0x34 };
            static const BYTE expJoy[] = { 0x8B, 0x06, 0x8B, 0x00, 0x83, 0xC0, 0x34, 0x6A, 0x15 };

            if (MatchBytes(0x7029B4, expKb, sizeof(expKb))) {
                WriteValue<BYTE>(0x7029B9, 0x06);
                if (log) log("[WUM.Patch] FixWindowKeys: keyboard DISCL_NOWINKEY removed (0x7029B9: 0x16->0x06)");
            } else if (log) {
                log("[WUM.Patch] FixWindowKeys: keyboard byte mismatch (0x7029B4), skipped");
            }

            if (MatchBytes(0x7044DD, expMs, sizeof(expMs))) {
                WriteValue<BYTE>(0x7044E2, 0x06);
                if (log) log("[WUM.Patch] FixWindowKeys: mouse cooperative level set non-exclusive (0x7044E2: 0x15->0x06)");
            } else if (log) {
                log("[WUM.Patch] FixWindowKeys: mouse byte mismatch (0x7044DD), skipped");
            }

            if (MatchBytes(0x704720, expJoy, sizeof(expJoy))) {
                WriteValue<BYTE>(0x704728, 0x05);
                if (log) log("[WUM.Patch] FixWindowKeys: joystick DISCL_NOWINKEY removed (0x704728: 0x15->0x05)");
            } else if (log) {
                log("[WUM.Patch] FixWindowKeys: joystick byte mismatch (0x704720), skipped");
            }
        }

        if (effFixWindowKeys || wantHwCursor || wantRawInput || g_muteInBgEnabled) {
            static const BYTE expWp[] = { 0xA1, 0x64, 0x4C, 0x98, 0x00, 0x8B, 0x0D, 0x68, 0x4C, 0x98, 0x00 };

            if (effFixWindowKeys || wantHwCursor) {
                if (InstallIatHook("USER32.dll", "ShowCursor",
                                   reinterpret_cast<void*>(&Hook_ShowCursor),
                                   reinterpret_cast<void**>(&g_origShowCursor)))
                {
                    WumMouseFix::SetRawShowCursorFn(g_origShowCursor);
                    if (log) log("[WUM.Patch] WindowCursor: ShowCursor IAT hook installed");
                } else if (log) {
                    log("[WUM.Patch] WindowCursor: ShowCursor IAT hook failed");
                }
            }

            if (InstallDetour(0x795690, expWp, sizeof(expWp),
                              reinterpret_cast<void*>(&Hook_XOglWndProc),
                              reinterpret_cast<void**>(&orig_XOglWndProc), log))
            {
                if (log) log("[WUM.Patch] WindowCursor: XOglWindow WndProc hook installed (0x795690)");
            } else if (log) {
                log("[WUM.Patch] WindowCursor: XOglWindow WndProc hook skipped");
            }
        }
    }

    void Shutdown(bool processTerminating) {
        DxgiPresent::Shutdown(processTerminating);
        if (g_timerPeriodActive) {
            timeEndPeriod(1);
            g_timerPeriodActive = false;
        }
    }
}
