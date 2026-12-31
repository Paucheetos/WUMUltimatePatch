#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace MemUtil {
    using LogFn = void(*)(const char* fmt, ...);

    inline BYTE* ExeBase() {
        return reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    }

    inline BYTE* VaToPtr(DWORD va) {
        return ExeBase() + (va - 0x400000u);
    }

    inline bool MatchBytes(DWORD va, const BYTE* expected, size_t len) {
        const BYTE* p = VaToPtr(va);
        return std::memcmp(p, expected, len) == 0;
    }

    template <typename T>
    inline bool WriteValue(DWORD va, T value) {
        BYTE* p = VaToPtr(va);
        DWORD oldProt = 0;
        if (!VirtualProtect(p, sizeof(T), PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        std::memcpy(p, &value, sizeof(T));
        VirtualProtect(p, sizeof(T), oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), p, sizeof(T));
        return true;
    }

    inline bool WriteBytes(DWORD va, const BYTE* bytes, size_t len) {
        BYTE* p = VaToPtr(va);
        DWORD oldProt = 0;
        if (!VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        std::memcpy(p, bytes, len);
        VirtualProtect(p, len, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), p, len);
        return true;
    }

    inline bool MakeNOP(DWORD va, size_t len) {
        BYTE* p = VaToPtr(va);
        DWORD oldProt = 0;
        if (!VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        std::memset(p, 0x90, len);
        VirtualProtect(p, len, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), p, len);
        return true;
    }

    inline bool MakeJMP(DWORD va, void* target) {
        BYTE* p = VaToPtr(va);
        DWORD oldProt = 0;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        p[0] = 0xE9;
        DWORD rel = static_cast<DWORD>(reinterpret_cast<uintptr_t>(target) -
                                       (reinterpret_cast<uintptr_t>(p) + 5));
        std::memcpy(p + 1, &rel, 4);
        VirtualProtect(p, 5, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        return true;
    }

    inline bool MakeJMPVa(DWORD va, DWORD targetVa) {
        return MakeJMP(va, VaToPtr(targetVa));
    }

    inline bool InstallDetour(DWORD va, const BYTE* expected, int stolen, void* hook, void** origOut, LogFn log = nullptr) {
        BYTE* target = VaToPtr(va);
        if (std::memcmp(target, expected, static_cast<size_t>(stolen)) != 0) {
            if (log) log("detour 0x%08X: bytes differ from expected, skipped", (unsigned)va);
            return false;
        }
        BYTE* tramp = static_cast<BYTE*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!tramp) {
            if (log) log("detour 0x%08X: VirtualAlloc failed", (unsigned)va);
            return false;
        }
        std::memcpy(tramp, target, static_cast<size_t>(stolen));
        tramp[stolen] = 0xE9;
        DWORD backRel = static_cast<DWORD>((reinterpret_cast<uintptr_t>(target) + stolen) -
                                           (reinterpret_cast<uintptr_t>(tramp) + stolen + 5));
        std::memcpy(tramp + stolen + 1, &backRel, 4);
        *origOut = tramp;

        DWORD oldProt = 0;
        if (!VirtualProtect(target, static_cast<size_t>(stolen), PAGE_EXECUTE_READWRITE, &oldProt)) {
            if (log) log("detour 0x%08X: VirtualProtect failed", (unsigned)va);
            return false;
        }
        target[0] = 0xE9;
        DWORD rel = static_cast<DWORD>(reinterpret_cast<uintptr_t>(hook) -
                                       (reinterpret_cast<uintptr_t>(target) + 5));
        std::memcpy(target + 1, &rel, 4);
        for (int i = 5; i < stolen; ++i) target[i] = 0x90;
        VirtualProtect(target, static_cast<size_t>(stolen), oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), target, static_cast<size_t>(stolen));
        if (log) log("detour 0x%08X: installed", (unsigned)va);
        return true;
    }
}
