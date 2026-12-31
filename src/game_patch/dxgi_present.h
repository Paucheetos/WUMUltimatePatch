#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "mem_util.h"

namespace DxgiPresent {
    // Hooks USER32!GetDC and USER32!ReleaseDC in WormsMayhem.exe's IAT to redirect
    // XOglWindow's OpenGL surface to a hidden helper window while keeping the visible
    // game window pure Win32 for a zero-latency D3D11 DXGI Flip-Model swapchain.
    bool Install(bool enable, bool disableVSync, MemUtil::LogFn log);

    // Returns true if the DXGI presenter is armed and owns this HDC.
    bool IsActiveForDC(HDC hdc);

    // Called from WormsMayhem.exe's SwapBuffers IAT hook BEFORE calling g_origSwapBuffers.
    // Ensures opengl32!wglSwapBuffers is hooked so third-party GDI32!SwapBuffers hooks
    // (such as WUM_RealtimeMod's OpenGL HUD) draw into GL_BACK before DXGI blit+present.
    // Returns true if wglSwapBuffers hook is active (caller should proceed to g_origSwapBuffers);
    // returns false if fallback direct-present should be invoked instead.
    bool EnsureWglHook(HDC hdc);

    // Direct present fallback (used only if opengl32!wglSwapBuffers could not be hooked).
    BOOL PresentNow(HDC hdc);

    // Patches USER32!WindowFromDC in a loaded third-party .asi plugin's IAT so plugins
    // calling WindowFromDC(hdc) inside SwapBuffers hooks receive the real visible game HWND
    // instead of the hidden OpenGL offscreen window (fixing WUM_EmoteWheel, WUM_RealtimeMod, etc.)
    // without ever affecting OpenGL ICD drivers.
    bool PatchPluginWindowFromDC(HMODULE hPlugin);

    // Cleans up resources. When processTerminating is true (DllMain detach on ExitProcess),
    // skips D3D11/WGL COM release calls to avoid loader-lock deadlocks.
    void Shutdown(bool processTerminating);
}
