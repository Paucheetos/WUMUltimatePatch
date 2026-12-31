#pragma once

#include "mem_util.h"

namespace SmoothCamera {
    // Installs 50 Hz -> display FPS render-camera, worm, and scene-graph interpolation hooks.
    // Optional predictEnabled adds Stage 2 zero-latency render-camera mouse prediction
    // for 1st-person (HeadCam) and 3rd-person (DefaultCam) using live Raw Input deltas.
    // Purely visual: never mutates 50 Hz simulation state; restores exact vanilla camera pose before any logic tick.
    void Install(bool enabled, bool predictEnabled, MemUtil::LogFn log);

    // Restores exact vanilla 50 Hz pose after rendering finishes (called in SwapBuffers).
    void RestoreLogicPose();
}
