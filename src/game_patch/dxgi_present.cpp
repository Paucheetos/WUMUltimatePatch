#include "dxgi_present.h"
#include "dxgi_yflip_shaders.h"
#include "../common/config.h"

#include <d3d11.h>
#include <dxgi1_5.h>
#include <gl/GL.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <string>
#include <vector>

namespace {
    // GL constants not in legacy Windows <gl/GL.h>
    constexpr GLenum kGL_SAMPLES                   = 0x80A9;
    constexpr GLenum kGL_BGRA                      = 0x80E1;
    constexpr GLenum kGL_FRAMEBUFFER               = 0x8D40;
    constexpr GLenum kGL_READ_FRAMEBUFFER          = 0x8CA8;
    constexpr GLenum kGL_DRAW_FRAMEBUFFER          = 0x8CA9;
    constexpr GLenum kGL_READ_FRAMEBUFFER_BINDING  = 0x8CAA;
    constexpr GLenum kGL_DRAW_FRAMEBUFFER_BINDING  = 0x8CA6;
    constexpr GLenum kGL_COLOR_ATTACHMENT0         = 0x8CE0;
    constexpr GLenum kGL_FRAMEBUFFER_COMPLETE      = 0x8CD5;
    constexpr GLenum kWGL_ACCESS_WRITE_DISCARD_NV  = 0x0002;

    // Function pointer types
    using FnGetDC     = HDC(WINAPI*)(HWND);
    using FnReleaseDC = int(WINAPI*)(HWND, HDC);
    using FnWglSwapBuffers = BOOL(WINAPI*)(HDC);

    using FnWglGetProcAddress    = PROC(WINAPI*)(LPCSTR);
    using FnWglGetCurrentContext = HGLRC(WINAPI*)();
    using FnWglSwapIntervalEXT   = BOOL(WINAPI*)(int);

    using FnGlGetIntegerv    = void(APIENTRY*)(GLenum, GLint*);
    using FnGlIsEnabled      = GLboolean(APIENTRY*)(GLenum);
    using FnGlEnable         = void(APIENTRY*)(GLenum);
    using FnGlDisable        = void(APIENTRY*)(GLenum);
    using FnGlReadBuffer     = void(APIENTRY*)(GLenum);
    using FnGlGenTextures    = void(APIENTRY*)(GLsizei, GLuint*);
    using FnGlDeleteTextures = void(APIENTRY*)(GLsizei, const GLuint*);
    using FnGlReadPixels     = void(APIENTRY*)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*);
    using FnGlPixelStorei    = void(APIENTRY*)(GLenum, GLint);
    using FnGlFinish         = void(APIENTRY*)();

    using FnWglDXOpenDeviceNV       = HANDLE(WINAPI*)(void* dxDevice);
    using FnWglDXCloseDeviceNV      = BOOL(WINAPI*)(HANDLE hDevice);
    using FnWglDXRegisterObjectNV   = HANDLE(WINAPI*)(HANDLE hDevice, void* dxObject, GLuint name, GLenum type, GLenum access);
    using FnWglDXUnregisterObjectNV = BOOL(WINAPI*)(HANDLE hDevice, HANDLE hObject);
    using FnWglDXLockObjectsNV      = BOOL(WINAPI*)(HANDLE hDevice, GLint count, HANDLE* hObjects);
    using FnWglDXUnlockObjectsNV    = BOOL(WINAPI*)(HANDLE hDevice, GLint count, HANDLE* hObjects);

    using FnGlGenFramebuffers        = void(APIENTRY*)(GLsizei, GLuint*);
    using FnGlDeleteFramebuffers     = void(APIENTRY*)(GLsizei, const GLuint*);
    using FnGlBindFramebuffer        = void(APIENTRY*)(GLenum, GLuint);
    using FnGlFramebufferTexture2D   = void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
    using FnGlBlitFramebuffer        = void(APIENTRY*)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
    using FnGlCheckFramebufferStatus = GLenum(APIENTRY*)(GLenum);

    using FnD3D11CreateDevice = HRESULT(WINAPI*)(
        IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
        const D3D_FEATURE_LEVEL*, UINT, UINT,
        ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

    // Optional NVIDIA Reflex (dynamic nvapi.dll x86, silently skipped on AMD/Intel)
    #pragma pack(push, 8)
    struct NvSetSleepModeParams {
        uint32_t version;
        uint8_t  bLowLatencyMode;
        uint8_t  bLowLatencyBoost;
        uint8_t  pad[2];
        uint32_t minimumIntervalUs;
        uint8_t  bUseMarkersToOptimize;
        uint8_t  rsvd[3];
        uint8_t  rsvd2[28];
    };
    #pragma pack(pop)
    static_assert(sizeof(NvSetSleepModeParams) == 44, "NV_SET_SLEEP_MODE_PARAMS must be 44 bytes");

    using FnNvApiQueryInterface   = void*(__cdecl*)(uint32_t id);
    using FnNvApiInitialize       = int(__cdecl*)();
    using FnNvApiUnload           = int(__cdecl*)();
    using FnNvApiD3DSetSleepMode  = int(__cdecl*)(IUnknown* pDev, NvSetSleepModeParams* pParams);
    using FnNvApiD3DSleep         = int(__cdecl*)(IUnknown* pDev);

    // Module / hook state
    bool g_enabled       = false;
    bool g_disableVSync  = true;
    bool g_classReg      = false;
    bool g_wglHookTried  = false;
    bool g_wglHooked     = false;

    FnGetDC          g_origGetDC          = nullptr;
    FnReleaseDC      g_origReleaseDC      = nullptr;
    FnWglSwapBuffers g_origWglSwapBuffers = nullptr;

    // Window mapping state
    HWND  g_gameHwnd      = nullptr;
    HWND  g_offscreenHwnd = nullptr;
    HDC   g_offscreenDC   = nullptr;
    HGLRC g_boundGlCtx    = nullptr;
    UINT  g_width         = 0;
    UINT  g_height        = 0;

    // Dynamically loaded OpenGL / WGL procs
    HMODULE                g_hOpenGL32            = nullptr;
    FnWglGetProcAddress    p_wglGetProcAddress    = nullptr;
    FnWglGetCurrentContext p_wglGetCurrentContext = nullptr;
    FnGlGetIntegerv        p_glGetIntegerv        = nullptr;
    FnGlIsEnabled          p_glIsEnabled          = nullptr;
    FnGlEnable             p_glEnable             = nullptr;
    FnGlDisable            p_glDisable            = nullptr;
    FnGlReadBuffer         p_glReadBuffer         = nullptr;
    FnGlGenTextures        p_glGenTextures        = nullptr;
    FnGlDeleteTextures     p_glDeleteTextures     = nullptr;
    FnGlReadPixels         p_glReadPixels         = nullptr;
    FnGlPixelStorei        p_glPixelStorei        = nullptr;
    FnGlFinish             p_glFinish             = nullptr;

    FnWglDXOpenDeviceNV       p_wglDXOpenDeviceNV       = nullptr;
    FnWglDXCloseDeviceNV      p_wglDXCloseDeviceNV      = nullptr;
    FnWglDXRegisterObjectNV   p_wglDXRegisterObjectNV   = nullptr;
    FnWglDXUnregisterObjectNV p_wglDXUnregisterObjectNV = nullptr;
    FnWglDXLockObjectsNV      p_wglDXLockObjectsNV      = nullptr;
    FnWglDXUnlockObjectsNV    p_wglDXUnlockObjectsNV    = nullptr;
    FnGlGenFramebuffers       p_glGenFramebuffers       = nullptr;
    FnGlDeleteFramebuffers    p_glDeleteFramebuffers    = nullptr;
    FnGlBindFramebuffer       p_glBindFramebuffer       = nullptr;
    FnGlFramebufferTexture2D  p_glFramebufferTexture2D  = nullptr;
    FnGlBlitFramebuffer       p_glBlitFramebuffer       = nullptr;
    FnGlCheckFramebufferStatus p_glCheckFramebufferStatus = nullptr;

    // D3D11 / DXGI state
    enum class PresentMode {
        Uninitialized,
        DxgiInterop,   // Fast zero-copy GPU WGL_NV_DX_interop2 + D3D11 Flip-Model
        DxgiCpuUpload, // Fallback: glReadPixels -> D3D11 Flip-Model (for GPUs without WGL_NV_DX_interop2)
        GdiFallback    // Last-resort fallback: glReadPixels -> GDI SetDIBitsToDevice
    };
    PresentMode g_mode = PresentMode::Uninitialized;

    HMODULE                 g_hD3D11         = nullptr;
    ID3D11Device*           g_device         = nullptr;
    ID3D11DeviceContext*    g_context        = nullptr;
    IDXGISwapChain1*        g_swapChain      = nullptr;
    ID3D11RenderTargetView* g_backBufferRtv  = nullptr;
    ID3D11Texture2D*        g_interopTex     = nullptr;
    ID3D11ShaderResourceView* g_interopSrv   = nullptr;
    ID3D11VertexShader*     g_vs             = nullptr;
    ID3D11PixelShader*      g_ps             = nullptr;
    ID3D11SamplerState*     g_sampler        = nullptr;
    ID3D11RasterizerState*  g_rasterState    = nullptr;
    ID3D11BlendState*       g_blendState     = nullptr;
    ID3D11DepthStencilState* g_dsState       = nullptr;
    BOOL                    g_allowTearing   = FALSE;
    UINT                    g_swapFlags      = 0;
    HANDLE                  g_latencyWaitable = nullptr;
    bool                    g_isMsaa         = true;

    // Optional NVIDIA Reflex state
    HMODULE                 g_hNvApi           = nullptr;
    bool                    g_nvApiTried       = false;
    bool                    g_nvApiInitialized = false;
    bool                    g_nvReflexActive   = false;
    FnNvApiInitialize       p_nvInitialize     = nullptr;
    FnNvApiUnload           p_nvUnload         = nullptr;
    FnNvApiD3DSetSleepMode  p_nvSetSleepMode   = nullptr;
    FnNvApiD3DSleep         p_nvD3DSleep       = nullptr;

    HANDLE g_dxDevHandle = nullptr;
    HANDLE g_dxObjHandle = nullptr;
    GLuint g_glTex       = 0;
    GLuint g_glFbo       = 0;

    std::vector<uint8_t> g_cpuReadbackBuf;
    volatile LONG        g_logCount = 0;

    void DxgiLog(const char* fmt, ...) {
        if (InterlockedIncrement(&g_logCount) > 32) return;
        wchar_t exeDir[MAX_PATH]{};
        if (!Config::GetExeDirW(exeDir, MAX_PATH)) return;
        std::wstring logPath = std::wstring(exeDir) + L"WUM.Patch.log";
        HANDLE hFile = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) return;
        SetFilePointer(hFile, 0, nullptr, FILE_END);
        char buf[1024]{};
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
        va_end(ap);
        if (n > 0) {
            buf[n++] = '\r';
            buf[n++] = '\n';
            DWORD written = 0;
            WriteFile(hFile, buf, static_cast<DWORD>(n), &written, nullptr);
        }
        CloseHandle(hFile);
    }

    template <typename T>
    void SafeRelease(T*& p) {
        if (p) {
            p->Release();
            p = nullptr;
        }
    }

    bool InstallModuleIatHook(HMODULE hMod, const char* targetDll, const char* targetFunc, void* hookFn, void** origOut) {
        BYTE* base = reinterpret_cast<BYTE*>(hMod);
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

    bool InstallExeIatHook(const char* targetDll, const char* targetFunc, void* hookFn, void** origOut) {
        return InstallModuleIatHook(reinterpret_cast<HMODULE>(MemUtil::ExeBase()), targetDll, targetFunc, hookFn, origOut);
    }

    HWND WINAPI Hook_PluginWindowFromDC(HDC hdc) {
        if (g_enabled && hdc != nullptr && hdc == g_offscreenDC && g_gameHwnd != nullptr) {
            return g_gameHwnd;
        }
        return WindowFromDC(hdc);
    }

    bool LoadOpenGLCoreProcs() {
        if (!g_hOpenGL32) {
            g_hOpenGL32 = GetModuleHandleW(L"opengl32.dll");
            if (!g_hOpenGL32) g_hOpenGL32 = LoadLibraryW(L"opengl32.dll");
        }
        if (!g_hOpenGL32) return false;

        p_wglGetProcAddress    = reinterpret_cast<FnWglGetProcAddress>(GetProcAddress(g_hOpenGL32, "wglGetProcAddress"));
        p_wglGetCurrentContext = reinterpret_cast<FnWglGetCurrentContext>(GetProcAddress(g_hOpenGL32, "wglGetCurrentContext"));
        p_glGetIntegerv        = reinterpret_cast<FnGlGetIntegerv>(GetProcAddress(g_hOpenGL32, "glGetIntegerv"));
        p_glIsEnabled          = reinterpret_cast<FnGlIsEnabled>(GetProcAddress(g_hOpenGL32, "glIsEnabled"));
        p_glEnable             = reinterpret_cast<FnGlEnable>(GetProcAddress(g_hOpenGL32, "glEnable"));
        p_glDisable            = reinterpret_cast<FnGlDisable>(GetProcAddress(g_hOpenGL32, "glDisable"));
        p_glReadBuffer         = reinterpret_cast<FnGlReadBuffer>(GetProcAddress(g_hOpenGL32, "glReadBuffer"));
        p_glGenTextures        = reinterpret_cast<FnGlGenTextures>(GetProcAddress(g_hOpenGL32, "glGenTextures"));
        p_glDeleteTextures     = reinterpret_cast<FnGlDeleteTextures>(GetProcAddress(g_hOpenGL32, "glDeleteTextures"));
        p_glReadPixels         = reinterpret_cast<FnGlReadPixels>(GetProcAddress(g_hOpenGL32, "glReadPixels"));
        p_glPixelStorei        = reinterpret_cast<FnGlPixelStorei>(GetProcAddress(g_hOpenGL32, "glPixelStorei"));
        p_glFinish             = reinterpret_cast<FnGlFinish>(GetProcAddress(g_hOpenGL32, "glFinish"));

        return p_wglGetProcAddress && p_wglGetCurrentContext && p_glGetIntegerv &&
               p_glIsEnabled && p_glEnable && p_glDisable && p_glReadBuffer &&
               p_glGenTextures && p_glDeleteTextures && p_glReadPixels && p_glPixelStorei;
    }

    bool LoadInteropProcs() {
        if (!p_wglGetProcAddress) return false;
        p_wglDXOpenDeviceNV       = reinterpret_cast<FnWglDXOpenDeviceNV>(p_wglGetProcAddress("wglDXOpenDeviceNV"));
        p_wglDXCloseDeviceNV      = reinterpret_cast<FnWglDXCloseDeviceNV>(p_wglGetProcAddress("wglDXCloseDeviceNV"));
        p_wglDXRegisterObjectNV   = reinterpret_cast<FnWglDXRegisterObjectNV>(p_wglGetProcAddress("wglDXRegisterObjectNV"));
        p_wglDXUnregisterObjectNV = reinterpret_cast<FnWglDXUnregisterObjectNV>(p_wglGetProcAddress("wglDXUnregisterObjectNV"));
        p_wglDXLockObjectsNV      = reinterpret_cast<FnWglDXLockObjectsNV>(p_wglGetProcAddress("wglDXLockObjectsNV"));
        p_wglDXUnlockObjectsNV    = reinterpret_cast<FnWglDXUnlockObjectsNV>(p_wglGetProcAddress("wglDXUnlockObjectsNV"));

        p_glGenFramebuffers        = reinterpret_cast<FnGlGenFramebuffers>(p_wglGetProcAddress("glGenFramebuffers"));
        p_glDeleteFramebuffers     = reinterpret_cast<FnGlDeleteFramebuffers>(p_wglGetProcAddress("glDeleteFramebuffers"));
        p_glBindFramebuffer        = reinterpret_cast<FnGlBindFramebuffer>(p_wglGetProcAddress("glBindFramebuffer"));
        p_glFramebufferTexture2D   = reinterpret_cast<FnGlFramebufferTexture2D>(p_wglGetProcAddress("glFramebufferTexture2D"));
        p_glBlitFramebuffer        = reinterpret_cast<FnGlBlitFramebuffer>(p_wglGetProcAddress("glBlitFramebuffer"));
        p_glCheckFramebufferStatus = reinterpret_cast<FnGlCheckFramebufferStatus>(p_wglGetProcAddress("glCheckFramebufferStatus"));

        // Fallback to EXT entry points on older drivers if core ARB names are null
        if (!p_glGenFramebuffers)        p_glGenFramebuffers        = reinterpret_cast<FnGlGenFramebuffers>(p_wglGetProcAddress("glGenFramebuffersEXT"));
        if (!p_glDeleteFramebuffers)     p_glDeleteFramebuffers     = reinterpret_cast<FnGlDeleteFramebuffers>(p_wglGetProcAddress("glDeleteFramebuffersEXT"));
        if (!p_glBindFramebuffer)        p_glBindFramebuffer        = reinterpret_cast<FnGlBindFramebuffer>(p_wglGetProcAddress("glBindFramebufferEXT"));
        if (!p_glFramebufferTexture2D)   p_glFramebufferTexture2D   = reinterpret_cast<FnGlFramebufferTexture2D>(p_wglGetProcAddress("glFramebufferTexture2DEXT"));
        if (!p_glBlitFramebuffer)        p_glBlitFramebuffer        = reinterpret_cast<FnGlBlitFramebuffer>(p_wglGetProcAddress("glBlitFramebufferEXT"));
        if (!p_glCheckFramebufferStatus) p_glCheckFramebufferStatus = reinterpret_cast<FnGlCheckFramebufferStatus>(p_wglGetProcAddress("glCheckFramebufferStatusEXT"));

        return p_wglDXOpenDeviceNV && p_wglDXCloseDeviceNV &&
               p_wglDXRegisterObjectNV && p_wglDXUnregisterObjectNV &&
               p_wglDXLockObjectsNV && p_wglDXUnlockObjectsNV &&
               p_glGenFramebuffers && p_glDeleteFramebuffers &&
               p_glBindFramebuffer && p_glFramebufferTexture2D &&
               p_glBlitFramebuffer && p_glCheckFramebufferStatus;
    }

    void ReleaseSizeDependentResources() {
        bool glCtxAlive = (p_wglGetCurrentContext && p_wglGetCurrentContext() == g_boundGlCtx && g_boundGlCtx != nullptr);
        if (g_dxObjHandle && g_dxDevHandle && p_wglDXUnregisterObjectNV) {
            if (glCtxAlive) {
                p_wglDXUnregisterObjectNV(g_dxDevHandle, g_dxObjHandle);
            }
            g_dxObjHandle = nullptr;
        }
        if (glCtxAlive) {
            if (g_glFbo && p_glDeleteFramebuffers) {
                p_glDeleteFramebuffers(1, &g_glFbo);
                g_glFbo = 0;
            }
            if (g_glTex && p_glDeleteTextures) {
                p_glDeleteTextures(1, &g_glTex);
                g_glTex = 0;
            }
        } else {
            g_glFbo = 0;
            g_glTex = 0;
        }
        SafeRelease(g_interopSrv);
        SafeRelease(g_interopTex);
        SafeRelease(g_backBufferRtv);
    }

    void InitNvReflex(ID3D11Device* dev) {
        g_nvReflexActive = false;
        if (!dev) return;

        if (!g_nvApiTried) {
            g_nvApiTried = true;
            g_hNvApi = LoadLibraryW(L"nvapi.dll");
            if (g_hNvApi) {
                auto qi = reinterpret_cast<FnNvApiQueryInterface>(GetProcAddress(g_hNvApi, "nvapi_QueryInterface"));
                if (qi) {
                    p_nvInitialize   = reinterpret_cast<FnNvApiInitialize>(qi(0x0150E828u));
                    p_nvUnload       = reinterpret_cast<FnNvApiUnload>(qi(0xD22BDD7Eu));
                    p_nvSetSleepMode = reinterpret_cast<FnNvApiD3DSetSleepMode>(qi(0xAC1CA9E0u));
                    p_nvD3DSleep     = reinterpret_cast<FnNvApiD3DSleep>(qi(0x852CD1D2u));
                }
            }
        }

        if (!p_nvInitialize || !p_nvSetSleepMode || !p_nvD3DSleep) return;

        if (!g_nvApiInitialized) {
            if (p_nvInitialize() != 0) return;
            g_nvApiInitialized = true;
        }

        NvSetSleepModeParams params{};
        params.version = static_cast<uint32_t>(sizeof(NvSetSleepModeParams) | (1u << 16));
        params.bLowLatencyMode = 1;
        params.bLowLatencyBoost = 1;
        params.minimumIntervalUs = 0;
        params.bUseMarkersToOptimize = 0;

        if (p_nvSetSleepMode(dev, &params) == 0) {
            g_nvReflexActive = true;
        }
    }

    void ShutdownNvReflex() {
        if (g_nvReflexActive && g_device && p_nvSetSleepMode) {
            NvSetSleepModeParams params{};
            params.version = static_cast<uint32_t>(sizeof(NvSetSleepModeParams) | (1u << 16));
            p_nvSetSleepMode(g_device, &params);
        }
        g_nvReflexActive = false;
        if (g_nvApiInitialized && p_nvUnload) {
            p_nvUnload();
            g_nvApiInitialized = false;
        }
    }

    void ReleaseAllD3DResources() {
        ReleaseSizeDependentResources();
        ShutdownNvReflex();

        bool glCtxAlive = (p_wglGetCurrentContext && p_wglGetCurrentContext() == g_boundGlCtx && g_boundGlCtx != nullptr);
        if (g_dxDevHandle && p_wglDXCloseDeviceNV) {
            if (glCtxAlive) {
                p_wglDXCloseDeviceNV(g_dxDevHandle);
            }
            g_dxDevHandle = nullptr;
        }

        if (g_context) {
            g_context->ClearState();
            g_context->Flush();
        }
        if (g_latencyWaitable) {
            CloseHandle(g_latencyWaitable);
            g_latencyWaitable = nullptr;
        }
        SafeRelease(g_dsState);
        SafeRelease(g_blendState);
        SafeRelease(g_rasterState);
        SafeRelease(g_sampler);
        SafeRelease(g_ps);
        SafeRelease(g_vs);
        SafeRelease(g_swapChain);
        SafeRelease(g_context);
        SafeRelease(g_device);

        g_boundGlCtx = nullptr;
        g_width = 0;
        g_height = 0;
        g_allowTearing = FALSE;
        g_swapFlags = 0;
        g_isMsaa = true;
        g_mode = PresentMode::Uninitialized;
        g_cpuReadbackBuf.clear();
    }

    bool CreateBackbufferAndInterop(UINT w, UINT h, bool useInterop) {
        ID3D11Texture2D* backBuf = nullptr;
        HRESULT hr = g_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuf));
        if (FAILED(hr) || !backBuf) {
            DxgiLog("[DXGI] GetBuffer(0) failed: hr=0x%08X", static_cast<unsigned>(hr));
            return false;
        }
        hr = g_device->CreateRenderTargetView(backBuf, nullptr, &g_backBufferRtv);
        backBuf->Release();
        if (FAILED(hr) || !g_backBufferRtv) {
            DxgiLog("[DXGI] CreateRenderTargetView failed: hr=0x%08X", static_cast<unsigned>(hr));
            return false;
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (useInterop ? D3D11_BIND_RENDER_TARGET : 0);

        hr = g_device->CreateTexture2D(&td, nullptr, &g_interopTex);
        if (FAILED(hr) || !g_interopTex) {
            DxgiLog("[DXGI] CreateTexture2D(%ux%u) failed: hr=0x%08X", w, h, static_cast<unsigned>(hr));
            return false;
        }

        hr = g_device->CreateShaderResourceView(g_interopTex, nullptr, &g_interopSrv);
        if (FAILED(hr) || !g_interopSrv) {
            DxgiLog("[DXGI] CreateShaderResourceView failed: hr=0x%08X", static_cast<unsigned>(hr));
            return false;
        }

        if (useInterop) {
            p_glGenTextures(1, &g_glTex);
            g_dxObjHandle = p_wglDXRegisterObjectNV(
                g_dxDevHandle, g_interopTex, g_glTex, GL_TEXTURE_2D, kWGL_ACCESS_WRITE_DISCARD_NV);
            if (!g_dxObjHandle) {
                DxgiLog("[DXGI] wglDXRegisterObjectNV failed (err=%lu)", GetLastError());
                return false;
            }

            p_glGenFramebuffers(1, &g_glFbo);
            if (!p_wglDXLockObjectsNV(g_dxDevHandle, 1, &g_dxObjHandle)) {
                DxgiLog("[DXGI] wglDXLockObjectsNV (init) failed (err=%lu)", GetLastError());
                return false;
            }

            GLint prevRead = 0, prevDraw = 0;
            p_glGetIntegerv(kGL_READ_FRAMEBUFFER_BINDING, &prevRead);
            p_glGetIntegerv(kGL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);

            p_glBindFramebuffer(kGL_FRAMEBUFFER, g_glFbo);
            p_glFramebufferTexture2D(kGL_FRAMEBUFFER, kGL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_glTex, 0);
            GLenum status = p_glCheckFramebufferStatus(kGL_FRAMEBUFFER);

            p_glBindFramebuffer(kGL_READ_FRAMEBUFFER, static_cast<GLuint>(prevRead));
            p_glBindFramebuffer(kGL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw));
            p_wglDXUnlockObjectsNV(g_dxDevHandle, 1, &g_dxObjHandle);

            if (status != kGL_FRAMEBUFFER_COMPLETE) {
                DxgiLog("[DXGI] Interop FBO incomplete: status=0x%X", static_cast<unsigned>(status));
                return false;
            }
        }

        g_width = w;
        g_height = h;
        return true;
    }

    bool InitPipelineStates() {
        HRESULT hr = g_device->CreateVertexShader(kYFlipVS, sizeof(kYFlipVS), nullptr, &g_vs);
        if (FAILED(hr)) { DxgiLog("[DXGI] CreateVertexShader failed: hr=0x%08X", static_cast<unsigned>(hr)); return false; }

        hr = g_device->CreatePixelShader(kYFlipPS, sizeof(kYFlipPS), nullptr, &g_ps);
        if (FAILED(hr)) { DxgiLog("[DXGI] CreatePixelShader failed: hr=0x%08X", static_cast<unsigned>(hr)); return false; }

        D3D11_SAMPLER_DESC sd{};
        sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MipLODBias     = 0.0f;
        sd.MaxAnisotropy  = 1;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MinLOD         = 0.0f;
        sd.MaxLOD         = D3D11_FLOAT32_MAX;
        hr = g_device->CreateSamplerState(&sd, &g_sampler);
        if (FAILED(hr)) { DxgiLog("[DXGI] CreateSamplerState failed: hr=0x%08X", static_cast<unsigned>(hr)); return false; }

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode        = D3D11_FILL_SOLID;
        rd.CullMode        = D3D11_CULL_NONE;
        rd.DepthClipEnable = FALSE;
        hr = g_device->CreateRasterizerState(&rd, &g_rasterState);
        if (FAILED(hr)) { DxgiLog("[DXGI] CreateRasterizerState failed: hr=0x%08X", static_cast<unsigned>(hr)); return false; }

        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable           = FALSE;
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = g_device->CreateBlendState(&bd, &g_blendState);
        if (FAILED(hr)) { DxgiLog("[DXGI] CreateBlendState failed: hr=0x%08X", static_cast<unsigned>(hr)); return false; }

        D3D11_DEPTH_STENCIL_DESC dsd{};
        dsd.DepthEnable                  = FALSE;
        dsd.DepthWriteMask               = D3D11_DEPTH_WRITE_MASK_ZERO;
        dsd.DepthFunc                    = D3D11_COMPARISON_ALWAYS;
        dsd.StencilEnable                = FALSE;
        dsd.StencilReadMask              = D3D11_DEFAULT_STENCIL_READ_MASK;
        dsd.StencilWriteMask             = D3D11_DEFAULT_STENCIL_WRITE_MASK;
        dsd.FrontFace.StencilFailOp      = D3D11_STENCIL_OP_KEEP;
        dsd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
        dsd.FrontFace.StencilPassOp      = D3D11_STENCIL_OP_KEEP;
        dsd.FrontFace.StencilFunc        = D3D11_COMPARISON_ALWAYS;
        dsd.BackFace                     = dsd.FrontFace;
        hr = g_device->CreateDepthStencilState(&dsd, &g_dsState);
        if (FAILED(hr)) { DxgiLog("[DXGI] CreateDepthStencilState failed: hr=0x%08X", static_cast<unsigned>(hr)); return false; }

        return true;
    }

    void EnsureInitForFrame() {
        if (g_mode != PresentMode::Uninitialized) return;
        if (!g_gameHwnd || !IsWindow(g_gameHwnd)) return;
        if (!LoadOpenGLCoreProcs()) {
            g_mode = PresentMode::GdiFallback;
            return;
        }

        HGLRC curCtx = p_wglGetCurrentContext();
        if (!curCtx) return;
        g_boundGlCtx = curCtx;

        // Force hidden GL context swap interval to 0 so DXGI Present solely controls VSync / tearing.
        auto swapInterval = reinterpret_cast<FnWglSwapIntervalEXT>(p_wglGetProcAddress("wglSwapIntervalEXT"));
        if (swapInterval) {
            swapInterval(0);
        }

        RECT rc{};
        GetClientRect(g_gameHwnd, &rc);
        UINT w = static_cast<UINT>((rc.right - rc.left) > 0 ? (rc.right - rc.left) : 1);
        UINT h = static_cast<UINT>((rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 1);

        if (!g_hD3D11) {
            g_hD3D11 = LoadLibraryW(L"d3d11.dll");
        }
        auto pD3D11CreateDevice = g_hD3D11
            ? reinterpret_cast<FnD3D11CreateDevice>(GetProcAddress(g_hD3D11, "D3D11CreateDevice"))
            : nullptr;

        if (!pD3D11CreateDevice) {
            DxgiLog("[DXGI] d3d11.dll unavailable, falling back to GDI");
            g_mode = PresentMode::GdiFallback;
            return;
        }

        const D3D_FEATURE_LEVEL levels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };
        HRESULT hr = pD3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, static_cast<UINT>(sizeof(levels) / sizeof(levels[0])),
            D3D11_SDK_VERSION,
            &g_device, nullptr, &g_context);
        if (FAILED(hr) || !g_device || !g_context) {
            DxgiLog("[DXGI] D3D11CreateDevice failed: hr=0x%08X, falling back to GDI", static_cast<unsigned>(hr));
            ReleaseAllD3DResources();
            g_mode = PresentMode::GdiFallback;
            return;
        }

        IDXGIDevice* dxgiDev = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* fac2 = nullptr;

        hr = g_device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDev));
        if (SUCCEEDED(hr) && dxgiDev) {
            IDXGIDevice1* dxgiDev1 = nullptr;
            if (SUCCEEDED(dxgiDev->QueryInterface(__uuidof(IDXGIDevice1), reinterpret_cast<void**>(&dxgiDev1))) && dxgiDev1) {
                dxgiDev1->SetMaximumFrameLatency(1);
                dxgiDev1->Release();
            }
            hr = dxgiDev->GetAdapter(&adapter);
        }
        if (SUCCEEDED(hr) && adapter) hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&fac2));

        if (FAILED(hr) || !fac2) {
            SafeRelease(fac2);
            SafeRelease(adapter);
            SafeRelease(dxgiDev);
            DxgiLog("[DXGI] Failed to get IDXGIFactory2: hr=0x%08X, falling back to GDI", static_cast<unsigned>(hr));
            ReleaseAllD3DResources();
            g_mode = PresentMode::GdiFallback;
            return;
        }

        g_allowTearing = FALSE;
        IDXGIFactory5* fac5 = nullptr;
        if (SUCCEEDED(fac2->QueryInterface(__uuidof(IDXGIFactory5), reinterpret_cast<void**>(&fac5))) && fac5) {
            fac5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &g_allowTearing, sizeof(g_allowTearing));
            fac5->Release();
        }

        // Prefer DXGI_SWAP_EFFECT_FLIP_DISCARD + 3 buffers + FRAME_LATENCY_WAITABLE_OBJECT (+ ALLOW_TEARING)
        // so CPU and GPU pipeline cleanly in parallel (no scanout buffer stalls) while strictly capping
        // in-flight latency to 1 frame (+ NVIDIA Reflex Boost on NVIDIA GPUs).
        DXGI_SWAP_CHAIN_DESC1 scd{};
        scd.Width = w;
        scd.Height = h;
        scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.SampleDesc.Count = 1;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = 3;
        scd.Scaling = DXGI_SCALING_STRETCH;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        g_swapFlags = (g_allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u) |
                      DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        scd.Flags = g_swapFlags;
        hr = fac2->CreateSwapChainForHwnd(g_device, g_gameHwnd, &scd, nullptr, nullptr, &g_swapChain);
        if (FAILED(hr)) {
            g_swapFlags = g_allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
            scd.Flags = g_swapFlags;
            hr = fac2->CreateSwapChainForHwnd(g_device, g_gameHwnd, &scd, nullptr, nullptr, &g_swapChain);
        }
        if (FAILED(hr)) {
            scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            scd.Flags = 0;
            g_allowTearing = FALSE;
            g_swapFlags = 0;
            hr = fac2->CreateSwapChainForHwnd(g_device, g_gameHwnd, &scd, nullptr, nullptr, &g_swapChain);
        }

        if (SUCCEEDED(hr) && g_swapChain) {
            fac2->MakeWindowAssociation(g_gameHwnd, DXGI_MWA_NO_ALT_ENTER);
            if ((g_swapFlags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0) {
                IDXGISwapChain2* sc2 = nullptr;
                if (SUCCEEDED(g_swapChain->QueryInterface(__uuidof(IDXGISwapChain2), reinterpret_cast<void**>(&sc2))) && sc2) {
                    sc2->SetMaximumFrameLatency(1);
                    // Keep the initial semaphore token intact so waiting after Present allows
                    // 1 frame in flight (true CPU/GPU overlap = max(T_cpu, T_gpu), never serialized).
                    g_latencyWaitable = sc2->GetFrameLatencyWaitableObject();
                    sc2->Release();
                }
            }
        }

        SafeRelease(fac2);
        SafeRelease(adapter);
        SafeRelease(dxgiDev);

        if (FAILED(hr) || !g_swapChain || !InitPipelineStates()) {
            DxgiLog("[DXGI] SwapChain/pipeline init failed: hr=0x%08X, falling back to GDI", static_cast<unsigned>(hr));
            ReleaseAllD3DResources();
            g_mode = PresentMode::GdiFallback;
            return;
        }

        // Enable NVIDIA Reflex + Boost on our D3D11 device (no-op on AMD/Intel)
        InitNvReflex(g_device);

        // Try zero-copy GPU WGL_NV_DX_interop2 first
        bool interopReady = false;
        GLint glSamples = 0;
        if (LoadInteropProcs()) {
            // Query GL_SAMPLES specifically on the default framebuffer (FBO 0, draw target per GL spec)
            GLint prevDraw = 0;
            p_glGetIntegerv(kGL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
            p_glBindFramebuffer(kGL_DRAW_FRAMEBUFFER, 0);
            p_glGetIntegerv(kGL_SAMPLES, &glSamples);
            p_glBindFramebuffer(kGL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw));
            g_isMsaa = (glSamples > 1);

            g_dxDevHandle = p_wglDXOpenDeviceNV(g_device);
            if (g_dxDevHandle) {
                if (CreateBackbufferAndInterop(w, h, true)) {
                    interopReady = true;
                } else {
                    ReleaseSizeDependentResources();
                    p_wglDXCloseDeviceNV(g_dxDevHandle);
                    g_dxDevHandle = nullptr;
                }
            }
        }

        if (interopReady) {
            g_mode = PresentMode::DxgiInterop;
            DxgiLog("[DXGI] Flip-Model presenter active (WGL_NV_DX_interop2): %ux%u, Buffers=3, MSAA=%d, AllowTearing=%d, Waitable=%d, ReflexBoost=%d, VSync=%s",
                    w, h, glSamples, g_allowTearing ? 1 : 0, g_latencyWaitable ? 1 : 0,
                    g_nvReflexActive ? 1 : 0, g_disableVSync ? "OFF" : "ON");
            return;
        }

        // Fallback: CPU glReadPixels -> D3D11 Flip-Model (still fixes Discord/PrintScreen!)
        if (CreateBackbufferAndInterop(w, h, false)) {
            g_mode = PresentMode::DxgiCpuUpload;
            DxgiLog("[DXGI] Flip-Model presenter active (CPU upload fallback, WGL_NV_DX_interop2 unavailable): %ux%u, AllowTearing=%d, VSync=%s",
                    w, h, g_allowTearing ? 1 : 0, g_disableVSync ? "OFF" : "ON");
            return;
        }

        DxgiLog("[DXGI] All D3D11 paths failed, using GDI fallback");
        ReleaseAllD3DResources();
        g_mode = PresentMode::GdiFallback;
    }

    bool HandleResizeIfNeeded(UINT& outW, UINT& outH) {
        if (!g_gameHwnd || !IsWindow(g_gameHwnd) || IsIconic(g_gameHwnd)) {
            return false;
        }
        RECT rc{};
        if (!GetClientRect(g_gameHwnd, &rc)) return false;
        UINT w = static_cast<UINT>((rc.right - rc.left) > 0 ? (rc.right - rc.left) : 0);
        UINT h = static_cast<UINT>((rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 0);
        if (w == 0 || h == 0) return false;

        outW = w;
        outH = h;

        if (w == g_width && h == g_height) {
            return true;
        }

        // Keep hidden OpenGL offscreen window sized identically to visible client area
        if (g_offscreenHwnd) {
            SetWindowPos(g_offscreenHwnd, nullptr, 0, 0,
                         static_cast<int>(w), static_cast<int>(h),
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        if (g_mode == PresentMode::DxgiInterop || g_mode == PresentMode::DxgiCpuUpload) {
            ReleaseSizeDependentResources();
            if (g_context) {
                g_context->OMSetRenderTargets(0, nullptr, nullptr);
            }
            HRESULT hr = g_swapChain->ResizeBuffers(3, w, h, DXGI_FORMAT_B8G8R8A8_UNORM, g_swapFlags);
            if (FAILED(hr)) {
                DxgiLog("[DXGI] ResizeBuffers(%ux%u) failed: hr=0x%08X, reinitializing", w, h, static_cast<unsigned>(hr));
                ReleaseAllD3DResources();
                return false;
            }
            bool useInterop = (g_mode == PresentMode::DxgiInterop);
            if (!CreateBackbufferAndInterop(w, h, useInterop)) {
                ReleaseAllD3DResources();
                return false;
            }
            DxgiLog("[DXGI] Resized swapchain to %ux%u", w, h);
            // Skip this single transition frame so MSAA GL backbuffer renders at the new size next frame.
            return false;
        }

        g_width = w;
        g_height = h;
        return true;
    }

    void SubmitSwapChainPresent() {
        UINT syncInterval = g_disableVSync ? 0u : 1u;
        UINT presentFlags = (g_disableVSync && g_allowTearing) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
        HRESULT hr = g_swapChain->Present(syncInterval, presentFlags);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            DxgiLog("[DXGI] Device lost (hr=0x%08X), reinitializing on next frame", static_cast<unsigned>(hr));
            ReleaseAllD3DResources();
            return;
        }

        if (hr == S_OK) {
            // 1. Cap DXGI Flip-Model queue to max 1 frame in flight while preserving CPU/GPU overlap
            if (g_latencyWaitable) {
                WaitForSingleObjectEx(g_latencyWaitable, 100, FALSE);
            }
            // 2. NVIDIA Reflex low-latency pacing (no-op on AMD/Intel)
            if (g_nvReflexActive && p_nvD3DSleep && g_device) {
                p_nvD3DSleep(g_device);
            }
        }
    }

    void DrawYFlipAndPresent() {
        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width    = static_cast<float>(g_width);
        vp.Height   = static_cast<float>(g_height);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;

        g_context->OMSetRenderTargets(1, &g_backBufferRtv, nullptr);
        g_context->OMSetBlendState(g_blendState, nullptr, 0xFFFFFFFFu);
        g_context->OMSetDepthStencilState(g_dsState, 0);
        g_context->RSSetState(g_rasterState);
        g_context->RSSetViewports(1, &vp);
        g_context->IASetInputLayout(nullptr);
        g_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_context->VSSetShader(g_vs, nullptr, 0);
        g_context->PSSetShader(g_ps, nullptr, 0);
        g_context->PSSetShaderResources(0, 1, &g_interopSrv);
        g_context->PSSetSamplers(0, 1, &g_sampler);

        g_context->Draw(3, 0);

        // Unbind SRV/RTV cleanly before next frame's WGL/DX interop lock
        ID3D11ShaderResourceView* nullSrv = nullptr;
        g_context->PSSetShaderResources(0, 1, &nullSrv);
        g_context->OMSetRenderTargets(0, nullptr, nullptr);

        SubmitSwapChainPresent();
    }

    void CopyDirectAndPresent() {
        ID3D11Texture2D* backBuf = nullptr;
        if (SUCCEEDED(g_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuf))) && backBuf) {
            g_context->CopyResource(backBuf, g_interopTex);
            backBuf->Release();
        }
        SubmitSwapChainPresent();
    }

    BOOL PresentInternal(HDC hdc) {
        if (!g_gameHwnd || !IsWindow(g_gameHwnd)) return TRUE;

        // If the GL context changed unexpectedly, reinitialize interop against the new context
        if (p_wglGetCurrentContext && g_boundGlCtx && p_wglGetCurrentContext() != g_boundGlCtx) {
            ReleaseAllD3DResources();
        }

        EnsureInitForFrame();
        if (g_mode == PresentMode::Uninitialized) {
            return TRUE;
        }

        UINT w = 0, h = 0;
        if (!HandleResizeIfNeeded(w, h)) {
            return TRUE;
        }

        if (g_mode == PresentMode::DxgiInterop) {
            GLint prevReadFbo = 0, prevDrawFbo = 0, prevReadBuf = GL_BACK;
            p_glGetIntegerv(kGL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
            p_glGetIntegerv(kGL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
            p_glGetIntegerv(GL_READ_BUFFER, &prevReadBuf);
            GLboolean prevScissor = p_glIsEnabled(GL_SCISSOR_TEST);

            if (prevScissor) p_glDisable(GL_SCISSOR_TEST);

            if (p_wglDXLockObjectsNV(g_dxDevHandle, 1, &g_dxObjHandle)) {
                p_glBindFramebuffer(kGL_READ_FRAMEBUFFER, 0);
                p_glReadBuffer(GL_BACK);
                p_glBindFramebuffer(kGL_DRAW_FRAMEBUFFER, g_glFbo);

                if (g_isMsaa) {
                    // Non-flipped 1:1 blit (required by OpenGL spec for MSAA resolve on all GPUs).
                    // Y-flip + opaque alpha is performed in D3D11 shader during swapchain draw.
                    p_glBlitFramebuffer(
                        0, 0, static_cast<GLint>(g_width), static_cast<GLint>(g_height),
                        0, 0, static_cast<GLint>(g_width), static_cast<GLint>(g_height),
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);
                } else {
                    // Non-MSAA fast path: Y-flip directly in glBlitFramebuffer, then CopyResource!
                    p_glBlitFramebuffer(
                        0, 0, static_cast<GLint>(g_width), static_cast<GLint>(g_height),
                        0, static_cast<GLint>(g_height), static_cast<GLint>(g_width), 0,
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);
                }

                p_glBindFramebuffer(kGL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
                p_glBindFramebuffer(kGL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDrawFbo));
                if (prevReadFbo == 0) {
                    p_glReadBuffer(static_cast<GLenum>(prevReadBuf));
                }
                p_wglDXUnlockObjectsNV(g_dxDevHandle, 1, &g_dxObjHandle);
            }

            if (prevScissor) p_glEnable(GL_SCISSOR_TEST);

            if (g_isMsaa) {
                DrawYFlipAndPresent();
            } else {
                CopyDirectAndPresent();
            }
            return TRUE;
        }

        // CPU fallback paths (only if WGL_NV_DX_interop2 or D3D11 is unavailable)
        size_t needBytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
        if (g_cpuReadbackBuf.size() < needBytes) {
            g_cpuReadbackBuf.resize(needBytes);
        }

        GLint prevReadFbo = 0, prevReadBuf = GL_BACK, prevPackAlign = 4;
        p_glGetIntegerv(kGL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
        p_glGetIntegerv(GL_READ_BUFFER, &prevReadBuf);
        p_glGetIntegerv(GL_PACK_ALIGNMENT, &prevPackAlign);

        if (p_glBindFramebuffer) p_glBindFramebuffer(kGL_READ_FRAMEBUFFER, 0);
        p_glReadBuffer(GL_BACK);
        p_glPixelStorei(GL_PACK_ALIGNMENT, 4);
        p_glReadPixels(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h),
                       kGL_BGRA, GL_UNSIGNED_BYTE, g_cpuReadbackBuf.data());

        p_glPixelStorei(GL_PACK_ALIGNMENT, prevPackAlign);
        if (p_glBindFramebuffer) p_glBindFramebuffer(kGL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
        if (prevReadFbo == 0) p_glReadBuffer(static_cast<GLenum>(prevReadBuf));

        if (g_mode == PresentMode::DxgiCpuUpload) {
            g_context->UpdateSubresource(g_interopTex, 0, nullptr, g_cpuReadbackBuf.data(), w * 4u, 0);
            DrawYFlipAndPresent();
            return TRUE;
        }

        // GDI last-resort fallback (glReadPixels bottom-up matches positive biHeight DIB!)
        HDC visDc = g_origGetDC ? g_origGetDC(g_gameHwnd) : GetDC(g_gameHwnd);
        if (visDc) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth       = static_cast<LONG>(w);
            bmi.bmiHeader.biHeight      = static_cast<LONG>(h);
            bmi.bmiHeader.biPlanes      = 1;
            bmi.bmiHeader.biBitCount    = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            SetDIBitsToDevice(visDc, 0, 0, w, h, 0, 0, 0, h,
                              g_cpuReadbackBuf.data(), &bmi, DIB_RGB_COLORS);
            if (g_origReleaseDC) g_origReleaseDC(g_gameHwnd, visDc);
            else ReleaseDC(g_gameHwnd, visDc);
        }
        (void)hdc;
        return TRUE;
    }

    BOOL WINAPI Hook_WglSwapBuffers(HDC hdc) {
        if (g_enabled && hdc != nullptr && hdc == g_offscreenDC) {
            return PresentInternal(hdc);
        }
        return g_origWglSwapBuffers ? g_origWglSwapBuffers(hdc) : FALSE;
    }

    bool InstallWglSwapBuffersHook() {
        if (g_wglHookTried) return g_wglHooked;
        g_wglHookTried = true;

        if (!LoadOpenGLCoreProcs() || !g_hOpenGL32) return false;
        BYTE* target = reinterpret_cast<BYTE*>(GetProcAddress(g_hOpenGL32, "wglSwapBuffers"));
        if (!target) return false;

        // Case 1: Standard Win32 hotpatch prologue: 8B FF 55 8B EC (mov edi,edi; push ebp; mov ebp,esp)
        static const BYTE kHotpatchPrologue[5] = { 0x8B, 0xFF, 0x55, 0x8B, 0xEC };
        // Case 2: Already hooked with a 5-byte relative JMP (E9 rel32) - chain cleanly
        // Case 3: Hotpatched via EB F9 (short jmp -5) to a 5-byte E9 at target-5 - chain cleanly
        bool isHotpatch = (std::memcmp(target, kHotpatchPrologue, 5) == 0);
        bool isRelJmp   = (target[0] == 0xE9);
        bool isShortHp  = (target[0] == 0xEB && target[1] == 0xF9 && target[-5] == 0xE9);

        if (!isHotpatch && !isRelJmp && !isShortHp) {
            DxgiLog("[DXGI] wglSwapBuffers unexpected prologue (%02X %02X %02X %02X %02X), using IAT present",
                    target[0], target[1], target[2], target[3], target[4]);
            return false;
        }

        BYTE* tramp = static_cast<BYTE*>(
            VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!tramp) return false;

        if (isHotpatch) {
            std::memcpy(tramp, target, 5);
            tramp[5] = 0xE9;
            DWORD backRel = static_cast<DWORD>(
                (reinterpret_cast<uintptr_t>(target) + 5u) -
                (reinterpret_cast<uintptr_t>(tramp) + 10u));
            std::memcpy(tramp + 6, &backRel, 4);
        } else {
            BYTE* jmpSite = isRelJmp ? target : (target - 5);
            int32_t existingRel = 0;
            std::memcpy(&existingRel, jmpSite + 1, 4);
            uintptr_t existingDest = static_cast<uintptr_t>(
                reinterpret_cast<intptr_t>(jmpSite) + 5 + existingRel);
            tramp[0] = 0xE9;
            DWORD chainRel = static_cast<DWORD>(
                existingDest - (reinterpret_cast<uintptr_t>(tramp) + 5u));
            std::memcpy(tramp + 1, &chainRel, 4);
        }
        FlushInstructionCache(GetCurrentProcess(), tramp, 16);
        g_origWglSwapBuffers = reinterpret_cast<FnWglSwapBuffers>(tramp);

        BYTE* patchAddr = isShortHp ? (target - 5) : target;
        DWORD oldProt = 0;
        if (!VirtualProtect(patchAddr, 5, PAGE_EXECUTE_READWRITE, &oldProt)) {
            return false;
        }
        patchAddr[0] = 0xE9;
        DWORD hookRel = static_cast<DWORD>(
            reinterpret_cast<uintptr_t>(&Hook_WglSwapBuffers) -
            (reinterpret_cast<uintptr_t>(patchAddr) + 5u));
        std::memcpy(patchAddr + 1, &hookRel, 4);
        VirtualProtect(patchAddr, 5, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), patchAddr, 5);

        g_wglHooked = true;
        DxgiLog("[DXGI] Hooked opengl32!wglSwapBuffers (mode=%s)",
                isHotpatch ? "hotpatch" : (isRelJmp ? "chain-jmp" : "chain-short"));
        return true;
    }

    void DestroyOffscreenWindow() {
        ReleaseAllD3DResources();
        if (g_offscreenHwnd && g_offscreenDC) {
            if (g_origReleaseDC) g_origReleaseDC(g_offscreenHwnd, g_offscreenDC);
            else ReleaseDC(g_offscreenHwnd, g_offscreenDC);
            g_offscreenDC = nullptr;
        }
        if (g_offscreenHwnd) {
            DestroyWindow(g_offscreenHwnd);
            g_offscreenHwnd = nullptr;
        }
        g_gameHwnd = nullptr;
    }

    bool IsTargetXOglWindow(HWND hWnd) {
        if (!hWnd || !IsWindow(hWnd)) return false;
        wchar_t cls[32]{};
        if (GetClassNameW(hWnd, cls, 32) <= 0) return false;
        if (_wcsicmp(cls, L"XOglWindow") != 0) return false;

        // Exclusive Fullscreen in WormsMayhem.exe sets WS_EX_TOPMOST on XOglWindow.
        // Skip DXGI redirection for Exclusive Fullscreen so native fullscreen stays untouched.
        LONG exStyle = GetWindowLongW(hWnd, GWL_EXSTYLE);
        if ((exStyle & WS_EX_TOPMOST) != 0) {
            DxgiLog("[DXGI] Exclusive Fullscreen detected (WS_EX_TOPMOST), bypassing DXGI presenter");
            return false;
        }
        return true;
    }

    HDC WINAPI Hook_GetDC(HWND hWnd) {
        if (g_enabled && IsTargetXOglWindow(hWnd)) {
            if (hWnd == g_gameHwnd && g_offscreenDC != nullptr) {
                return g_offscreenDC;
            }

            // New XOglWindow (first launch or MSAA window recreation) -> fresh offscreen HWND
            DestroyOffscreenWindow();

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            if (!g_classReg) {
                WNDCLASSEXW wc{};
                wc.cbSize        = sizeof(wc);
                wc.style         = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
                wc.lpfnWndProc   = DefWindowProcW;
                wc.hInstance     = hInst;
                wc.lpszClassName = L"WUM_DxgiOffscreenGL";
                if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
                    g_classReg = true;
                }
            }

            if (g_classReg) {
                RECT rc{};
                GetClientRect(hWnd, &rc);
                int w = (rc.right - rc.left) > 0 ? (rc.right - rc.left) : 640;
                int h = (rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 480;

                HWND hOff = CreateWindowExW(
                    WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                    L"WUM_DxgiOffscreenGL",
                    L"",
                    WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                    0, 0, w, h,
                    nullptr, nullptr, hInst, nullptr);
                if (hOff) {
                    HDC offDc = g_origGetDC ? g_origGetDC(hOff) : GetDC(hOff);
                    if (offDc) {
                        g_gameHwnd      = hWnd;
                        g_offscreenHwnd = hOff;
                        g_offscreenDC   = offDc;
                        return offDc;
                    }
                    DestroyWindow(hOff);
                }
            }
        }
        return g_origGetDC ? g_origGetDC(hWnd) : GetDC(hWnd);
    }

    int WINAPI Hook_ReleaseDC(HWND hWnd, HDC hDC) {
        if (g_enabled && hDC != nullptr && hDC == g_offscreenDC) {
            DestroyOffscreenWindow();
            return 1;
        }
        return g_origReleaseDC ? g_origReleaseDC(hWnd, hDC) : ReleaseDC(hWnd, hDC);
    }
}

namespace DxgiPresent {
    bool Install(bool enable, bool disableVSync, MemUtil::LogFn log) {
        g_enabled      = enable;
        g_disableVSync = disableVSync;
        if (!enable) {
            if (log) log("[DXGI] Flip-Model presenter disabled by config");
            return false;
        }

        bool okGet = InstallExeIatHook("USER32.dll", "GetDC",
                                       reinterpret_cast<void*>(&Hook_GetDC),
                                       reinterpret_cast<void**>(&g_origGetDC));
        bool okRel = InstallExeIatHook("USER32.dll", "ReleaseDC",
                                       reinterpret_cast<void*>(&Hook_ReleaseDC),
                                       reinterpret_cast<void**>(&g_origReleaseDC));
        if (!okGet || !okRel) {
            g_enabled = false;
            if (log) log("[DXGI] Failed to hook GetDC/ReleaseDC IAT (get=%d rel=%d), disabled",
                         okGet ? 1 : 0, okRel ? 1 : 0);
            return false;
        }

        if (log) log("[DXGI] Flip-Model presenter armed (GetDC/ReleaseDC IAT hooks installed, VSync=%s)",
                     disableVSync ? "OFF" : "ON");
        return true;
    }

    bool IsActiveForDC(HDC hdc) {
        return g_enabled && hdc != nullptr && hdc == g_offscreenDC;
    }

    bool EnsureWglHook(HDC hdc) {
        if (!IsActiveForDC(hdc)) return false;
        return InstallWglSwapBuffersHook();
    }

    BOOL PresentNow(HDC hdc) {
        if (!IsActiveForDC(hdc)) return FALSE;
        return PresentInternal(hdc);
    }

    bool PatchPluginWindowFromDC(HMODULE hPlugin) {
        if (!g_enabled || !hPlugin) return false;
        return InstallModuleIatHook(hPlugin, "USER32.dll", "WindowFromDC",
                                    reinterpret_cast<void*>(&Hook_PluginWindowFromDC), nullptr);
    }

    void Shutdown(bool processTerminating) {
        g_enabled = false;
        if (processTerminating) {
            // Do not call D3D11/WGL Release inside DllMain(DLL_PROCESS_DETACH) on ExitProcess.
            return;
        }
        DestroyOffscreenWindow();
    }
}
