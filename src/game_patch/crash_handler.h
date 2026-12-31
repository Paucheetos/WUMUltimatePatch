#pragma once
#include "mem_util.h"

namespace CrashHandler {
    // Installs a process-wide unhandled exception filter that writes
    // <exeDir>\WUM.Crash.dmp and <exeDir>\WUM.Crash.log on a fresh worker thread
    // (safe even for STATUS_STACK_OVERFLOW / 0xC00000FD).
    void Install(const wchar_t* exeDir, MemUtil::LogFn log);
}
