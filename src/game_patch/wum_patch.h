#pragma once

#include "../common/config.h"
#include "mem_util.h"

namespace WumPatch {
    void Apply(const PatchConfig& cfg, MemUtil::LogFn log);
    void Shutdown(bool processTerminating = false);
}
