#include "crash_handler.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace {
    struct CrashWork {
        EXCEPTION_POINTERS* ep       = nullptr;
        DWORD               threadId = 0;
    };

    wchar_t                        g_exeDir[MAX_PATH]{};
    volatile LONG                  g_inCrash   = 0;
    LPTOP_LEVEL_EXCEPTION_FILTER   g_prevFilter = nullptr;
    CrashWork                      g_crashWork{};

    using FnMiniDumpWriteDump = BOOL(WINAPI*)(
        HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
        PMINIDUMP_EXCEPTION_INFORMATION,
        PMINIDUMP_USER_STREAM_INFORMATION,
        PMINIDUMP_CALLBACK_INFORMATION);
    using FnSymInitialize = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
    using FnSymCleanup    = BOOL(WINAPI*)(HANDLE);
    using FnStackWalk64   = BOOL(WINAPI*)(
        DWORD, HANDLE, HANDLE, LPSTACKFRAME64, PVOID,
        PREAD_PROCESS_MEMORY_ROUTINE64,
        PFUNCTION_TABLE_ACCESS_ROUTINE64,
        PGET_MODULE_BASE_ROUTINE64,
        PTRANSLATE_ADDRESS_ROUTINE64);
    using FnSymFunctionTableAccess64 = PVOID(WINAPI*)(HANDLE, DWORD64);
    using FnSymGetModuleBase64       = DWORD64(WINAPI*)(HANDLE, DWORD64);

    void WriteText(HANDLE h, const char* fmt, ...) {
        if (h == INVALID_HANDLE_VALUE) return;
        char buf[1024]{};
        va_list ap;
        va_start(ap, fmt);
        int n = std::vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
        va_end(ap);
        if (n > 0) {
            if (n >= static_cast<int>(sizeof(buf))) n = static_cast<int>(sizeof(buf)) - 1;
            DWORD written = 0;
            WriteFile(h, buf, static_cast<DWORD>(n), &written, nullptr);
        }
    }

    const char* ExceptionCodeName(DWORD code) {
        switch (code) {
            case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION";
            case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
            case EXCEPTION_BREAKPOINT:               return "EXCEPTION_BREAKPOINT";
            case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
            case EXCEPTION_FLT_DENORMAL_OPERAND:     return "EXCEPTION_FLT_DENORMAL_OPERAND";
            case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
            case EXCEPTION_FLT_INVALID_OPERATION:    return "EXCEPTION_FLT_INVALID_OPERATION";
            case EXCEPTION_FLT_OVERFLOW:             return "EXCEPTION_FLT_OVERFLOW";
            case EXCEPTION_FLT_UNDERFLOW:            return "EXCEPTION_FLT_UNDERFLOW";
            case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION";
            case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
            case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO";
            case EXCEPTION_INT_OVERFLOW:             return "EXCEPTION_INT_OVERFLOW";
            case EXCEPTION_INVALID_DISPOSITION:      return "EXCEPTION_INVALID_DISPOSITION";
            case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
            case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
            case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW";
            case 0xE06D7363u:                        return "CPP_EH_EXCEPTION";
            case 0xC0000409u:                        return "STATUS_STACK_BUFFER_OVERRUN";
            case 0xC0000374u:                        return "STATUS_HEAP_CORRUPTION";
            default:                                 return "UNKNOWN_EXCEPTION";
        }
    }

    void FormatAddressModule(DWORD addr, char* out, size_t outCap) {
        HMODULE hMod = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(static_cast<uintptr_t>(addr)),
                &hMod) && hMod)
        {
            wchar_t pathW[MAX_PATH]{};
            DWORD len = GetModuleFileNameW(hMod, pathW, MAX_PATH);
            if (len > 0 && len < MAX_PATH) {
                const wchar_t* baseW = wcsrchr(pathW, L'\\');
                if (!baseW) baseW = wcsrchr(pathW, L'/');
                baseW = baseW ? (baseW + 1) : pathW;

                char baseUtf8[MAX_PATH]{};
                WideCharToMultiByte(CP_UTF8, 0, baseW, -1, baseUtf8, static_cast<int>(sizeof(baseUtf8)), nullptr, nullptr);
                DWORD offset = addr - static_cast<DWORD>(reinterpret_cast<uintptr_t>(hMod));
                std::snprintf(out, outCap, "%s+0x%08lX", baseUtf8, static_cast<unsigned long>(offset));
                return;
            }
        }
        std::snprintf(out, outCap, "<unknown>");
    }

    void BuildCrashPath(const wchar_t* fileName, wchar_t* out, size_t outCap) {
        out[0] = L'\0';
        if (!g_exeDir[0]) return;
        wcsncpy_s(out, outCap, g_exeDir, _TRUNCATE);
        wcsncat_s(out, outCap, fileName, _TRUNCATE);
    }

    void WriteCrashArtifacts(const CrashWork* work) {
        if (!work || !work->ep || !g_exeDir[0]) return;

        HMODULE hDbgHelp = LoadLibraryW(L"dbghelp.dll");
        auto pMiniDumpWriteDump = hDbgHelp
            ? reinterpret_cast<FnMiniDumpWriteDump>(GetProcAddress(hDbgHelp, "MiniDumpWriteDump"))
            : nullptr;
        auto pSymInitialize = hDbgHelp
            ? reinterpret_cast<FnSymInitialize>(GetProcAddress(hDbgHelp, "SymInitialize"))
            : nullptr;
        auto pSymCleanup = hDbgHelp
            ? reinterpret_cast<FnSymCleanup>(GetProcAddress(hDbgHelp, "SymCleanup"))
            : nullptr;
        auto pStackWalk64 = hDbgHelp
            ? reinterpret_cast<FnStackWalk64>(GetProcAddress(hDbgHelp, "StackWalk64"))
            : nullptr;
        auto pSymFuncTableAccess64 = hDbgHelp
            ? reinterpret_cast<FnSymFunctionTableAccess64>(GetProcAddress(hDbgHelp, "SymFunctionTableAccess64"))
            : nullptr;
        auto pSymGetModuleBase64 = hDbgHelp
            ? reinterpret_cast<FnSymGetModuleBase64>(GetProcAddress(hDbgHelp, "SymGetModuleBase64"))
            : nullptr;

        // 1. Write WUM.Crash.dmp
        bool dumpOk = false;
        DWORD dumpErr = 0;
        wchar_t dmpPath[MAX_PATH]{};
        BuildCrashPath(L"WUM.Crash.dmp", dmpPath, MAX_PATH);
        if (pMiniDumpWriteDump && dmpPath[0]) {
            HANDLE hDmp = CreateFileW(dmpPath, GENERIC_WRITE, 0, nullptr,
                                      CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hDmp != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION mei{};
                mei.ThreadId          = work->threadId;
                mei.ExceptionPointers = work->ep;
                mei.ClientPointers    = FALSE;

                MINIDUMP_TYPE richType = static_cast<MINIDUMP_TYPE>(
                    MiniDumpWithIndirectlyReferencedMemory |
                    MiniDumpScanMemory |
                    MiniDumpWithThreadInfo);
                dumpOk = pMiniDumpWriteDump(
                    GetCurrentProcess(), GetCurrentProcessId(), hDmp,
                    richType, &mei, nullptr, nullptr) != FALSE;
                if (!dumpOk) {
                    // Retry with minimal flags if dbghelp rejected extended flags
                    SetFilePointer(hDmp, 0, nullptr, FILE_BEGIN);
                    SetEndOfFile(hDmp);
                    dumpOk = pMiniDumpWriteDump(
                        GetCurrentProcess(), GetCurrentProcessId(), hDmp,
                        MiniDumpNormal, &mei, nullptr, nullptr) != FALSE;
                    if (!dumpOk) dumpErr = GetLastError();
                }
                CloseHandle(hDmp);
            } else {
                dumpErr = GetLastError();
            }
        }

        // 2. Write WUM.Crash.log
        wchar_t logPath[MAX_PATH]{};
        BuildCrashPath(L"WUM.Crash.log", logPath, MAX_PATH);
        HANDLE hLog = logPath[0]
            ? CreateFileW(logPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)
            : INVALID_HANDLE_VALUE;

        if (hLog != INVALID_HANDLE_VALUE) {
            SYSTEMTIME st{};
            GetLocalTime(&st);

            const EXCEPTION_RECORD* er = work->ep->ExceptionRecord;
            const CONTEXT* ctx = work->ep->ContextRecord;
            DWORD code = er ? er->ExceptionCode : 0;
            DWORD faultAddr = er ? static_cast<DWORD>(reinterpret_cast<uintptr_t>(er->ExceptionAddress)) : 0;

            char faultMod[320]{};
            FormatAddressModule(faultAddr, faultMod, sizeof(faultMod));

            WriteText(hLog, "=== WUM Ultimate Patch Crash Report ===\r\n");
            WriteText(hLog, "Time:      %04u-%02u-%02u %02u:%02u:%02u.%03u\r\n",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
            WriteText(hLog, "PID/TID:   %lu / %lu\r\n",
                      static_cast<unsigned long>(GetCurrentProcessId()),
                      static_cast<unsigned long>(work->threadId));
            WriteText(hLog, "Exception: 0x%08lX (%s)\r\n",
                      static_cast<unsigned long>(code), ExceptionCodeName(code));
            WriteText(hLog, "Address:   0x%08lX (%s)\r\n",
                      static_cast<unsigned long>(faultAddr), faultMod);

            if (er && (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR) &&
                er->NumberParameters >= 2)
            {
                const char* op = "access";
                if (er->ExceptionInformation[0] == 0)      op = "READ";
                else if (er->ExceptionInformation[0] == 1) op = "WRITE";
                else if (er->ExceptionInformation[0] == 8) op = "DEP_EXEC";
                WriteText(hLog, "AV Detail: %s at 0x%08lX\r\n",
                          op, static_cast<unsigned long>(er->ExceptionInformation[1]));
            }

            if (dumpOk) {
                WriteText(hLog, "Minidump:  WUM.Crash.dmp (OK)\r\n");
            } else {
                WriteText(hLog, "Minidump:  FAILED (err=%lu / 0x%lX)\r\n",
                          static_cast<unsigned long>(dumpErr), static_cast<unsigned long>(dumpErr));
            }

            if (ctx) {
                WriteText(hLog, "\r\nRegisters (x86):\r\n");
                WriteText(hLog, "  EIP=0x%08lX  ESP=0x%08lX  EBP=0x%08lX  EFlags=0x%08lX\r\n",
                          static_cast<unsigned long>(ctx->Eip),
                          static_cast<unsigned long>(ctx->Esp),
                          static_cast<unsigned long>(ctx->Ebp),
                          static_cast<unsigned long>(ctx->EFlags));
                WriteText(hLog, "  EAX=0x%08lX  EBX=0x%08lX  ECX=0x%08lX  EDX=0x%08lX\r\n",
                          static_cast<unsigned long>(ctx->Eax),
                          static_cast<unsigned long>(ctx->Ebx),
                          static_cast<unsigned long>(ctx->Ecx),
                          static_cast<unsigned long>(ctx->Edx));
                WriteText(hLog, "  ESI=0x%08lX  EDI=0x%08lX\r\n",
                          static_cast<unsigned long>(ctx->Esi),
                          static_cast<unsigned long>(ctx->Edi));

                if (pStackWalk64 && pSymFuncTableAccess64 && pSymGetModuleBase64) {
                    WriteText(hLog, "\r\nCall Stack (up to 64 frames):\r\n");
                    HANDLE hProc = GetCurrentProcess();
                    bool symInited = pSymInitialize && (pSymInitialize(hProc, nullptr, TRUE) != FALSE);

                    HANDLE hFaultThread = OpenThread(THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, work->threadId);
                    CONTEXT walkCtx = *ctx;
                    STACKFRAME64 sf{};
                    sf.AddrPC.Offset    = walkCtx.Eip;
                    sf.AddrPC.Mode      = AddrModeFlat;
                    sf.AddrFrame.Offset = walkCtx.Ebp;
                    sf.AddrFrame.Mode   = AddrModeFlat;
                    sf.AddrStack.Offset = walkCtx.Esp;
                    sf.AddrStack.Mode   = AddrModeFlat;

                    for (int frame = 0; frame < 64; ++frame) {
                        BOOL ok = pStackWalk64(
                            IMAGE_FILE_MACHINE_I386,
                            hProc,
                            hFaultThread ? hFaultThread : GetCurrentThread(),
                            &sf,
                            &walkCtx,
                            nullptr,
                            pSymFuncTableAccess64,
                            pSymGetModuleBase64,
                            nullptr);
                        if (!ok || sf.AddrPC.Offset == 0) break;

                        DWORD pc = static_cast<DWORD>(sf.AddrPC.Offset);
                        DWORD ret = static_cast<DWORD>(sf.AddrReturn.Offset);
                        char modBuf[320]{};
                        FormatAddressModule(pc, modBuf, sizeof(modBuf));
                        WriteText(hLog, "  #%02d  0x%08lX  %-44s  (ret=0x%08lX)\r\n",
                                  frame,
                                  static_cast<unsigned long>(pc),
                                  modBuf,
                                  static_cast<unsigned long>(ret));

                        if (sf.AddrPC.Offset == sf.AddrReturn.Offset) break;
                    }

                    if (hFaultThread) CloseHandle(hFaultThread);
                    if (symInited && pSymCleanup) pSymCleanup(hProc);
                }
            }

            CloseHandle(hLog);
        }

        if (hDbgHelp) {
            FreeLibrary(hDbgHelp);
        }
    }

    DWORD WINAPI CrashWriterThread(LPVOID param) {
        WriteCrashArtifacts(static_cast<const CrashWork*>(param));
        return 0;
    }

    LONG WINAPI UnhandledExceptionProc(EXCEPTION_POINTERS* ep) {
        if (InterlockedCompareExchange(&g_inCrash, 1, 0) != 0) {
            return g_prevFilter ? g_prevFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
        }

        g_crashWork.ep       = ep;
        g_crashWork.threadId = GetCurrentThreadId();

        // Write crash report on a fresh 256 KB stack so STATUS_STACK_OVERFLOW (0xC00000FD)
        // never double-faults while generating WUM.Crash.dmp / WUM.Crash.log.
        HANDLE hThread = CreateThread(nullptr, 256 * 1024, &CrashWriterThread, &g_crashWork, 0, nullptr);
        if (hThread) {
            WaitForSingleObject(hThread, 5000);
            CloseHandle(hThread);
        } else {
            WriteCrashArtifacts(&g_crashWork);
        }

        if (g_prevFilter) {
            return g_prevFilter(ep);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
}

namespace CrashHandler {
    void Install(const wchar_t* exeDir, MemUtil::LogFn log) {
        if (exeDir && exeDir[0]) {
            wcsncpy_s(g_exeDir, MAX_PATH, exeDir, _TRUNCATE);
        }
        g_prevFilter = SetUnhandledExceptionFilter(&UnhandledExceptionProc);
        if (log) {
            log("[CrashHandler] Unhandled exception minidump + callstack logger active");
        }
    }
}
