#pragma once

#include "../common/config.h"
#include "mem_util.h"

namespace WumMouseFix {
    using FnRawShowCursor = int(WINAPI*)(BOOL);

    void SetRawShowCursorFn(FnRawShowCursor fn);
    void Install(const PatchConfig& cfg, const wchar_t* exeDirW, MemUtil::LogFn patchLog);

    bool    IsHardwareCursorEnabled();
    bool    IsHardwareCursorActive();
    bool    IsRawInputEnabled();
    bool    IsMatchMouseActive();
    void    GetPendingMatchPixels(double& outScaledX, double& outScaledY);
    void    GetHeadUnbakedPixels(double& outScaledX, double& outScaledY);
    void    SetAimQueueTracking(bool active);
    void    OnAimYawDequeued(int uninvertedDx);
    void    OnAimPitchDequeued(int uninvertedDy);
    void    ConsumeTickMatchPixels(double& outBakedScaledX, double& outBakedScaledY);
    void    ResetPendingMatchPixels();
    HCURSOR GetHardwareCursorHandle();
    void    OnRawMouseDelta(LONG dx, LONG dy);
    void    OnFrameHeartbeat();
    void    OnWindowActivated(bool active);
}
