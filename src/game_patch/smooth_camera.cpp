#include "smooth_camera.h"
#include "wum_mousefix.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {
    // Verified addresses for WormsMayhem.exe (Steam/GOG #1077)
    constexpr DWORD VA_G_APP                 = 0x95A100; // WormsXApp*
    constexpr DWORD VA_G_CAM_MANAGER         = 0x95C370; // CameraManagerService*
    constexpr DWORD VA_G_UI_MANAGER          = 0x95B2A4; // UI / Input manager*
    constexpr DWORD VA_G_CONTROLLED_WORM     = 0x95FB98; // Active controlled WXWormController* (holds +0xBC yawScale)
    constexpr DWORD VA_G_ACTIVE_WORM_GFX     = 0x95FB04; // Active controlled WXWormGraphicEntity*
    constexpr DWORD VA_G_WEAPON_ACCESSORY    = 0x95F8E0; // WeaponAccessoryEntity* singleton (1st-person held weapon)
    constexpr DWORD VA_MARKER_SYS_ACTIVE     = 0x9558C4; // MarkerSys initialized flag
    constexpr DWORD VA_MARKER_ARRAY_BEGIN    = 0x95590C; // MarkerEntry* (stride 0x50, pos at +0x00, active at +0x14, dirty at +0x49/+0x4A)
    constexpr DWORD VA_MARKER_ARRAY_END      = 0x955910; // MarkerEntry* end
    constexpr DWORD VA_GET_WORM_LOGIC        = 0x50BDF0; // WXWormLogicEntity* __cdecl (uint32_t wormIdx)
    constexpr DWORD VA_CAMMGR_NO_INVERT      = 0x51D8F0; // bool __thiscall (CameraManagerService*)
    constexpr DWORD VA_AIM_PITCH_MOUSE       = 0x5452C0; // void __thiscall (AimService*, int dy)
    constexpr DWORD VA_WORM_HANDLE_MSG       = 0x5AC6E0; // uint8_t __thiscall (WXWormController*, void* msg)
    constexpr DWORD VA_MSG_CAMERA_MOVED      = 0x95C42C; // XString/MsgId "Camera.MouseMoved"
    constexpr DWORD VA_MSG_INPUT_AIM_MOUSE   = 0x95FD00; // XString/MsgId "Input.AimMouse"
    constexpr DWORD VA_VTABLE_DEFAULT_CAM    = 0x854B30; // DefaultCam (3rd-person orbit)
    constexpr DWORD VA_VTABLE_HEAD_CAM       = 0x8553F0; // HeadCam (1st-person Q / Sniper)
    constexpr DWORD VA_ZCAM_UPDATE_FUDGE     = 0x533C90; // HRESULT __stdcall (void* self, void* msg)
    constexpr DWORD VA_APPLY_RENDER_CAMERA   = 0x51BCE0; // void __fastcall (void* camMgr, void* edx)
    constexpr DWORD VA_WORM_SET_VISUAL_POS   = 0x5A00B0; // void __thiscall (WXWormGraphicEntity*, WXWormLogicEntity*, uint32_t)
    constexpr DWORD VA_WORM_GFX_UPDATE       = 0x5A4740; // HRESULT __stdcall (WXWormGraphicEntity* self, void* msg)
    constexpr DWORD VA_WEAPON_ACC_UPDATE     = 0x5941F0; // HRESULT __stdcall (WeaponAccessoryEntity* self, void* msg)
    constexpr DWORD VA_WORM_MARKER_SET_POS   = 0x48EC10; // void __thiscall (void* marker, const Vec3* pos)
    constexpr DWORD VA_PAYLOAD_UPDATE_POS    = 0x57B3B0; // void __thiscall (PayloadGraphicEntity*, uint32_t renderTimeMs)
    constexpr DWORD VA_ENTITY_LOOKUP         = 0x68E4CA; // void* __cdecl (uint32_t handle)
    constexpr DWORD VA_CAST_PAYLOAD_LOGIC    = 0x4F3520; // void* __cdecl (void* entityPtr)
    constexpr DWORD VA_PAYLOAD_GET_OFF_BASE  = 0x57F640; // PayloadLogicEntity::GetVisualOffset (shared by 9/11 subclasses)
    constexpr DWORD VA_TEXT3D_UPDATE         = 0x5FB4F0; // HRESULT __stdcall (Text3DEntity* self, void* msg)
    constexpr DWORD VA_HEALTH_TEXT3D_UPDATE  = 0x5EC860; // HRESULT __stdcall (HealthText3DEntity* self, void* msg)
    constexpr DWORD VA_WEAPON_ACC_SET_ANIM   = 0x594D40; // void __thiscall (WeaponAccessoryEntity*, int32_t wormAnim, int32_t weapAnim, float time, float weight)
    constexpr DWORD VA_GFX_SET_ANIM_TIME     = 0x6A04C0; // HRESULT __thiscall (XGraphicInstance*, int32_t animId, float time, float weight)
    constexpr DWORD VA_CULLSORT_XMATRIX      = 0x6EBE38; // int __cdecl (void* actionIface, void* xmatrixNode)

    struct Vec3 {
        float x;
        float y;
        float z;
    };

    struct Quat {
        float w;
        float x;
        float y;
        float z;
    };

    // XOM XMatrix43f: 4 rows x 3 floats (row-major; rows 0..2 = basis/scale, row 3 = translation)
    struct Mat43 {
        float m[12];
    };

    struct CamPose {
        Vec3     pos;
        Vec3     lookAt;
        Vec3     up;
        float    frustum[6];
        uint32_t frustumFlags;
        bool     hasFrustum;
    };

    using FnGetWormLogic      = void*(__cdecl*)(uint32_t wormIdx);
    using FnCamMgrNoInvert    = bool(__fastcall*)(void* camMgr, void* edx);
    using FnAimPitchMouse     = void(__fastcall*)(void* self, void* edx, int dy);
    using FnWormHandleMsg     = uint8_t(__fastcall*)(void* self, void* edx, void* msg);
    using FnZCamUpdate        = HRESULT(__stdcall*)(void* self, void* msg);
    using FnApplyRenderCamera = void(__fastcall*)(void* camMgr, void* edx);
    using FnWormSetVisualPos  = void(__fastcall*)(void* self, void* edx, void* logic, uint32_t renderTimeMs);
    using FnWormMarkerSetPos  = void(__fastcall*)(void* marker, void* edx, const Vec3* pos);
    using FnPayloadUpdatePos  = void(__fastcall*)(void* self, void* edx, uint32_t renderTimeMs);
    using FnEntityLookup      = void*(__cdecl*)(uint32_t handle);
    using FnCastPayloadLogic  = void*(__cdecl*)(void* entityPtr);
    using FnText3DUpdate      = HRESULT(__stdcall*)(void* self, void* msg);
    using FnWeaponAccSetAnim  = void(__fastcall*)(void* weaponAcc, void* edx, int32_t wormAnim, int32_t weapAnim, float animTime, float weight);
    using FnGfxSetAnimTime    = HRESULT(__fastcall*)(void* gfxInst, void* edx, int32_t animId, float animTime, float weight);
    using FnGfxUpdateAnim     = HRESULT(__stdcall*)(void* gfxInst, float dt);
    using FnGfxSetVec3        = HRESULT(__stdcall*)(void* gfxInst, const Vec3* v, uint32_t force);
    using FnActionNodeHandler = int(__cdecl*)(void* actionIface, void* node);

    // XCamera vtable methods (__stdcall)
    using FnXCamGetFrustum = const void*(__stdcall*)(void* xcam);
    using FnXCamSetFrustum = HRESULT(__stdcall*)(void* xcam, const void* frustum);
    using FnXCamSetVec3    = HRESULT(__stdcall*)(void* xcam, const Vec3* v);
    using FnXCamGetVec3    = const Vec3*(__stdcall*)(void* xcam);

    FnZCamUpdate        orig_ZCamUpdate         = nullptr;
    FnApplyRenderCamera orig_ApplyRenderCamera  = nullptr;
    FnAimPitchMouse     orig_AimPitchMouse      = nullptr;
    FnWormHandleMsg     orig_WormHandleMsg      = nullptr;
    FnWormSetVisualPos  orig_WormSetVisualPos   = nullptr;
    FnText3DUpdate      orig_WormGfxUpdate      = nullptr;
    FnText3DUpdate      orig_WeaponAccUpdate    = nullptr;
    FnPayloadUpdatePos  orig_PayloadUpdatePos   = nullptr;
    FnText3DUpdate      orig_Text3DUpdate       = nullptr;
    FnText3DUpdate      orig_HealthText3DUpdate = nullptr;
    FnActionNodeHandler orig_CullSort_XMatrix   = nullptr;

    bool          g_enabled                = false;
    bool          g_predictEnabled         = false;
    bool          g_sceneHooksActive       = false;
    bool          g_wasPrimaryCamInControl = false;
    bool          g_hasHeadTrueAim         = false;
    uint32_t      g_lastHeadWormIdx        = 0xFFFFFFFFu;
    float         g_headEntryBlend         = 0.0f;
    float         g_headEntryStartDist     = -1.0f;
    float         g_smoothSwayYaw          = 0.0f;
    float         g_smoothSwayPitch        = 0.0f;
    LARGE_INTEGER g_lastHeadFrameQpc{};
    float         g_aimPitchScale          = 0.0f; // Live mousePitchScale captured from AimService (0x5452C0)
    float         g_aimPitchMin            = -1.48f; // Live weapon lower pitch limit from AimService (+0x68)
    float         g_aimPitchMax            =  1.48f; // Live weapon upper pitch limit from AimService (+0x64)
    int           g_aimPitchClampDir       = 0;    // +1 if clamped for dy>0, -1 if clamped for dy<0, 0 if free
    bool          g_inText3DReproject      = false;
    bool          g_inSyncFirstPerson      = false;
    bool          g_fpWeaponRotModified    = false;
    bool          g_hasLastRenderedCamPose = false;
    void*         g_fpWeaponGfxInst        = nullptr;
    void*         g_fpWormRootNode         = nullptr;
    void*         g_fpWeapRootNode         = nullptr;
    Vec3          g_fpWeaponSavedRot{};
    CamPose       g_lastRenderedCamPose{};
    bool          g_hasPose                = false;
    bool          g_inSceneCam             = false;
    bool          g_camMouseAccepted       = true;
    int           g_camMouseMissTicks      = 0;
    bool          g_sceneInterpActive      = false;
    bool          g_frameAlphaReady        = false;
    bool          g_poseAppliedToRenderCam = false;
    bool          g_frustumModified        = false;
    void*         g_lastAppliedXCam        = nullptr;
    uint32_t      g_lastCamIdx             = 0xFFFFFFFFu;
    uint32_t      g_logicTickId            = 1;
    uint32_t      g_renderFrameId          = 1;
    uint32_t      g_cacheEpoch             = 1;
    float         g_frameAlpha             = 1.0f;
    LARGE_INTEGER g_qpcFreq{};
    LARGE_INTEGER g_lastTickQpc{};
    double        g_tickPhaseQpcD          = 0.0;  // Lower-envelope phase-locked 50 Hz tick clock (eliminates 3/4-frame sawtooth)
    double        g_phaseMinErrSec         = 1e9;
    int           g_phaseErrCount          = 0;
    uint32_t      g_lastLogicTimeMs        = 0;
    bool          g_hasLogicTime           = false;
    double        g_tickIntervalSec        = 0.02; // 50 Hz default

    inline void ResetTickPhasePll(LARGE_INTEGER now, uint32_t logicTimeMs, bool hasTime) {
        g_tickPhaseQpcD  = static_cast<double>(now.QuadPart);
        g_phaseMinErrSec = 1e9;
        g_phaseErrCount  = 0;
        g_tickIntervalSec = 0.02;
        if (hasTime) {
            g_lastLogicTimeMs = logicTimeMs;
            g_hasLogicTime    = true;
        }
    }

    inline void StepTickPhasePll(LARGE_INTEGER now, uint32_t logicTimeMs) {
        const double nowD     = static_cast<double>(now.QuadPart);
        const double qpcFreqD = static_cast<double>(g_qpcFreq.QuadPart);
        const uint32_t dtMs   = g_hasLogicTime ? (logicTimeMs - g_lastLogicTimeMs) : 20u;
        const double stepSec  = (g_hasLogicTime && dtMs >= 5u && dtMs <= 100u)
            ? static_cast<double>(dtMs) * 0.001
            : 0.02;
        g_lastLogicTimeMs = logicTimeMs;
        g_hasLogicTime    = true;
        g_tickIntervalSec = stepSec;

        if (g_tickPhaseQpcD <= 0.0) {
            g_tickPhaseQpcD  = nowD;
            g_phaseMinErrSec = 1e9;
            g_phaseErrCount  = 0;
            return;
        }

        const double predQpc = g_tickPhaseQpcD + stepSec * qpcFreqD;
        const double errSec  = (nowD - predQpc) / qpcFreqD;
        if (errSec < 0.0 || errSec > 0.035) {
            g_tickPhaseQpcD  = nowD;
            g_phaseMinErrSec = 1e9;
            g_phaseErrCount  = 0;
            return;
        }

        g_tickPhaseQpcD = predQpc;
        if (errSec < g_phaseMinErrSec) {
            g_phaseMinErrSec = errSec;
        }
        if (++g_phaseErrCount >= 16) {
            if (g_phaseMinErrSec > 0.0003 && g_phaseMinErrSec < 0.020) {
                g_tickPhaseQpcD += (g_phaseMinErrSec - 0.0002) * 0.5 * qpcFreqD;
            }
            g_phaseMinErrSec = 1e9;
            g_phaseErrCount  = 0;
        }
    }

    CamPose g_prevPose{};
    CamPose g_currPose{};

    // --- Vector / Quaternion / Fast Affine Matrix Math ---
    inline float VecLenSq(const Vec3& v) {
        return v.x * v.x + v.y * v.y + v.z * v.z;
    }

    inline float VecLen(const Vec3& v) {
        return std::sqrt(VecLenSq(v));
    }

    inline Vec3 VecSub(const Vec3& a, const Vec3& b) {
        return { a.x - b.x, a.y - b.y, a.z - b.z };
    }

    inline Vec3 VecAdd(const Vec3& a, const Vec3& b) {
        return { a.x + b.x, a.y + b.y, a.z + b.z };
    }

    inline Vec3 VecScale(const Vec3& v, float s) {
        return { v.x * s, v.y * s, v.z * s };
    }

    inline float VecDot(const Vec3& a, const Vec3& b) {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    inline Vec3 VecCross(const Vec3& a, const Vec3& b) {
        return {
            a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x
        };
    }

    inline Vec3 VecLerp(const Vec3& a, const Vec3& b, float t) {
        return {
            a.x + (b.x - a.x) * t,
            a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t
        };
    }

    inline Vec3 VecNormalize(const Vec3& v, const Vec3& fallback) {
        float l = VecLen(v);
        if (l < 1e-6f) return fallback;
        float inv = 1.0f / l;
        return { v.x * inv, v.y * inv, v.z * inv };
    }

    inline Vec3 SlerpDir(const Vec3& a, const Vec3& b, float t) {
        float dot = std::clamp(VecDot(a, b), -1.0f, 1.0f);
        if (dot > 0.9995f) {
            return VecNormalize(VecLerp(a, b, t), b);
        }
        float theta = std::acos(dot);
        float sinTheta = std::sin(theta);
        if (sinTheta < 1e-5f) {
            return VecNormalize(VecLerp(a, b, t), b);
        }
        float w0 = std::sin((1.0f - t) * theta) / sinTheta;
        float w1 = std::sin(t * theta) / sinTheta;
        return VecNormalize({
            a.x * w0 + b.x * w1,
            a.y * w0 + b.y * w1,
            a.z * w0 + b.z * w1
        }, b);
    }

    inline bool VecNearlyEq(const Vec3& a, const Vec3& b, float eps = 1e-3f) {
        return std::fabs(a.x - b.x) <= eps &&
               std::fabs(a.y - b.y) <= eps &&
               std::fabs(a.z - b.z) <= eps;
    }

    inline bool IsFiniteFloatBits(uint32_t u) {
        return (u & 0x7F800000u) != 0x7F800000u;
    }

    inline bool IsFiniteN(const float* m, int count) {
        const auto* u = reinterpret_cast<const uint32_t*>(m);
        for (int i = 0; i < count; ++i) {
            if (!IsFiniteFloatBits(u[i])) return false;
        }
        return true;
    }

    inline uint32_t HashFloats(const float* m, int count) {
        const auto* u = reinterpret_cast<const uint32_t*>(m);
        uint32_t h = 2166136261u;
        for (int i = 0; i < count; ++i) {
            uint32_t v = (u[i] == 0x80000000u) ? 0u : u[i];
            h = (h ^ v) * 16777619u;
        }
        return h;
    }

    inline Quat QuatNormalize(const Quat& q) {
        float l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
        if (l < 1e-6f) return { 1.0f, 0.0f, 0.0f, 0.0f };
        float inv = 1.0f / l;
        return { q.w * inv, q.x * inv, q.y * inv, q.z * inv };
    }

    // Shepperd's method matching QuatToMat3 sign convention identically
    inline Quat Mat3ToQuat(const float m[9]) {
        const float m00 = m[0], m01 = m[1], m02 = m[2];
        const float m10 = m[3], m11 = m[4], m12 = m[5];
        const float m20 = m[6], m21 = m[7], m22 = m[8];
        const float trace = m00 + m11 + m22;
        Quat q{};
        if (trace > 0.0f) {
            float s = std::sqrt(trace + 1.0f) * 2.0f;
            float invS = 1.0f / s;
            q.w = 0.25f * s;
            q.x = (m21 - m12) * invS;
            q.y = (m02 - m20) * invS;
            q.z = (m10 - m01) * invS;
        } else if (m00 > m11 && m00 > m22) {
            float s = std::sqrt(std::max(1e-8f, 1.0f + m00 - m11 - m22)) * 2.0f;
            float invS = 1.0f / s;
            q.w = (m21 - m12) * invS;
            q.x = 0.25f * s;
            q.y = (m01 + m10) * invS;
            q.z = (m02 + m20) * invS;
        } else if (m11 > m22) {
            float s = std::sqrt(std::max(1e-8f, 1.0f + m11 - m00 - m22)) * 2.0f;
            float invS = 1.0f / s;
            q.w = (m02 - m20) * invS;
            q.x = (m01 + m10) * invS;
            q.y = 0.25f * s;
            q.z = (m12 + m21) * invS;
        } else {
            float s = std::sqrt(std::max(1e-8f, 1.0f + m22 - m00 - m11)) * 2.0f;
            float invS = 1.0f / s;
            q.w = (m10 - m01) * invS;
            q.x = (m02 + m20) * invS;
            q.y = (m12 + m21) * invS;
            q.z = 0.25f * s;
        }
        return QuatNormalize(q);
    }

    inline Quat QuatNlerpAligned(const Quat& a, const Quat& b, float t) {
        Quat r{
            a.w + (b.w - a.w) * t,
            a.x + (b.x - a.x) * t,
            a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t
        };
        float inv = 1.0f / std::sqrt(std::max(1e-12f, r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z));
        return { r.w * inv, r.x * inv, r.y * inv, r.z * inv };
    }

    inline bool DecomposeLinear3x3(const float m[9], Quat& qOut, Vec3& scaleOut, bool& isOrtho, float& detOut) {
        Vec3 r0{ m[0], m[1], m[2] };
        Vec3 r1{ m[3], m[4], m[5] };
        Vec3 r2{ m[6], m[7], m[8] };
        float sx = VecLen(r0);
        float sy = VecLen(r1);
        float sz = VecLen(r2);
        if (sx < 1e-5f || sy < 1e-5f || sz < 1e-5f) {
            isOrtho = false;
            detOut = 0.0f;
            return false;
        }
        r0 = VecScale(r0, 1.0f / sx);
        r1 = VecScale(r1, 1.0f / sy);
        r2 = VecScale(r2, 1.0f / sz);

        float det = VecDot(r0, VecCross(r1, r2));
        detOut = det;
        if (std::fabs(det) < 1e-4f) {
            isOrtho = false;
            return false;
        }
        if (det < 0.0f) {
            sz = -sz;
            r2 = { -r2.x, -r2.y, -r2.z };
            det = -det;
        }
        isOrtho = (det > 0.90f) &&
                  (std::fabs(VecDot(r0, r1)) < 0.06f) &&
                  (std::fabs(VecDot(r0, r2)) < 0.06f) &&
                  (std::fabs(VecDot(r1, r2)) < 0.06f);
        scaleOut = { sx, sy, sz };
        if (isOrtho) {
            float rot[9] = { r0.x, r0.y, r0.z, r1.x, r1.y, r1.z, r2.x, r2.y, r2.z };
            qOut = Mat3ToQuat(rot);
        }
        return true;
    }

    // --- L1-Resident Worm Visual Position Cache (pre-skinning, updates XBone+0x70 + attachments + nametag) ---
    struct WormPosSlot {
        void*    wormGfx;
        uint32_t epoch;
        uint32_t lastTick;
        Vec3     prevPos;
        Vec3     currPos;
        bool     valid;
    };

    constexpr size_t kMaxWormSlots = 64;
    WormPosSlot g_wormSlots[kMaxWormSlots]{};

    // --- Text3DEntity & HealthText3DEntity World-Pos Interpolation + Post-Camera Reprojection ---
    // Jetpack fuel indicator (Text3DEntity, 0x5FB4F0) and worm health/name overlays (HealthText3DEntity, 0x5EC860)
    // project their 3D world position ([entity+0x38]) through GetRenderXCam() during XEntityManager::Update (0x4D91DD),
    // which runs BEFORE ApplyRenderCamera (0x4D9223) writes the 177 FPS camera pose.
    // Tracking their 50 Hz world pos and re-running their pure projection update right after WriteXCamPose
    // makes Jetpack fuel, grenade/mine timers, and floating 3D numbers 100% locked to the 177 FPS camera and worm.
    struct Text3DSlot {
        void*    entity;
        uint32_t epoch;
        uint32_t lastFrameId;
        uint32_t seenFrameId;
        uint32_t lastTick;
        double   stepQpcD;
        uint8_t  cooldown;
        bool     tickAligned;
        bool     isHealth;
        bool     valid;
        Vec3     prevPos;
        Vec3     currPos;
    };

    constexpr size_t kMaxText3DSlots = 128;
    Text3DSlot g_text3dSlots[kMaxText3DSlots]{};

    Text3DSlot* LookupText3DSlot(void* entity, uint32_t frameId) {
        Text3DSlot* freeSlot = nullptr;
        for (size_t i = 0; i < kMaxText3DSlots; ++i) {
            Text3DSlot& s = g_text3dSlots[i];
            if (s.epoch == g_cacheEpoch && s.entity == entity) {
                return &s;
            }
            if (!freeSlot && (s.epoch != g_cacheEpoch || s.entity == nullptr || (frameId - s.lastFrameId > 60u))) {
                freeSlot = &s;
            }
        }
        if (freeSlot) {
            freeSlot->entity      = entity;
            freeSlot->epoch       = g_cacheEpoch;
            freeSlot->lastFrameId = 0;
            freeSlot->seenFrameId = 0;
            freeSlot->lastTick    = 0;
            freeSlot->stepQpcD    = 0.0;
            freeSlot->cooldown    = 0;
            freeSlot->tickAligned = false;
            freeSlot->isHealth    = false;
            freeSlot->valid       = false;
            return freeSlot;
        }
        return nullptr;
    }

    Text3DSlot* TrackText3DEntity(void* self, bool isHealth, Vec3& outInterpPos, bool& outDidInterp) {
        outDidInterp = false;
        if (!g_enabled || !self || g_qpcFreq.QuadPart <= 0) return nullptr;
        const auto* posPtr = reinterpret_cast<const Vec3*>(reinterpret_cast<const BYTE*>(self) + 0x38);
        Vec3 livePos = *posPtr;
        outInterpPos = livePos;
        const float arr[3] = { livePos.x, livePos.y, livePos.z };
        if (!IsFiniteN(arr, 3)) return nullptr;

        const uint32_t frameId = g_renderFrameId;
        const uint32_t tick    = g_logicTickId;
        Text3DSlot* s = LookupText3DSlot(self, frameId);
        if (!s) return nullptr;

        s->isHealth    = isHealth;
        s->seenFrameId = frameId;

        LARGE_INTEGER nowQpc{};
        QueryPerformanceCounter(&nowQpc);
        const double nowD     = static_cast<double>(nowQpc.QuadPart);
        const double qpcFreqD = static_cast<double>(g_qpcFreq.QuadPart);
        const double ivSec    = std::clamp(g_tickIntervalSec, 0.015, 0.030);
        const double ivTicks  = ivSec * qpcFreqD;

        if (s->lastFrameId != frameId) {
            if (s->lastFrameId == 0u || (frameId - s->lastFrameId) > 30u) {
                s->prevPos     = livePos;
                s->currPos     = livePos;
                s->stepQpcD    = nowD;
                s->lastFrameId = frameId;
                s->lastTick    = tick;
                s->cooldown    = 0;
                s->tickAligned = false;
                s->valid       = false;
                return s;
            }
            const bool newTick = (s->lastTick != tick);
            s->lastFrameId = frameId;
            if (newTick) {
                s->lastTick = tick;
                if (s->cooldown > 0) --s->cooldown;
            }

            float d2 = VecLenSq(VecSub(livePos, s->currPos));
            if (d2 > 1e-8f) {
                double dtSinceStepSec = (nowD - s->stepQpcD) / qpcFreqD;
                if (dtSinceStepSec < 0.013) {
                    // Already updating at display FPS (e.g. worm nametag updated by Hook_WormSetVisualPos):
                    // enter cooldown so occasional 10..12ms frame hitches never falsely trigger 50 Hz lerp.
                    s->cooldown    = 32;
                    s->prevPos     = livePos;
                    s->currPos     = livePos;
                    s->stepQpcD    = nowD;
                    s->tickAligned = false;
                    s->valid       = false;
                    return s;
                }
                if (s->cooldown > 0) {
                    s->prevPos  = livePos;
                    s->currPos  = livePos;
                    s->stepQpcD = nowD;
                    s->valid    = false;
                    return s;
                }

                // When the 50 Hz update happens right on g_logicTickId (like Jetpack fuel & worm-attached texts),
                // lock directly to g_frameAlpha so it stays in 100% phase lockstep with the worm and camera!
                s->tickAligned = (newTick && g_frameAlpha < 0.35f);

                double predicted = s->stepQpcD + ivTicks;
                if (predicted > nowD) {
                    s->stepQpcD = nowD;
                } else if ((nowD - predicted) <= 0.012 * qpcFreqD) {
                    s->stepQpcD = predicted + (nowD - predicted) * 0.05;
                } else {
                    s->stepQpcD = nowD;
                }

                s->prevPos = s->currPos;
                s->currPos = livePos;
                s->valid   = (d2 <= (250.0f * 250.0f));
            } else if (s->valid) {
                // Entity stopped moving: clear interpolation state immediately on a new tick (or >1.35 intervals)
                // so cycling g_frameAlpha never replays the final motion segment back and forth.
                double sinceStepSec = (nowD - s->stepQpcD) / qpcFreqD;
                if ((s->tickAligned && newTick) || (sinceStepSec > ivSec * 1.35)) {
                    s->prevPos     = livePos;
                    s->currPos     = livePos;
                    s->tickAligned = false;
                    s->valid       = false;
                }
            }
        }

        if (s->valid && s->cooldown == 0) {
            float a = s->tickAligned
                ? g_frameAlpha
                : static_cast<float>(std::clamp(((nowD - s->stepQpcD) / qpcFreqD) / ivSec, 0.0, 1.0));
            if (a < 0.999f) {
                outInterpPos = VecLerp(s->prevPos, s->currPos, a);
                outDidInterp = true;
            }
        }
        return s;
    }

    void ReprojectText3DEntities() {
        if (!g_enabled || !g_sceneInterpActive || g_inText3DReproject || g_qpcFreq.QuadPart <= 0) return;
        const uint32_t frameId = g_renderFrameId;

        LARGE_INTEGER nowQpc{};
        QueryPerformanceCounter(&nowQpc);
        const double nowD     = static_cast<double>(nowQpc.QuadPart);
        const double qpcFreqD = static_cast<double>(g_qpcFreq.QuadPart);
        const double ivSec    = std::clamp(g_tickIntervalSec, 0.015, 0.030);

        g_inText3DReproject = true;
        for (size_t i = 0; i < kMaxText3DSlots; ++i) {
            Text3DSlot& s = g_text3dSlots[i];
            if (s.epoch != g_cacheEpoch || s.entity == nullptr || s.seenFrameId != frameId) {
                continue;
            }
            s.seenFrameId = 0;

            FnText3DUpdate fn = s.isHealth ? orig_HealthText3DUpdate : orig_Text3DUpdate;
            if (!fn) continue;

            auto* posPtr = reinterpret_cast<Vec3*>(reinterpret_cast<BYTE*>(s.entity) + 0x38);
            const Vec3 savedPos = *posPtr;
            bool didInterp = false;
            if (s.valid && s.cooldown == 0) {
                float a = s.tickAligned
                    ? g_frameAlpha
                    : static_cast<float>(std::clamp(((nowD - s.stepQpcD) / qpcFreqD) / ivSec, 0.0, 1.0));
                if (a < 0.999f) {
                    *posPtr   = VecLerp(s.prevPos, s.currPos, a);
                    didInterp = true;
                }
            }
            fn(s.entity, nullptr);
            if (didInterp) {
                *posPtr = savedPos;
            }
        }
        g_inText3DReproject = false;
    }

    // --- Universal 3D Floating Marker Interpolation (grenade/mine timers, crate markers) ---
    // Smooths all 50 Hz markers in MarkerSys (0x95590C..0x955910, stride 0x50) in lockstep with g_frameAlpha,
    // automatically skipping markers already updated mid-tick at display FPS (like worm nametags from Hook_WormSetVisualPos).
    struct MarkerSlot {
        uint32_t epoch;
        uint32_t lastTick;
        uint8_t  cooldown;
        bool     valid;
        bool     applied;
        BYTE     saved49;
        BYTE     saved4A;
        Vec3     prevPos;
        Vec3     currPos;
        Vec3     savedPos;
    };

    constexpr size_t kMaxMarkerSlots = 256;
    MarkerSlot g_markerSlots[kMaxMarkerSlots]{};
    bool       g_anyMarkerApplied = false;

    void RestoreMarkersNow() {
        if (!g_anyMarkerApplied) return;
        g_anyMarkerApplied = false;
        if (*reinterpret_cast<const uint32_t*>(MemUtil::VaToPtr(VA_MARKER_SYS_ACTIVE)) == 0u) return;
        BYTE* mBegin = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_MARKER_ARRAY_BEGIN));
        BYTE* mEnd   = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_MARKER_ARRAY_END));
        if (!mBegin || !mEnd || mEnd <= mBegin) return;
        size_t count = static_cast<size_t>(mEnd - mBegin) / 0x50u;
        if (count > kMaxMarkerSlots) count = kMaxMarkerSlots;
        for (size_t i = 0; i < count; ++i) {
            MarkerSlot& s = g_markerSlots[i];
            if (!s.applied) continue;
            s.applied = false;
            BYTE* entry = mBegin + i * 0x50u;
            *reinterpret_cast<Vec3*>(entry) = s.savedPos;
            entry[0x49] = s.saved49;
            entry[0x4A] = s.saved4A;
        }
    }

    void ApplyMarkerInterpolation() {
        if (!g_enabled || !g_sceneInterpActive) return;
        if (*reinterpret_cast<const uint32_t*>(MemUtil::VaToPtr(VA_MARKER_SYS_ACTIVE)) == 0u) return;
        BYTE* mBegin = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_MARKER_ARRAY_BEGIN));
        BYTE* mEnd   = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_MARKER_ARRAY_END));
        if (!mBegin || !mEnd || mEnd <= mBegin) return;
        size_t count = static_cast<size_t>(mEnd - mBegin) / 0x50u;
        if (count > kMaxMarkerSlots) count = kMaxMarkerSlots;

        const uint32_t tick  = g_logicTickId;
        const float    alpha = g_frameAlpha;

        for (size_t i = 0; i < count; ++i) {
            BYTE* entry = mBegin + i * 0x50u;
            MarkerSlot& s = g_markerSlots[i];

            if (*reinterpret_cast<void* const*>(entry + 0x14) == nullptr) {
                s.valid   = false;
                s.applied = false;
                continue;
            }

            Vec3 livePos = *reinterpret_cast<const Vec3*>(entry);
            const float arr[3] = { livePos.x, livePos.y, livePos.z };
            if (!IsFiniteN(arr, 3)) {
                s.valid = false;
                continue;
            }

            if (s.epoch != g_cacheEpoch || s.lastTick == 0u || (tick - s.lastTick) > 1u) {
                s.epoch    = g_cacheEpoch;
                s.lastTick = tick;
                s.cooldown = 0;
                s.prevPos  = livePos;
                s.currPos  = livePos;
                s.valid    = false;
                continue;
            }

            if (s.lastTick == tick) {
                // Mid-tick mutation -> already updated at display FPS (e.g. worm nametag via Hook_WormSetVisualPos)
                if (!VecNearlyEq(livePos, s.currPos, 1e-4f)) {
                    s.cooldown = 32;
                    s.prevPos  = livePos;
                    s.currPos  = livePos;
                    s.valid    = false;
                }
            } else {
                // New 50 Hz tick (s.lastTick + 1 == tick)
                s.lastTick = tick;
                if (s.cooldown > 0) {
                    --s.cooldown;
                    s.prevPos = livePos;
                    s.currPos = livePos;
                    s.valid   = false;
                } else {
                    s.prevPos = s.currPos;
                    s.currPos = livePos;
                    float d2 = VecLenSq(VecSub(s.currPos, s.prevPos));
                    s.valid = (d2 > 1e-8f && d2 <= (250.0f * 250.0f));
                }
            }

            if (s.valid && alpha < 0.999f) {
                s.savedPos = livePos;
                s.saved49  = entry[0x49];
                s.saved4A  = entry[0x4A];
                s.applied  = true;
                g_anyMarkerApplied = true;
                *reinterpret_cast<Vec3*>(entry) = VecLerp(s.prevPos, s.currPos, alpha);
                entry[0x49] = 1u;
                entry[0x4A] = 1u;
            }
        }
    }

    WormPosSlot* LookupWormSlot(void* wormGfx, uint32_t tick) {
        WormPosSlot* freeSlot = nullptr;
        for (size_t i = 0; i < kMaxWormSlots; ++i) {
            WormPosSlot& s = g_wormSlots[i];
            if (s.epoch == g_cacheEpoch && s.wormGfx == wormGfx) {
                return &s;
            }
            if (!freeSlot && (s.epoch != g_cacheEpoch || s.wormGfx == nullptr || (tick - s.lastTick > 4u))) {
                freeSlot = &s;
            }
        }
        if (freeSlot) {
            freeSlot->wormGfx  = wormGfx;
            freeSlot->epoch    = g_cacheEpoch;
            freeSlot->lastTick = 0;
            freeSlot->valid    = false;
            return freeSlot;
        }
        return nullptr;
    }

    // --- L1-Resident Self-Synchronizing Payload Position Cache ---
    // XEntityManager quantizes renderTimeMs to 20ms multiples independently of ZCamUpdate (shifted ~5ms on ~32% of ticks),
    // while Donkey/Flying payloads update on the logic tick. Detecting the exact frame each projectile's vanilla 50 Hz
    // position changes and tracking it with a phase-locked 20ms QPC clock keeps ALL 10 payload classes 100% smooth
    // with zero backward snaps or skipped ticks at any display FPS.
    struct PayloadPosSlot {
        void*    payloadGfx;
        uint32_t logicHandle;
        uint32_t epoch;
        uint32_t lastFrameId;
        double   stepQpcD;
        Vec3     prevPos;
        Vec3     currPos;
        Vec3     prevOff;
        Vec3     currOff;
        Vec3     lastOutPos;
        bool     valid;
    };

    constexpr size_t kMaxPayloadSlots = 128;
    PayloadPosSlot g_payloadSlots[kMaxPayloadSlots]{};

    PayloadPosSlot* LookupPayloadSlot(void* payloadGfx, uint32_t handle, uint32_t frameId) {
        PayloadPosSlot* freeSlot = nullptr;
        for (size_t i = 0; i < kMaxPayloadSlots; ++i) {
            PayloadPosSlot& s = g_payloadSlots[i];
            if (s.epoch == g_cacheEpoch && s.payloadGfx == payloadGfx && s.logicHandle == handle) {
                return &s;
            }
            if (!freeSlot && (s.epoch != g_cacheEpoch || s.payloadGfx == nullptr || (frameId - s.lastFrameId > 60u))) {
                freeSlot = &s;
            }
        }
        if (freeSlot) {
            freeSlot->payloadGfx  = payloadGfx;
            freeSlot->logicHandle = handle;
            freeSlot->epoch       = g_cacheEpoch;
            freeSlot->lastFrameId = 0;
            freeSlot->stepQpcD    = 0.0;
            freeSlot->valid       = false;
            return freeSlot;
        }
        return nullptr;
    }

    // --- L2-Cache-Resident Hot/Cold Scene Transform Cache (Independent Translation & Rotation Tracking) ---
    // Keeps .bss zero-initialized so dinput8.dll remains compact on disk.
    struct HotSlot {
        void*    key;
        uint32_t epoch;
        uint32_t lastTHash;
        uint32_t lastRHash;
        uint32_t lastTick;
        int16_t  dynIdx;
        uint8_t  tCooldown;
        uint8_t  rCooldown;
        uint8_t  inUse;
        uint8_t  pad[3];
    };

    struct DynEntry {
        void*    ownerKey;
        uint32_t epoch;
        uint32_t lastTick;
        uint32_t cachedTFrameId;
        uint32_t cachedRFrameId;
        bool     validT;
        bool     validR;
        bool     useQuat;
        bool     hasDecompCurr;
        bool     orthoCurr;
        float    detCurr;
        Quat     qPrev;
        Quat     qCurr;
        Vec3     sPrev;
        Vec3     sCurr;
        Vec3     tPrev;
        Vec3     tCurr;
        Vec3     cachedT;
        float    rPrev[9];
        float    rCurr[9];
        float    cachedR[9];
    };

    template <size_t HotSize, size_t DynSize>
    struct SplitTransformCache {
        static constexpr size_t kHotMask  = HotSize - 1;
        static constexpr size_t kMaxProbe = 16;

        HotSlot  hot[HotSize]{};
        DynEntry dyn[DynSize]{};
        size_t   dynCursor;

        void ResetEpoch() {
            dynCursor = 0;
        }

        HotSlot* LookupHot(void* key, uint32_t tick32) {
            uintptr_t h = (reinterpret_cast<uintptr_t>(key) >> 3) * 2654435761u;
            size_t idx = static_cast<size_t>(h) & kHotMask;
            HotSlot* freeSlot = nullptr;

            for (size_t step = 0; step < kMaxProbe; ++step) {
                HotSlot& s = hot[(idx + step) & kHotMask];
                if (s.epoch == g_cacheEpoch && s.key == key) {
                    return &s;
                }
                if (!freeSlot) {
                    bool stale = (s.epoch != g_cacheEpoch) ||
                                 (s.key == nullptr) ||
                                 (!s.inUse && (tick32 - s.lastTick > 4u));
                    if (stale) {
                        freeSlot = &s;
                    }
                }
                if (s.epoch != g_cacheEpoch) break;
            }

            if (freeSlot) {
                freeSlot->key       = key;
                freeSlot->epoch     = g_cacheEpoch;
                freeSlot->lastTHash = 0;
                freeSlot->lastRHash = 0;
                freeSlot->lastTick  = 0;
                freeSlot->dynIdx    = -1;
                freeSlot->tCooldown = 0;
                freeSlot->rCooldown = 0;
                freeSlot->inUse     = 0;
                return freeSlot;
            }
            return nullptr;
        }

        int16_t AllocDyn(void* key, uint32_t tick32) {
            if (dynCursor < DynSize) {
                size_t idx = dynCursor++;
                DynEntry& d = dyn[idx];
                d.ownerKey       = key;
                d.epoch          = g_cacheEpoch;
                d.lastTick       = tick32;
                d.cachedTFrameId = 0;
                d.cachedRFrameId = 0;
                d.validT         = false;
                d.validR         = false;
                d.hasDecompCurr  = false;
                return static_cast<int16_t>(idx);
            }
            for (size_t tries = 0; tries < 32; ++tries) {
                size_t idx = (dynCursor++) % DynSize;
                if (dyn[idx].epoch != g_cacheEpoch || (tick32 - dyn[idx].lastTick > 4u)) {
                    DynEntry& d = dyn[idx];
                    d.ownerKey       = key;
                    d.epoch          = g_cacheEpoch;
                    d.lastTick       = tick32;
                    d.cachedTFrameId = 0;
                    d.cachedRFrameId = 0;
                    d.validT         = false;
                    d.validR         = false;
                    d.hasDecompCurr  = false;
                    return static_cast<int16_t>(idx);
                }
            }
            return -1;
        }

        static void InitDynFromLive(DynEntry& d, const Mat43& live, uint32_t tick) {
            d.tCurr = { live.m[9], live.m[10], live.m[11] };
            d.tPrev = d.tCurr;
            std::memcpy(d.rCurr, live.m, sizeof(d.rCurr));
            std::memcpy(d.rPrev, live.m, sizeof(d.rPrev));
            d.lastTick       = tick;
            d.validT         = false;
            d.validR         = false;
            d.hasDecompCurr  = false;
            d.cachedTFrameId = g_renderFrameId;
            d.cachedRFrameId = g_renderFrameId;
        }

        static void DecomposeCurrR(DynEntry& d) {
            if (!IsFiniteN(d.rCurr, 9)) {
                d.hasDecompCurr = false;
                return;
            }
            d.hasDecompCurr = DecomposeLinear3x3(d.rCurr, d.qCurr, d.sCurr, d.orthoCurr, d.detCurr);
        }

        static void PrepareTTransition(DynEntry& d) {
            d.validT = false;
            const float tp[3] = { d.tPrev.x, d.tPrev.y, d.tPrev.z };
            const float tc[3] = { d.tCurr.x, d.tCurr.y, d.tCurr.z };
            if (!IsFiniteN(tp, 3) || !IsFiniteN(tc, 3)) return;
            float dx = d.tCurr.x - d.tPrev.x;
            float dy = d.tCurr.y - d.tPrev.y;
            float dz = d.tCurr.z - d.tPrev.z;
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > 1e-8f && d2 <= (150.0f * 150.0f)) {
                d.validT = true;
            }
        }

        static void PrepareRTransition(DynEntry& d) {
            d.validR  = false;
            d.useQuat = false;

            if (!IsFiniteN(d.rPrev, 9) || !IsFiniteN(d.rCurr, 9)) {
                d.hasDecompCurr = false;
                return;
            }

            bool  hasPrev   = d.hasDecompCurr;
            bool  orthoPrev = d.orthoCurr;
            float detPrev   = d.detCurr;
            Quat  qPrev     = d.qCurr;
            Vec3  sPrev     = d.sCurr;

            if (!hasPrev) {
                hasPrev = DecomposeLinear3x3(d.rPrev, qPrev, sPrev, orthoPrev, detPrev);
            }
            DecomposeCurrR(d);
            if (!hasPrev || !d.hasDecompCurr) return;

            if (detPrev * d.detCurr <= 0.0f) return;
            float sa0 = std::fabs(sPrev.x), sb0 = std::fabs(d.sCurr.x);
            float sa1 = std::fabs(sPrev.y), sb1 = std::fabs(d.sCurr.y);
            float sa2 = std::fabs(sPrev.z), sb2 = std::fabs(d.sCurr.z);
            if (sa0 > sb0 * 2.5f || sb0 > sa0 * 2.5f ||
                sa1 > sb1 * 2.5f || sb1 > sa1 * 2.5f ||
                sa2 > sb2 * 2.5f || sb2 > sa2 * 2.5f)
            {
                return;
            }

            d.validR = true;
            if (orthoPrev && d.orthoCurr) {
                d.useQuat = true;
                d.sPrev   = sPrev;
                float dot = qPrev.w * d.qCurr.w + qPrev.x * d.qCurr.x +
                            qPrev.y * d.qCurr.y + qPrev.z * d.qCurr.z;
                if (dot < 0.0f) {
                    d.qPrev = { -qPrev.w, -qPrev.x, -qPrev.y, -qPrev.z };
                } else {
                    d.qPrev = qPrev;
                }
            }
        }

        static void EvalInterpR(const DynEntry& d, float alpha, float out[9]) {
            if (d.useQuat) {
                Quat q = QuatNlerpAligned(d.qPrev, d.qCurr, alpha);
                const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
                const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
                const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
                const float sx = d.sPrev.x + (d.sCurr.x - d.sPrev.x) * alpha;
                const float sy = d.sPrev.y + (d.sCurr.y - d.sPrev.y) * alpha;
                const float sz = d.sPrev.z + (d.sCurr.z - d.sPrev.z) * alpha;
                out[0] = (1.0f - 2.0f * (yy + zz)) * sx;
                out[1] = (2.0f * (xy - wz))        * sx;
                out[2] = (2.0f * (xz + wy))        * sx;
                out[3] = (2.0f * (xy + wz))        * sy;
                out[4] = (1.0f - 2.0f * (xx + zz)) * sy;
                out[5] = (2.0f * (yz - wx))        * sy;
                out[6] = (2.0f * (xz - wy))        * sz;
                out[7] = (2.0f * (yz + wx))        * sz;
                out[8] = (1.0f - 2.0f * (xx + yy)) * sz;
            } else {
                for (int i = 0; i < 9; ++i) {
                    out[i] = d.rPrev[i] + (d.rCurr[i] - d.rPrev[i]) * alpha;
                }
            }
        }

        static bool ComposeOutput(DynEntry& d, const Mat43& live, Mat43& out) {
            if ((!d.validT && !d.validR) || g_frameAlpha >= 0.999f) return false;

            if (d.validR) {
                if (d.cachedRFrameId != g_renderFrameId) {
                    EvalInterpR(d, g_frameAlpha, d.cachedR);
                    d.cachedRFrameId = g_renderFrameId;
                }
                std::memcpy(out.m, d.cachedR, sizeof(d.cachedR));
            } else {
                std::memcpy(out.m, live.m, 9 * sizeof(float));
            }

            if (d.validT) {
                if (d.cachedTFrameId != g_renderFrameId) {
                    d.cachedT = VecLerp(d.tPrev, d.tCurr, g_frameAlpha);
                    d.cachedTFrameId = g_renderFrameId;
                }
                out.m[9]  = d.cachedT.x;
                out.m[10] = d.cachedT.y;
                out.m[11] = d.cachedT.z;
            } else {
                out.m[9]  = live.m[9];
                out.m[10] = live.m[10];
                out.m[11] = live.m[11];
            }
            return true;
        }

        bool Query(void* key, const Mat43& live, Mat43& outInterp, HotSlot** outSlot) {
            const uint32_t tHash = HashFloats(live.m + 9, 3);
            const uint32_t rHash = HashFloats(live.m, 9);
            const uint32_t tick  = g_logicTickId;

            HotSlot* s = LookupHot(key, tick);
            if (!s || s->inUse) return false;

            // 1. Static fast path (unchanged T and R, no dynamic slot)
            if (s->dynIdx < 0 && s->lastTick != 0 && s->lastTHash == tHash && s->lastRHash == rHash) {
                uint32_t dt = tick - s->lastTick;
                if (dt <= 1u) {
                    if (dt == 1u) {
                        if (s->tCooldown > 0) --s->tCooldown;
                        if (s->rCooldown > 0) --s->rCooldown;
                    }
                    s->lastTick = tick;
                    return false;
                }
            }

            // 2. First time seen or reappeared after culling/reuse gap (>1 tick)
            if (s->lastTick == 0 || (tick - s->lastTick) > 1u) {
                s->lastTHash = tHash;
                s->lastRHash = rHash;
                s->lastTick  = tick;
                s->tCooldown = 0;
                s->rCooldown = 0;
                if (s->dynIdx >= 0) {
                    DynEntry& d = dyn[s->dynIdx];
                    if (d.epoch == g_cacheEpoch && d.ownerKey == key) {
                        InitDynFromLive(d, live, tick);
                    } else {
                        s->dynIdx = -1;
                    }
                }
                return false;
            }

            // 3. Same 50 Hz tick: independently detect mid-tick 177 FPS updates to T vs R
            if (s->lastTick == tick) {
                const bool tMut = (s->lastTHash != tHash);
                const bool rMut = (s->lastRHash != rHash);
                if (tMut) {
                    s->lastTHash = tHash;
                    s->tCooldown = 32;
                }
                if (rMut) {
                    s->lastRHash = rHash;
                    s->rCooldown = 32;
                }
                if (s->dynIdx < 0) return false;

                DynEntry& d = dyn[s->dynIdx];
                if (d.epoch != g_cacheEpoch || d.ownerKey != key) {
                    s->dynIdx = -1;
                    return false;
                }
                d.lastTick = tick;

                if (tMut) {
                    d.tCurr          = { live.m[9], live.m[10], live.m[11] };
                    d.tPrev          = d.tCurr;
                    d.validT         = false;
                    d.cachedTFrameId = g_renderFrameId;
                }
                if (rMut) {
                    std::memcpy(d.rCurr, live.m, sizeof(d.rCurr));
                    std::memcpy(d.rPrev, live.m, sizeof(d.rPrev));
                    d.validR         = false;
                    d.hasDecompCurr  = false;
                    d.cachedRFrameId = g_renderFrameId;
                }

                if (s->tCooldown > 0) d.validT = false;
                if (s->rCooldown > 0) d.validR = false;

                if (ComposeOutput(d, live, outInterp)) {
                    *outSlot = s;
                    return true;
                }
                return false;
            }

            // 4. New 50 Hz tick (s->lastTick + 1 == tick)
            s->lastTick = tick;
            const bool tChanged = (s->lastTHash != tHash);
            const bool rChanged = (s->lastRHash != rHash);
            s->lastTHash = tHash;
            s->lastRHash = rHash;

            if (s->tCooldown > 0) --s->tCooldown;
            if (s->rCooldown > 0) --s->rCooldown;

            const bool wantT = tChanged && (s->tCooldown == 0);
            const bool wantR = rChanged && (s->rCooldown == 0);

            if (!wantT && !wantR) {
                if (s->dynIdx >= 0) {
                    DynEntry& d = dyn[s->dynIdx];
                    if (d.epoch == g_cacheEpoch && d.ownerKey == key) {
                        if (tChanged) {
                            d.tCurr = { live.m[9], live.m[10], live.m[11] };
                        }
                        d.tPrev = d.tCurr;
                        if (rChanged) {
                            std::memcpy(d.rCurr, live.m, sizeof(d.rCurr));
                            d.hasDecompCurr = false;
                        }
                        std::memcpy(d.rPrev, d.rCurr, sizeof(d.rPrev));
                        d.lastTick       = tick;
                        d.validT         = false;
                        d.validR         = false;
                        d.cachedTFrameId = g_renderFrameId;
                        d.cachedRFrameId = g_renderFrameId;
                    } else {
                        s->dynIdx = -1;
                    }
                }
                return false;
            }

            // Promote to dynamic pool on first real 50 Hz motion
            if (s->dynIdx < 0 || dyn[s->dynIdx].epoch != g_cacheEpoch || dyn[s->dynIdx].ownerKey != key) {
                int16_t idx = AllocDyn(key, tick);
                if (idx < 0) {
                    s->dynIdx = -1;
                    return false;
                }
                s->dynIdx = idx;
                DynEntry& d = dyn[idx];
                InitDynFromLive(d, live, tick);
                if (wantR) DecomposeCurrR(d);
                return false;
            }

            DynEntry& d = dyn[s->dynIdx];
            d.lastTick = tick;

            // Update translation state independently
            if (wantT) {
                d.tPrev = d.tCurr;
                d.tCurr = { live.m[9], live.m[10], live.m[11] };
                PrepareTTransition(d);
                d.cachedTFrameId = 0;
            } else {
                if (tChanged) {
                    d.tCurr = { live.m[9], live.m[10], live.m[11] };
                }
                d.tPrev          = d.tCurr;
                d.validT         = false;
                d.cachedTFrameId = g_renderFrameId;
            }

            // Update rotation/scale state independently
            if (wantR) {
                std::memcpy(d.rPrev, d.rCurr, sizeof(d.rPrev));
                std::memcpy(d.rCurr, live.m, sizeof(d.rCurr));
                PrepareRTransition(d);
                d.cachedRFrameId = 0;
            } else {
                if (rChanged) {
                    std::memcpy(d.rCurr, live.m, sizeof(d.rCurr));
                    d.hasDecompCurr = false;
                }
                std::memcpy(d.rPrev, d.rCurr, sizeof(d.rPrev));
                d.validR         = false;
                d.cachedRFrameId = g_renderFrameId;
            }

            if (ComposeOutput(d, live, outInterp)) {
                *outSlot = s;
                return true;
            }
            return false;
        }
    };

    SplitTransformCache<8192, 2048> g_nodeCache{};

    inline void ClearNodeCaches() {
        RestoreMarkersNow();
        ++g_cacheEpoch;
        if (g_cacheEpoch == 0) {
            std::memset(&g_nodeCache, 0, sizeof(g_nodeCache));
            std::memset(g_wormSlots, 0, sizeof(g_wormSlots));
            std::memset(g_text3dSlots, 0, sizeof(g_text3dSlots));
            std::memset(g_payloadSlots, 0, sizeof(g_payloadSlots));
            std::memset(g_markerSlots, 0, sizeof(g_markerSlots));
            g_cacheEpoch = 1;
        }
        g_nodeCache.ResetEpoch();
    }

    // Computes a single unified alpha for the entire render frame so worms, camera, and scene objects stay in exact lockstep.
    // Keeps scene/payload/worm interpolation active even during XSceneCamera flybys (e.g. helicopter airstrike) while leaving
    // XSceneCamera itself completely untouched.
    inline void EnsureFrameAlpha() {
        if (g_frameAlphaReady) return;
        g_frameAlphaReady = true;

        ++g_renderFrameId;
        if (g_renderFrameId == 0) g_renderFrameId = 1;

        if (!g_enabled || (!g_hasPose && !g_inSceneCam) || g_qpcFreq.QuadPart <= 0) {
            g_frameAlpha        = 1.0f;
            g_sceneInterpActive = false;
            return;
        }

        BYTE* camMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_CAM_MANAGER));
        if (!camMgr) {
            g_frameAlpha        = 1.0f;
            g_sceneInterpActive = false;
            return;
        }

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const double originD = (g_tickPhaseQpcD > 0.0)
            ? g_tickPhaseQpcD
            : static_cast<double>(g_lastTickQpc.QuadPart);
        double elapsedSec = (static_cast<double>(now.QuadPart) - originD) /
                            static_cast<double>(g_qpcFreq.QuadPart);
        double interval = std::clamp(g_tickIntervalSec, 0.010, 0.085);
        g_frameAlpha        = static_cast<float>(std::clamp(elapsedSec / interval, 0.0, 1.0));
        g_sceneInterpActive = g_sceneHooksActive && (elapsedSec >= -0.05) && (elapsedSec <= 0.20);
    }

    // --- Pre-Skinning Worm Visual Position Hook (0x005A00B0) ---
    // WXWormGraphicEntity::UpdateVisualPosition runs every render frame BEFORE XSceneGraph updates XBone+0x70.
    // Interpolating here moves the worm mesh, skeleton, hat, weapon, parachute, jetpack, and nametag at full FPS.
    void __fastcall Hook_WormSetVisualPos(void* self, void* edx, void* logic, uint32_t renderTimeMs) {
        if (!g_enabled || !self || !logic) {
            if (orig_WormSetVisualPos) orig_WormSetVisualPos(self, edx, logic, renderTimeMs);
            return;
        }

        EnsureFrameAlpha();
        if (!g_sceneInterpActive) {
            if (orig_WormSetVisualPos) orig_WormSetVisualPos(self, edx, logic, renderTimeMs);
            return;
        }

        const auto* logicBytes = reinterpret_cast<const BYTE*>(logic);
        Vec3 livePos{
            *reinterpret_cast<const float*>(logicBytes + 0x38),
            *reinterpret_cast<const float*>(logicBytes + 0x3C),
            *reinterpret_cast<const float*>(logicBytes + 0x40)
        };
        const float liveArr[3] = { livePos.x, livePos.y, livePos.z };
        if (!IsFiniteN(liveArr, 3)) {
            if (orig_WormSetVisualPos) orig_WormSetVisualPos(self, edx, logic, renderTimeMs);
            return;
        }

        const uint32_t tick = g_logicTickId;
        WormPosSlot* slot = LookupWormSlot(self, tick);
        if (!slot) {
            if (orig_WormSetVisualPos) orig_WormSetVisualPos(self, edx, logic, renderTimeMs);
            return;
        }

        if (slot->lastTick == 0 || (tick - slot->lastTick) > 1u) {
            slot->prevPos  = livePos;
            slot->currPos  = livePos;
            slot->lastTick = tick;
            slot->valid    = false;
        } else if (slot->lastTick == tick) {
            if (!VecNearlyEq(livePos, slot->currPos, 1e-4f)) {
                // Unexpected mid-tick logic change (e.g. teleport/script): snap cleanly
                slot->prevPos = livePos;
                slot->currPos = livePos;
                slot->valid   = false;
            }
        } else {
            // New 50 Hz tick (slot->lastTick + 1 == tick)
            slot->prevPos  = slot->currPos;
            slot->currPos  = livePos;
            slot->lastTick = tick;
            float d2 = VecLenSq(VecSub(slot->currPos, slot->prevPos));
            slot->valid = (d2 > 1e-8f && d2 <= (150.0f * 150.0f));
        }

        if (!slot->valid || g_frameAlpha >= 0.999f) {
            if (orig_WormSetVisualPos) orig_WormSetVisualPos(self, edx, logic, renderTimeMs);
            return;
        }

        auto* wormBytes = reinterpret_cast<BYTE*>(self);
        void* gfxInst   = *reinterpret_cast<void**>(wormBytes + 0x24);
        if (!gfxInst) {
            if (orig_WormSetVisualPos) orig_WormSetVisualPos(self, edx, logic, renderTimeMs);
            return;
        }

        void** vt = *reinterpret_cast<void***>(gfxInst);
        auto setTrans = vt ? reinterpret_cast<FnGfxSetVec3>(vt[0x50 / 4]) : nullptr;
        if (!setTrans) {
            if (orig_WormSetVisualPos) orig_WormSetVisualPos(self, edx, logic, renderTimeMs);
            return;
        }

        Vec3 pos = VecLerp(slot->prevPos, slot->currPos, g_frameAlpha);
        pos.y += 3.0f; // Exact vanilla offset [0x8C1578]
        setTrans(gfxInst, &pos, 0);

        void* marker = *reinterpret_cast<void**>(wormBytes + 0x48);
        if (marker) {
            pos.y += 7.0f; // Exact vanilla offset [0x8C1530]
            auto fnMarker = reinterpret_cast<FnWormMarkerSetPos>(MemUtil::VaToPtr(VA_WORM_MARKER_SET_POS));
            if (fnMarker) fnMarker(marker, nullptr, &pos);
        }
    }

    // Exact read-only evaluation of PayloadLogicEntity::GetVisualOffset (0x57F640) used by 9/11 payload subclasses.
    // Separating this quantized renderTimeMs barrel/launch offset from GetPos prevents out-of-phase 0.3-unit wobbles
    // from poisoning the 20 ms step clock of discrete payloads (especially Homing Missile during ascent).
    inline Vec3 EvalBasePayloadOffset(void* logic, uint32_t renderTimeMs) {
        if (!logic) return { 0.0f, 0.0f, 0.0f };
        void** vt = *reinterpret_cast<void***>(logic);
        if (!vt || vt[13] != MemUtil::VaToPtr(VA_PAYLOAD_GET_OFF_BASE)) {
            return { 0.0f, 0.0f, 0.0f };
        }
        const auto* lb = reinterpret_cast<const BYTE*>(logic);
        const int32_t durMs = *reinterpret_cast<const int32_t*>(lb + 0xE8);
        float t = 0.0f;
        if (durMs > 0) {
            const uint32_t startMs = *reinterpret_cast<const uint32_t*>(lb + 0xE4);
            const uint32_t diff    = renderTimeMs - startMs;
            t = std::clamp(static_cast<float>(static_cast<double>(diff) / static_cast<double>(durMs)), 0.0f, 1.0f);
        }
        const Vec3 endOff   = *reinterpret_cast<const Vec3*>(lb + 0xEC);
        const Vec3 startOff = *reinterpret_cast<const Vec3*>(lb + 0xF8);
        const Vec3 out{
            endOff.x * t + startOff.x * (1.0f - t),
            endOff.y * t + startOff.y * (1.0f - t),
            endOff.z * t + startOff.z * (1.0f - t)
        };
        const float chk[3] = { out.x, out.y, out.z };
        return IsFiniteN(chk, 3) ? out : Vec3{ 0.0f, 0.0f, 0.0f };
    }

    // --- Pre-Skinning Payload Visual Position Hook (0x0057B3B0) ---
    // Always calls exact vanilla orig_PayloadUpdatePos first (all 11 payload subclasses + barrel/ground offsets),
    // separates out-of-phase GetVisualOffset from GetPos, and smoothly interpolates each projectile's 50 Hz steps
    // with a phase-locked 20ms QPC clock.
    void __fastcall Hook_PayloadUpdatePos(void* self, void* edx, uint32_t renderTimeMs) {
        if (orig_PayloadUpdatePos) {
            orig_PayloadUpdatePos(self, edx, renderTimeMs);
        }
        if (!g_enabled || !self) return;

        EnsureFrameAlpha();
        if (!g_sceneInterpActive || g_qpcFreq.QuadPart <= 0) return;

        auto* selfBytes = reinterpret_cast<BYTE*>(self);
        auto* outPos    = reinterpret_cast<Vec3*>(selfBytes + 0x48);
        Vec3 livePos    = *outPos;
        const float liveArr[3] = { livePos.x, livePos.y, livePos.z };
        if (!IsFiniteN(liveArr, 3)) return;

        uint32_t handle = *reinterpret_cast<uint32_t*>(selfBytes + 0xDC);
        const uint32_t frameId = g_renderFrameId;
        PayloadPosSlot* slot = LookupPayloadSlot(self, handle, frameId);
        if (!slot) return;

        // Guard against duplicate calls within the same render frame (e.g. Init + RenderUpdate)
        if (slot->lastFrameId == frameId) {
            if (slot->valid) *outPos = slot->lastOutPos;
            return;
        }

        void* logic = nullptr;
        if (handle != 0xFFFFFFFFu) {
            auto fnLookup = reinterpret_cast<FnEntityLookup>(MemUtil::VaToPtr(VA_ENTITY_LOOKUP));
            auto fnCast   = reinterpret_cast<FnCastPayloadLogic>(MemUtil::VaToPtr(VA_CAST_PAYLOAD_LOGIC));
            if (fnLookup && fnCast) {
                void* rawEnt = fnLookup(handle);
                if (rawEnt) logic = fnCast(rawEnt);
            }
        }
        const Vec3 vanOff  = EvalBasePayloadOffset(logic, renderTimeMs);
        const Vec3 basePos = VecSub(livePos, vanOff);

        LARGE_INTEGER nowQpc{};
        QueryPerformanceCounter(&nowQpc);
        const double nowD     = static_cast<double>(nowQpc.QuadPart);
        const double qpcFreqD = static_cast<double>(g_qpcFreq.QuadPart);
        const double ivSec    = std::clamp(g_tickIntervalSec, 0.015, 0.030);
        const double ivTicks  = ivSec * qpcFreqD;

        if (slot->lastFrameId == 0) {
            slot->prevPos     = basePos;
            slot->currPos     = basePos;
            slot->prevOff     = vanOff;
            slot->currOff     = vanOff;
            slot->lastOutPos  = livePos;
            slot->stepQpcD    = nowD;
            slot->lastFrameId = frameId;
            slot->valid       = false;
            return;
        }
        slot->lastFrameId = frameId;

        float d2 = VecLenSq(VecSub(basePos, slot->currPos));
        if (d2 > 1e-8f) {
            double dtSinceStepSec = (nowD - slot->stepQpcD) / qpcFreqD;
            if (dtSinceStepSec < 0.008) {
                // Sub-tick or already high-FPS continuous update: snap cleanly without jitter
                slot->prevPos    = basePos;
                slot->currPos    = basePos;
                slot->prevOff    = vanOff;
                slot->currOff    = vanOff;
                slot->lastOutPos = livePos;
                slot->stepQpcD   = nowD;
                slot->valid      = false;
                return;
            }

            // Phase-locked 50 Hz step clock: removes frame-quantization sawtooth across 20ms boundaries
            double predicted = slot->stepQpcD + ivTicks;
            if (predicted > nowD) {
                slot->stepQpcD = nowD;
            } else if ((nowD - predicted) <= 0.012 * qpcFreqD) {
                slot->stepQpcD = predicted + (nowD - predicted) * 0.05;
            } else {
                slot->stepQpcD = nowD;
            }

            slot->prevPos = slot->currPos;
            slot->currPos = basePos;
            slot->prevOff = slot->currOff;
            slot->currOff = vanOff;
            // Allow fast rockets / falling Concrete Donkey (up to 250 units per 20ms tick), reject teleports
            slot->valid = (d2 <= (250.0f * 250.0f));
        }

        if (slot->valid) {
            double elapsedSec = (nowD - slot->stepQpcD) / qpcFreqD;
            float a = static_cast<float>(std::clamp(elapsedSec / ivSec, 0.0, 1.0));
            const Vec3 pPrev = VecAdd(slot->prevPos, slot->prevOff);
            const Vec3 pCurr = VecAdd(slot->currPos, slot->currOff);
            Vec3 interp = (a < 0.999f)
                ? VecLerp(pPrev, pCurr, a)
                : pCurr;
            slot->lastOutPos = interp;
            *outPos = interp;
        }
    }

    // --- Text3DEntity (0x005FB4F0) & HealthText3DEntity (0x005EC860) Hooks ---
    // Interpolates [self+0x38] BEFORE orig runs (handles post-camera overlay updates where GetRenderXCam()
    // already holds the 177 FPS pose), while ReprojectText3DEntities() handles any pre-camera updates.
    HRESULT RunText3DHook(void* self, void* msg, bool isHealth, FnText3DUpdate origFn) {
        if (!origFn) return 0;
        if (!g_enabled || g_inText3DReproject || !self) {
            return origFn(self, msg);
        }

        EnsureFrameAlpha();
        if (!g_sceneInterpActive) {
            return origFn(self, msg);
        }

        Vec3 interpPos{};
        bool didInterp = false;
        TrackText3DEntity(self, isHealth, interpPos, didInterp);

        if (didInterp) {
            auto* posPtr = reinterpret_cast<Vec3*>(reinterpret_cast<BYTE*>(self) + 0x38);
            const Vec3 savedPos = *posPtr;
            *posPtr = interpPos;
            HRESULT hr = origFn(self, msg);
            *posPtr = savedPos;
            return hr;
        }
        return origFn(self, msg);
    }

    HRESULT __stdcall Hook_Text3DUpdate(void* self, void* msg) {
        return RunText3DHook(self, msg, false, orig_Text3DUpdate);
    }

    HRESULT __stdcall Hook_HealthText3DUpdate(void* self, void* msg) {
        return RunText3DHook(self, msg, true, orig_HealthText3DUpdate);
    }

    void SyncFirstPersonWeapon(BYTE* camMgr, const CamPose& camPose);

    // WXWormGraphicEntity::vt[6] (0x5A4740) and WeaponAccessoryEntity::vt[6] (0x5941F0) fire on 50 Hz ticks
    // AFTER Hook_ApplyRenderCamera and BEFORE OpenGL render, overwriting our 1st-person weapon back to the lagging
    // 50 Hz smY / aimPitch on 1 out of every 3..4 frames. Re-syncing immediately on return eliminates all 50 Hz snaps.
    HRESULT __stdcall Hook_WormGfxUpdate(void* self, void* msg) {
        HRESULT hr = orig_WormGfxUpdate ? orig_WormGfxUpdate(self, msg) : 0;
        if (g_enabled && g_fpWeaponRotModified && g_hasLastRenderedCamPose && !g_inSyncFirstPerson && self) {
            void* activeWorm = *reinterpret_cast<void**>(MemUtil::VaToPtr(VA_G_ACTIVE_WORM_GFX));
            if (self == activeWorm) {
                BYTE* camMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_CAM_MANAGER));
                if (camMgr) {
                    SyncFirstPersonWeapon(camMgr, g_lastRenderedCamPose);
                }
            }
        }
        return hr;
    }

    HRESULT __stdcall Hook_WeaponAccUpdate(void* self, void* msg) {
        HRESULT hr = orig_WeaponAccUpdate ? orig_WeaponAccUpdate(self, msg) : 0;
        if (g_enabled && g_fpWeaponRotModified && g_hasLastRenderedCamPose && !g_inSyncFirstPerson && self) {
            void* activeAcc = *reinterpret_cast<void**>(MemUtil::VaToPtr(VA_G_WEAPON_ACCESSORY));
            if (self == activeAcc) {
                BYTE* camMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_CAM_MANAGER));
                if (camMgr) {
                    SyncFirstPersonWeapon(camMgr, g_lastRenderedCamPose);
                }
            }
        }
        return hr;
    }

    // --- Scene-Graph XMatrix Render-Pass Hook (0x006EBE38) ---
    int __cdecl Hook_CullSort_XMatrix(void* actionIface, void* node) {
        if (!g_enabled || !g_sceneInterpActive || !node) {
            return orig_CullSort_XMatrix(actionIface, node);
        }

        // Never let 50 Hz XMatrix interpolation lag behind the active worm / 1st-person held weapon
        if (g_fpWeaponRotModified && (node == g_fpWormRootNode || node == g_fpWeapRootNode)) {
            return orig_CullSort_XMatrix(actionIface, node);
        }

        // Fast empty-group check matching XCullSortAction::XMatrix
        if (actionIface) {
            BYTE* act = reinterpret_cast<BYTE*>(actionIface) - 4;
            BYTE* grp = *reinterpret_cast<BYTE**>(act + 0x18);
            if (grp) {
                BYTE* list = *reinterpret_cast<BYTE**>(grp + 0x2C);
                if (list && *reinterpret_cast<uint32_t*>(list + 0x18) == 0) {
                    return 0;
                }
            }
        }

        auto* matPtr = reinterpret_cast<Mat43*>(reinterpret_cast<BYTE*>(node) + 0x14);
        Mat43 interp{};
        HotSlot* slot = nullptr;
        if (g_nodeCache.Query(node, *matPtr, interp, &slot)) {
            Mat43 saved = *matPtr;
            slot->inUse = 1;
            *matPtr = interp;
            int res = orig_CullSort_XMatrix(actionIface, node);
            *matPtr = saved;
            slot->inUse = 0;
            return res;
        }
        return orig_CullSort_XMatrix(actionIface, node);
    }

    // --- Render Camera Interpolation ---
    // Read WormsXApp->renderXCam directly instead of calling 0x4D5210:
    // 0x4D5210 just returns *(g_app + 0x08), but triggers DeterminismChecker.h:56 ASSERT -> synchronous
    // disk write + fflush to XOM0-*.log on every 50 Hz Hook_ZCamUpdate call (causing periodic hitches).
    void* GetRenderXCam() {
        auto* pApp = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_APP));
        return pApp ? *reinterpret_cast<void**>(pApp + 0x08) : nullptr;
    }

    bool ReadXCamPose(void* xcam, CamPose& out) {
        if (!xcam) return false;
        void** vt = *reinterpret_cast<void***>(xcam);
        if (!vt) return false;
        auto getPos    = reinterpret_cast<FnXCamGetVec3>(vt[0x38 / 4]);
        auto getLookAt = reinterpret_cast<FnXCamGetVec3>(vt[0x3C / 4]);
        auto getUp     = reinterpret_cast<FnXCamGetVec3>(vt[0x40 / 4]);
        auto getFrust  = reinterpret_cast<FnXCamGetFrustum>(vt[0x24 / 4]);
        if (!getPos || !getLookAt || !getUp) return false;

        const Vec3* p = getPos(xcam);
        const Vec3* l = getLookAt(xcam);
        const Vec3* u = getUp(xcam);
        if (!p || !l || !u) return false;
        out.pos    = *p;
        out.lookAt = *l;
        out.up     = *u;

        out.hasFrustum = false;
        if (getFrust) {
            const void* f = getFrust(xcam);
            if (f) {
                std::memcpy(out.frustum, f, sizeof(out.frustum));
                std::memcpy(&out.frustumFlags, reinterpret_cast<const BYTE*>(f) + 24, sizeof(uint32_t));
                out.hasFrustum = true;
            }
        }
        return true;
    }

    void WriteXCamPose(void* xcam, const CamPose& pose, bool writeFrustum) {
        if (!xcam) return;
        void** vt = *reinterpret_cast<void***>(xcam);
        if (!vt) return;
        auto setPos    = reinterpret_cast<FnXCamSetVec3>(vt[0x2C / 4]);
        auto setLookAt = reinterpret_cast<FnXCamSetVec3>(vt[0x30 / 4]);
        auto setUp     = reinterpret_cast<FnXCamSetVec3>(vt[0x34 / 4]);
        if (setPos)    setPos(xcam, &pose.pos);
        if (setLookAt) setLookAt(xcam, &pose.lookAt);
        if (setUp)     setUp(xcam, &pose.up);

        if (writeFrustum && pose.hasFrustum) {
            auto setFrust = reinterpret_cast<FnXCamSetFrustum>(vt[0x28 / 4]);
            if (setFrust) {
                BYTE buf[28]{};
                std::memcpy(buf, pose.frustum, sizeof(pose.frustum));
                std::memcpy(buf + 24, &pose.frustumFlags, sizeof(uint32_t));
                setFrust(xcam, buf);
            }
        }
    }

    void RestoreRenderCamNow() {
        RestoreMarkersNow();
        g_hasLastRenderedCamPose = false;
        if (g_fpWeaponRotModified) {
            g_fpWeaponRotModified = false;
            BYTE* wormGfx = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_ACTIVE_WORM_GFX));
            void* gfxInst = wormGfx ? *reinterpret_cast<void**>(wormGfx + 0x24) : nullptr;
            if (gfxInst && gfxInst == g_fpWeaponGfxInst) {
                void** vt = *reinterpret_cast<void***>(gfxInst);
                auto setRot = vt ? reinterpret_cast<FnGfxSetVec3>(vt[0x54 / 4]) : nullptr;
                if (setRot) {
                    setRot(gfxInst, &g_fpWeaponSavedRot, 1);
                }
            }
            g_fpWeaponGfxInst = nullptr;
            g_fpWormRootNode  = nullptr;
            g_fpWeapRootNode  = nullptr;
        }
        if (!g_poseAppliedToRenderCam) return;
        g_poseAppliedToRenderCam = false;
        void* xcam = GetRenderXCam();
        if (xcam && xcam == g_lastAppliedXCam) {
            WriteXCamPose(xcam, g_currPose, g_frustumModified);
        }
        g_frustumModified = false;
        g_lastAppliedXCam = nullptr;
    }

    bool IsHardCameraCut(const CamPose& prev, const CamPose& curr) {
        if (VecLenSq(VecSub(curr.pos, prev.pos)) > (140.0f * 140.0f)) return true;
        if (VecLenSq(VecSub(curr.lookAt, prev.lookAt)) > (140.0f * 140.0f)) return true;

        Vec3 prevFwd = VecNormalize(VecSub(prev.lookAt, prev.pos), { 0.0f, 0.0f, 1.0f });
        Vec3 currFwd = VecNormalize(VecSub(curr.lookAt, curr.pos), { 0.0f, 0.0f, 1.0f });
        if (VecDot(prevFwd, currFwd) < 0.70f) return true;
        return false;
    }

    inline void AdvanceLogicTick() {
        ++g_logicTickId;
        if (g_logicTickId == 0) {
            g_logicTickId = 1;
            ClearNodeCaches();
        }
        g_frameAlphaReady = false;
    }

    // --- Stage 2: Zero-Latency Render-Camera Mouse Prediction ---
    constexpr float kPi    = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;

    inline float WrapPi(float a) {
        while (a >  kPi) a -= kTwoPi;
        while (a < -kPi) a += kTwoPi;
        return a;
    }

    enum class PredKind : uint8_t {
        None = 0,
        Head,
        DefaultOrbit
    };

    struct PredDelta {
        PredKind kind;
        float    dYaw;
        float    dPitch;
        float    minPitch;
        float    maxPitch;
        float    scX;
        float    scY;
        float    zoomOrDamp;
        uint32_t guardFlags; // bit0=elev, bit1=minLim, bit2=maxLim, bit3=occ
    };

    inline void* ReadPropPtr(const void* prop) {
        if (!prop) return nullptr;
        const auto* inner = *reinterpret_cast<const BYTE* const*>(reinterpret_cast<const BYTE*>(prop) + 4);
        if (!inner) return nullptr;
        return *reinterpret_cast<void* const*>(inner + 0x1C);
    }

    inline float ReadPropFloat(const void* prop, float fallback) {
        if (!prop) return fallback;
        const auto* inner = *reinterpret_cast<const BYTE* const*>(reinterpret_cast<const BYTE*>(prop) + 4);
        if (!inner) return fallback;
        float v = *reinterpret_cast<const float*>(inner + 0x1C);
        return std::isfinite(v) ? v : fallback;
    }

    inline uint32_t ReadPropUint(const void* prop, uint32_t fallback) {
        if (!prop) return fallback;
        const auto* inner = *reinterpret_cast<const BYTE* const*>(reinterpret_cast<const BYTE*>(prop) + 4);
        if (!inner) return fallback;
        return *reinterpret_cast<const uint32_t*>(inner + 0x1C);
    }

    inline uint16_t ReadCachedMsgId(const void* obj) {
        if (!obj) return 0xFFFFu;
        const auto* b = reinterpret_cast<const BYTE*>(obj);
        if ((b[2] & 1u) == 0u) return 0xFFFFu;
        return *reinterpret_cast<const uint16_t*>(b);
    }

    bool QueryBindingInvertFlags(BYTE* camMgr, DWORD msgVarVa, bool& outInvertX, bool& outInvertY);

    void __fastcall Hook_AimPitchMouse(void* self, void* edx, int dy) {
        if (self) {
            const auto* sb = reinterpret_cast<const BYTE*>(self);
            void* prop = *reinterpret_cast<void* const*>(sb + 0x34);
            float s = ReadPropFloat(prop, 0.0f);
            if (s > 1e-6f && s < 1.0f) {
                g_aimPitchScale = s;
            }
            const float pMax = *reinterpret_cast<const float*>(sb + 0x64);
            const float pMin = *reinterpret_cast<const float*>(sb + 0x68);
            if (std::isfinite(pMin) && std::isfinite(pMax) && pMin < pMax) {
                g_aimPitchMin = std::clamp(pMin, -1.48f,  1.48f);
                g_aimPitchMax = std::clamp(pMax, g_aimPitchMin + 0.01f, 1.48f);
            }
        }
        if (g_predictEnabled && dy != 0) {
            BYTE* camMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_CAM_MANAGER));
            bool invX = false, invY = false;
            QueryBindingInvertFlags(camMgr, VA_MSG_INPUT_AIM_MOUSE, invX, invY);
            WumMouseFix::OnAimPitchDequeued(invY ? -dy : dy);
        }
        if (orig_AimPitchMouse) {
            orig_AimPitchMouse(self, edx, dy);
        }
        if (self && dy != 0) {
            const auto* sb = reinterpret_cast<const BYTE*>(self);
            const float rawPitch = *reinterpret_cast<const float*>(sb + 0x60);
            if (std::isfinite(rawPitch)) {
                if (rawPitch <= g_aimPitchMin + 1e-4f && dy > 0) {
                    g_aimPitchClampDir = +1;
                } else if (rawPitch >= g_aimPitchMax - 1e-4f && dy < 0) {
                    g_aimPitchClampDir = -1;
                } else {
                    g_aimPitchClampDir = 0;
                }
            }
        }
    }

    // Fixes vanilla high-FPS mouse yaw loss in WXWormController::HandleMessage (0x5AC848):
    // Vanilla overwrites [self+0xE4] on every render frame's Input.AimMouse message instead of accumulating
    // within the same 50 Hz tick, dropping ~70% of horizontal aim movement at 177 FPS (whereas AimPitch 0x5452C0
    // already accumulates). Accumulating while [self+0xDE]==1 makes 1st-person yaw 100% FPS-independent and
    // matches Stage 2 prediction with zero error.
    uint8_t __fastcall Hook_WormHandleMsg(void* self, void* edx, void* msg) {
        if (!g_predictEnabled || !self || !msg) {
            return orig_WormHandleMsg ? orig_WormHandleMsg(self, edx, msg) : 0;
        }
        const void* ctrlWorm = *reinterpret_cast<void* const*>(MemUtil::VaToPtr(VA_G_CONTROLLED_WORM));
        const uint16_t aimId = ReadCachedMsgId(MemUtil::VaToPtr(VA_MSG_INPUT_AIM_MOUSE));
        const auto* msgBytes = reinterpret_cast<const BYTE*>(msg);
        if (self == ctrlWorm && aimId != 0xFFFFu &&
            *reinterpret_cast<const uint16_t*>(msgBytes + 4) == aimId)
        {
            const int dx = *reinterpret_cast<const int*>(msgBytes + 8);
            if (dx != 0) {
                BYTE* camMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_CAM_MANAGER));
                bool invX = false, invY = false;
                QueryBindingInvertFlags(camMgr, VA_MSG_INPUT_AIM_MOUSE, invX, invY);
                WumMouseFix::OnAimYawDequeued(invX ? -dx : dx);

                auto* selfBytes = reinterpret_cast<BYTE*>(self);
                const bool  wasPending = (selfBytes[0xDE] != 0u);
                const float prevE4     = *reinterpret_cast<const float*>(selfBytes + 0xE4);
                uint8_t ret = orig_WormHandleMsg ? orig_WormHandleMsg(self, edx, msg) : 0;
                if (wasPending && selfBytes[0xDE] != 0u && std::isfinite(prevE4)) {
                    float curE4 = *reinterpret_cast<const float*>(selfBytes + 0xE4);
                    if (std::isfinite(curE4)) {
                        *reinterpret_cast<float*>(selfBytes + 0xE4) = std::clamp(curE4 + prevE4, -0.15f, 0.15f);
                    }
                }
                return ret;
            }
        }
        return orig_WormHandleMsg ? orig_WormHandleMsg(self, edx, msg) : 0;
    }

    // Matches CameraManagerService::GetEffectiveCam (0x51C6E0):
    // returns false whenever a cutscene, spectate, crate-drop, damage-count, or event camera overrides primary control.
    bool IsPrimaryCameraInControl(const BYTE* camMgr) {
        if (!camMgr) return false;
        if (*reinterpret_cast<void* const*>(camMgr + 0x2B4) != nullptr) return false; // XSceneCamera cutscene
        if (*reinterpret_cast<const int32_t*>(camMgr + 0x2BC) != -1)    return false; // Special camera lock
        if (*reinterpret_cast<void* const*>(camMgr + 0x2B8) != nullptr) return false; // Spectate / override camera
        if (*reinterpret_cast<void* const*>(camMgr + 0x2B0) != nullptr) {             // Event / crate / damage focus camera
            if (camMgr[0x2C2] == 0u || camMgr[0x2C9] != 0u) return false;
        }
        return true;
    }

    void* GetActiveCameraObj(BYTE* camMgr) {
        if (!camMgr) return nullptr;
        auto* begin = *reinterpret_cast<void** const*>(camMgr + 0x2A0);
        auto* end   = *reinterpret_cast<void** const*>(camMgr + 0x2A4);
        uint32_t idx = *reinterpret_cast<const uint32_t*>(camMgr + 0x28C);
        if (!begin || !end || end <= begin) return nullptr;
        size_t count = static_cast<size_t>(end - begin);
        if (idx >= count || count > 128u) return nullptr;
        return begin[idx];
    }

    bool QueryBindingInvertFlags(BYTE* camMgr, DWORD msgVarVa, bool& outInvertX, bool& outInvertY);

    struct HeadLiveState {
        uint32_t wormIdx;
        float    aimYaw;     // Base worm->aimYaw (+0x90) + PI + live unconsumed ctrlWorm->e4*20*zoom + unpushed RawInput
        float    aimPitch;   // Base worm->aimPitch (+0xD0) + unpushed RawInput (already clamped by AimPitch)
        float    swayYaw;    // Sniper breathing sway worm->extraYaw (+0xE0)
        float    swayPitch;  // Sniper breathing sway worm->extraPitch (+0xD8)
        float    zoom;
        Vec3     headPos;
    };

    bool ReadHeadCamLiveState(BYTE* camMgr, bool addUnpushedRaw, HeadLiveState& out) {
        if (!IsPrimaryCameraInControl(camMgr)) return false;
        void* activeCam = GetActiveCameraObj(camMgr);
        if (!activeCam) return false;

        const uintptr_t vt        = *reinterpret_cast<const uintptr_t*>(activeCam);
        const uintptr_t vtHeadCam = reinterpret_cast<uintptr_t>(MemUtil::VaToPtr(VA_VTABLE_HEAD_CAM));
        if (vt != vtHeadCam) return false;

        const auto* camBytes = reinterpret_cast<const BYTE*>(activeCam);
        const uint32_t wormIdx = ReadPropUint(*reinterpret_cast<void* const*>(camBytes + 0x3C), 0xFFFFFFFFu);
        if (wormIdx > 16u) return false;

        auto fnGetWorm = reinterpret_cast<FnGetWormLogic>(MemUtil::VaToPtr(VA_GET_WORM_LOGIC));
        const auto* worm = fnGetWorm ? reinterpret_cast<const BYTE*>(fnGetWorm(wormIdx)) : nullptr;
        if (!worm || worm[0x124] == 0u) return false;

        const float zoom = *reinterpret_cast<const float*>(camBytes + 0x5C);
        if (!std::isfinite(zoom) || zoom < 0.005f || zoom > 2.5f) return false;

        const float baseYaw   = *reinterpret_cast<const float*>(worm + 0x90) + kPi;
        const float basePitch = *reinterpret_cast<const float*>(worm + 0xD0);
        const float swayYaw   = *reinterpret_cast<const float*>(worm + 0xE0);
        const float swayPitch = *reinterpret_cast<const float*>(worm + 0xD8);
        const Vec3 headPos{
            *reinterpret_cast<const float*>(camBytes + 0x04),
            *reinterpret_cast<const float*>(camBytes + 0x08),
            *reinterpret_cast<const float*>(camBytes + 0x0C)
        };
        const float check[7] = { baseYaw, basePitch, swayYaw, swayPitch, headPos.x, headPos.y, headPos.z };
        if (!IsFiniteN(check, 7)) return false;

        // Exact invariant live yaw: worm->aimYaw + any accumulated ctrlWorm->e4 not yet baked by WormYaw_Tick
        float liveYaw   = baseYaw;
        float livePitch = basePitch;
        const BYTE* ctrlWorm = *reinterpret_cast<const BYTE* const*>(MemUtil::VaToPtr(VA_G_CONTROLLED_WORM));
        if (ctrlWorm && ctrlWorm[0xDE] != 0u) {
            float e4 = *reinterpret_cast<const float*>(ctrlWorm + 0xE4);
            if (std::isfinite(e4)) {
                liveYaw += (e4 * 20.0f) * zoom;
            }
        }

        // Add all unbaked mouse motion (50 Hz message queue + sub-pixel carry + 0..2 ms unpushed RawInput)
        if (addUnpushedRaw) {
            double unpX = 0.0, unpY = 0.0;
            WumMouseFix::GetHeadUnbakedPixels(unpX, unpY);
            if (std::fabs(unpX) > 1e-6 || std::fabs(unpY) > 1e-6) {
                float yawScale = ctrlWorm
                    ? ReadPropFloat(*reinterpret_cast<void* const*>(ctrlWorm + 0xBC), 0.0f)
                    : 0.0f;
                if (yawScale <= 1e-6f || yawScale >= 1.0f) {
                    yawScale = (g_aimPitchScale > 1e-6f && g_aimPitchScale < 1.0f) ? g_aimPitchScale : 0.002f;
                }
                const float pitchScale = (g_aimPitchScale > 1e-6f && g_aimPitchScale < 1.0f) ? g_aimPitchScale : yawScale;

                bool invX = false, invY = false;
                QueryBindingInvertFlags(camMgr, VA_MSG_INPUT_AIM_MOUSE, invX, invY);
                const double dxAim = invX ? -unpX : unpX;
                const double dyAim = invY ? -unpY : unpY;

                liveYaw += std::clamp(static_cast<float>(-dxAim * yawScale * zoom), -0.35f, 0.35f);
                // Do not push past the active weapon's vertical pitch clamp
                if ((g_aimPitchClampDir > 0 && dyAim > 0.0) || (g_aimPitchClampDir < 0 && dyAim < 0.0)) {
                    // Clamped at weapon limit
                } else {
                    livePitch += std::clamp(static_cast<float>(-dyAim * pitchScale * zoom), -0.35f, 0.35f);
                }
            }
        }

        out.wormIdx   = wormIdx;
        out.aimYaw    = WrapPi(liveYaw);
        out.aimPitch  = std::clamp(livePitch, g_aimPitchMin, g_aimPitchMax);
        out.swayYaw   = swayYaw;
        out.swayPitch = swayPitch;
        out.zoom      = zoom;
        out.headPos   = headPos;
        return true;
    }

    // Returns true iff msgVarVa is currently bound in an active UI input layer (prevents predicting mouse orbit
    // when the game has locked the camera after a turn ends, during AI turns, pause, or weapon panel).
    bool QueryBindingInvertFlags(BYTE* camMgr, DWORD msgVarVa, bool& outInvertX, bool& outInvertY) {
        outInvertX = false;
        outInvertY = false;
        if (!camMgr) return false;

        auto fnNoInv = reinterpret_cast<FnCamMgrNoInvert>(MemUtil::VaToPtr(VA_CAMMGR_NO_INVERT));
        const bool noInvert = (fnNoInv && fnNoInv(camMgr, nullptr));

        const uint16_t targetId = ReadCachedMsgId(MemUtil::VaToPtr(msgVarVa));
        if (targetId == 0xFFFFu) return false;

        const BYTE* uiMgr = *reinterpret_cast<const BYTE* const*>(MemUtil::VaToPtr(VA_G_UI_MANAGER));
        if (!uiMgr) return false;

        const uint32_t layerStart = *reinterpret_cast<const uint32_t*>(uiMgr + 0xDC);
        const uint32_t layerEnd   = *reinterpret_cast<const uint32_t*>(uiMgr + 0xE0);
        if (layerStart > layerEnd || (layerEnd - layerStart) > 64u) return false;

        const auto* arrHolder = *reinterpret_cast<const BYTE* const* const*>(uiMgr + 0xE4);
        if (!arrHolder || !*arrHolder) return false;
        const BYTE* layerBase = *arrHolder;

        const bool ignoreLayerMask = (((*reinterpret_cast<const BYTE*>(uiMgr + 0x75)) >> 2) & 1u) != 0u;
        for (uint32_t i = layerStart; i <= layerEnd; ++i) {
            const BYTE* layer = layerBase + static_cast<size_t>(i) * 0x30u;
            if (!ignoreLayerMask && ((layer[0x2C] & 1u) == 0u)) continue;

            const auto* bBegin = *reinterpret_cast<const BYTE* const* const*>(layer + 0x20);
            const auto* bEnd   = *reinterpret_cast<const BYTE* const* const*>(layer + 0x24);
            if (!bBegin || !bEnd || bEnd < bBegin || static_cast<size_t>(bEnd - bBegin) > 256u) continue;

            for (const BYTE* const* it = bBegin; it != bEnd; ++it) {
                const BYTE* binding = *it;
                if (!binding) continue;
                if (*reinterpret_cast<const uint32_t*>(binding + 8) != 3u) continue;
                if (ReadCachedMsgId(binding) == targetId) {
                    if (!noInvert) {
                        outInvertX = (binding[0x0C] != 0u);
                        outInvertY = (binding[0x0D] != 0u);
                    }
                    return true;
                }
            }
        }
        return false;
    }

    PredDelta ComputePredictionDelta(BYTE* camMgr, const CamPose& refPose, double scaledX, double scaledY) {
        PredDelta out{ PredKind::None, 0.0f, 0.0f, -1.45f, 1.45f };
        if (!g_predictEnabled || !IsPrimaryCameraInControl(camMgr)) return out;
        if (std::fabs(scaledX) < 1e-6 && std::fabs(scaledY) < 1e-6) return out;

        void* activeCam = GetActiveCameraObj(camMgr);
        if (!activeCam) return out;

        const uintptr_t vt          = *reinterpret_cast<const uintptr_t*>(activeCam);
        const uintptr_t vtHeadCam   = reinterpret_cast<uintptr_t>(MemUtil::VaToPtr(VA_VTABLE_HEAD_CAM));
        const uintptr_t vtDefCam    = reinterpret_cast<uintptr_t>(MemUtil::VaToPtr(VA_VTABLE_DEFAULT_CAM));
        const auto* camBytes        = reinterpret_cast<const BYTE*>(activeCam);

        if (vt == vtHeadCam) {
            const uint32_t wormIdx = ReadPropUint(*reinterpret_cast<void* const*>(camBytes + 0x3C), 0xFFFFFFFFu);
            if (wormIdx > 16u) return out;

            auto fnGetWorm = reinterpret_cast<FnGetWormLogic>(MemUtil::VaToPtr(VA_GET_WORM_LOGIC));
            const auto* worm = fnGetWorm ? reinterpret_cast<const BYTE*>(fnGetWorm(wormIdx)) : nullptr;
            if (!worm || worm[0x124] == 0u) return out;

            const float zoom = *reinterpret_cast<const float*>(camBytes + 0x5C);
            if (!std::isfinite(zoom) || zoom < 0.005f || zoom > 2.5f) return out;

            // Read exact yaw sensitivity from active WXWormController singleton (0x95FB98, +0xBC)
            const BYTE* ctrlWorm = *reinterpret_cast<const BYTE* const*>(MemUtil::VaToPtr(VA_G_CONTROLLED_WORM));
            float yawScale = ctrlWorm
                ? ReadPropFloat(*reinterpret_cast<void* const*>(ctrlWorm + 0xBC), 0.0f)
                : 0.0f;
            if (yawScale <= 1e-6f || yawScale >= 1.0f) {
                yawScale = (g_aimPitchScale > 1e-6f && g_aimPitchScale < 1.0f) ? g_aimPitchScale : 0.002f;
            }
            const float pitchScale = (g_aimPitchScale > 1e-6f && g_aimPitchScale < 1.0f) ? g_aimPitchScale : yawScale;

            bool invX = false, invY = false;
            QueryBindingInvertFlags(camMgr, VA_MSG_INPUT_AIM_MOUSE, invX, invY);
            const double dxAim = invX ? -scaledX : scaledX;
            const double dyAim = invY ? -scaledY : scaledY;

            // Full undamped angular delta (matching instant worm->aimYaw / worm->aimPitch)
            out.kind       = PredKind::Head;
            out.dYaw       = std::clamp(static_cast<float>(-dxAim * yawScale   * zoom), -0.45f, 0.45f);
            out.dPitch     = std::clamp(static_cast<float>(-dyAim * pitchScale * zoom), -0.45f, 0.45f);
            out.minPitch   = -1.48f;
            out.maxPitch   =  1.48f;
            out.scX        = yawScale;
            out.scY        = pitchScale;
            out.zoomOrDamp = zoom;
            out.guardFlags = 0;
            return out;
        }

        if (vt == vtDefCam) {
            if (!g_camMouseAccepted) return out;

            bool invX = false, invY = false;
            if (!QueryBindingInvertFlags(camMgr, VA_MSG_CAMERA_MOVED, invX, invY)) {
                return out;
            }

            const auto* props = reinterpret_cast<const BYTE*>(
                ReadPropPtr(*reinterpret_cast<void* const*>(camBytes + 0xA0)));
            if (!props) return out;

            const float yawSpeed    = *reinterpret_cast<const float*>(props + 0x98);
            const float mouseScaleX = *reinterpret_cast<const float*>(props + 0x68);
            const float pitchSpeed  = *reinterpret_cast<const float*>(props + 0x34);
            const float mouseScaleY = *reinterpret_cast<const float*>(props + 0x6C);
            if (!std::isfinite(yawSpeed) || !std::isfinite(mouseScaleX) ||
                !std::isfinite(pitchSpeed) || !std::isfinite(mouseScaleY) ||
                yawSpeed <= 0.0f || mouseScaleX <= 0.0f ||
                pitchSpeed <= 0.0f || mouseScaleY <= 0.0f)
            {
                return out;
            }

            float minPitch = *reinterpret_cast<const float*>(props + 0x58);
            float maxPitch = *reinterpret_cast<const float*>(props + 0x4C);
            if (!std::isfinite(minPitch) || !std::isfinite(maxPitch) || minPitch >= maxPitch) {
                minPitch =  0.10f;
                maxPitch =  1.00f;
            }
            float minElev = *reinterpret_cast<const float*>(props + 0x3C);
            if (!std::isfinite(minElev)) minElev = 5.0f;

            const float defPitch    = *reinterpret_cast<const float*>(camBytes + 0xD8);
            const float defElev     = *reinterpret_cast<const float*>(camBytes + 0xDC);
            const float defTargDist = *reinterpret_cast<const float*>(camBytes + 0xE8);
            const float dampPos     = std::clamp(*reinterpret_cast<const float*>(camBytes + 0x50), 0.05f, 1.0f);
            // ZCamUpdate executes 2 passes of CamDamping per 50 Hz tick
            const float kDef        = 1.0f - (1.0f - dampPos) * (1.0f - dampPos);

            const double dxCam = invX ? -scaledX : scaledX;
            const double dyCam = invY ? -scaledY : scaledY;

            float dYaw   = std::clamp(static_cast<float>(-dxCam * yawSpeed   * 0.02f * mouseScaleX * kDef), -0.45f, 0.45f);
            float dPitch = std::clamp(static_cast<float>(-dyCam * pitchSpeed * 0.02f * mouseScaleY * kDef), -0.45f, 0.45f);

            // Guard vertical pitch prediction against all 3 DefaultCam clamp / occlusion regimes:
            // 1) Elevation-raise zone (defElev > minElev): mouse Y moves lookAt height, not pitch angle.
            // 2) Pitch hard limits (minPitch / maxPitch): engine clamps pitch instead of rotating further.
            // 3) Terrain occlusion raycast (actual orbit radius pulled inside targetDist): camera slides along floor/wall.
            const float actualR = VecLen(VecSub(refPose.pos, refPose.lookAt));
            const bool inElevZone   = std::isfinite(defElev) && (defElev > minElev + 0.05f);
            const bool atMinLimit   = std::isfinite(defPitch) && (defPitch <= minPitch + 0.025f) && (dPitch < 0.0f);
            const bool atMaxLimit   = std::isfinite(defPitch) && (defPitch >= maxPitch - 0.025f) && (dPitch > 0.0f);
            const bool occluded     = std::isfinite(defTargDist) && (defTargDist > 10.0f) && (actualR < defTargDist * 0.94f);
            uint32_t gFlags = 0;
            if (inElevZone) gFlags |= 1u;
            if (atMinLimit) gFlags |= 2u;
            if (atMaxLimit) gFlags |= 4u;
            if (occluded)   gFlags |= 8u;
            if (gFlags != 0u) {
                dPitch = 0.0f;
            }

            out.kind       = PredKind::DefaultOrbit;
            out.dYaw       = dYaw;
            out.dPitch     = dPitch;
            out.minPitch   = std::clamp(minPitch, -1.48f, 1.48f);
            out.maxPitch   = std::clamp(maxPitch, out.minPitch + 0.01f, 1.50f);
            out.scX        = yawSpeed * 0.02f * mouseScaleX;
            out.scY        = pitchSpeed * 0.02f * mouseScaleY;
            out.zoomOrDamp = kDef;
            out.guardFlags = gFlags;
            return out;
        }

        return out;
    }

    CamPose ApplyPredictionToPose(const CamPose& basePose, const PredDelta& pd) {
        if (pd.kind == PredKind::None ||
            (std::fabs(pd.dYaw) < 1e-6f && std::fabs(pd.dPitch) < 1e-6f))
        {
            return basePose;
        }

        CamPose out = basePose;
        if (pd.kind == PredKind::Head) {
            Vec3 vec  = VecSub(basePose.lookAt, basePose.pos);
            float d   = VecLen(vec);
            if (d < 1e-4f) return basePose;
            Vec3 fwd  = VecScale(vec, 1.0f / d);
            float p0  = std::asin(std::clamp(fwd.y, -0.9999f, 0.9999f));
            float y0  = std::atan2(-fwd.x, -fwd.z);
            float p1  = std::clamp(p0 + pd.dPitch, pd.minPitch, pd.maxPitch);
            float y1  = y0 + pd.dYaw;
            float cp1 = std::cos(p1);
            Vec3 fwd1 = { -cp1 * std::sin(y1), std::sin(p1), -cp1 * std::cos(y1) };
            out.lookAt = VecAdd(basePose.pos, VecScale(fwd1, d));
            return out;
        }

        if (pd.kind == PredKind::DefaultOrbit) {
            Vec3 off  = VecSub(basePose.pos, basePose.lookAt);
            float r   = VecLen(off);
            if (r < 1e-4f) return basePose;
            float p0  = std::asin(std::clamp(off.y / r, -0.9999f, 0.9999f));
            float y0  = std::atan2(off.x, off.z);
            // Never clamp p0 away from its true geometric angle (e.g. negative pitch when el > 5 raises lookAt.y above pos.y!)
            float p1  = (std::fabs(pd.dPitch) >= 1e-6f)
                ? std::clamp(p0 + pd.dPitch, std::min(p0, pd.minPitch), std::max(p0, pd.maxPitch))
                : p0;
            float y1  = y0 + pd.dYaw;
            float cp1 = std::cos(p1);
            Vec3 off1 = { r * cp1 * std::sin(y1), r * std::sin(p1), r * cp1 * std::cos(y1) };
            out.pos   = VecAdd(basePose.lookAt, off1);
            return out;
        }

        return out;
    }

    HRESULT __stdcall Hook_ZCamUpdate(void* self, void* msg) {
        RestoreRenderCamNow();

        double bakedX = 0.0, bakedY = 0.0;
        PredDelta bakedPred{ PredKind::None, 0.0f, 0.0f, -1.45f, 1.45f };
        if (g_enabled && g_predictEnabled) {
            WumMouseFix::ConsumeTickMatchPixels(bakedX, bakedY);
            BYTE* preCamMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_CAM_MANAGER));
            if (preCamMgr) {
                const int32_t camDx = *reinterpret_cast<const int32_t*>(preCamMgr + 0x218);
                const int32_t camDy = *reinterpret_cast<const int32_t*>(preCamMgr + 0x21C);
                if (camDx != 0 || camDy != 0) {
                    g_camMouseAccepted  = true;
                    g_camMouseMissTicks = 0;
                } else if (std::fabs(bakedX) + std::fabs(bakedY) >= 4.0) {
                    void* ac = GetActiveCameraObj(preCamMgr);
                    const uintptr_t vtDef = reinterpret_cast<uintptr_t>(MemUtil::VaToPtr(VA_VTABLE_DEFAULT_CAM));
                    if (ac && *reinterpret_cast<const uintptr_t*>(ac) == vtDef) {
                        if (++g_camMouseMissTicks >= 2) {
                            g_camMouseAccepted = false;
                        }
                    }
                }
            }
            if (g_hasPose && (std::fabs(bakedX) > 1e-6 || std::fabs(bakedY) > 1e-6)) {
                bakedPred = ComputePredictionDelta(preCamMgr, g_currPose, bakedX, bakedY);
            }
        }

        HRESULT hr = orig_ZCamUpdate ? orig_ZCamUpdate(self, msg) : 0;
        if (!g_enabled || g_qpcFreq.QuadPart <= 0) return hr;

        BYTE* camMgr = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_CAM_MANAGER));
        if (!camMgr) {
            g_hasPose                = false;
            g_inSceneCam             = false;
            g_hasHeadTrueAim         = false;
            g_wasPrimaryCamInControl = false;
            g_sceneInterpActive      = false;
            g_frameAlphaReady        = false;
            ClearNodeCaches();
            WumMouseFix::SetAimQueueTracking(false);
            WumMouseFix::ResetPendingMatchPixels();
            return hr;
        }
        void* sceneCam = *reinterpret_cast<void**>(camMgr + 0x2B4);
        const uint32_t logicTimeMs = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(msg));
        if (sceneCam != nullptr) {
            // XSceneCamera (e.g. helicopter airstrike flyby / cutscenes) already updates the camera at display FPS.
            // Keep camera pose interpolation OFF, but keep the 50 Hz scene tick clock alive so falling rockets,
            // worms, and scene objects continue interpolating smoothly at full FPS.
            g_hasPose                = false;
            g_hasHeadTrueAim         = false;
            g_wasPrimaryCamInControl = false;
            WumMouseFix::SetAimQueueTracking(false);
            WumMouseFix::ResetPendingMatchPixels();

            LARGE_INTEGER nowSc{};
            QueryPerformanceCounter(&nowSc);
            if (!g_inSceneCam) {
                g_inSceneCam  = true;
                g_lastTickQpc = nowSc;
                ResetTickPhasePll(nowSc, logicTimeMs, true);
                AdvanceLogicTick();
            } else {
                double dtSc = static_cast<double>(nowSc.QuadPart - g_lastTickQpc.QuadPart) /
                              static_cast<double>(g_qpcFreq.QuadPart);
                if (dtSc > 0.25) {
                    ClearNodeCaches();
                }
                if (dtSc >= 0.004) {
                    StepTickPhasePll(nowSc, logicTimeMs);
                    g_lastTickQpc = nowSc;
                    AdvanceLogicTick();
                } else {
                    g_lastTickQpc     = nowSc;
                    ResetTickPhasePll(nowSc, logicTimeMs, true);
                    g_frameAlphaReady = false;
                }
            }
            return hr;
        }
        const bool wasSceneCam = g_inSceneCam;
        g_inSceneCam = false;

        void* xcam = GetRenderXCam();
        CamPose newPose{};
        if (!ReadXCamPose(xcam, newPose)) {
            g_hasPose                = false;
            g_hasHeadTrueAim         = false;
            g_wasPrimaryCamInControl = false;
            g_sceneInterpActive      = false;
            g_frameAlphaReady        = false;
            ClearNodeCaches();
            WumMouseFix::ResetPendingMatchPixels();
            return hr;
        }

        const bool primaryNow = IsPrimaryCameraInControl(camMgr);
        if (!primaryNow || !g_wasPrimaryCamInControl) {
            // Reset any mouse deltas accumulated while an override camera (crate/damage/event) had control
            WumMouseFix::ResetPendingMatchPixels();
            g_camMouseAccepted  = true;
            g_camMouseMissTicks = 0;
            if (!primaryNow) {
                g_hasHeadTrueAim = false;
                WumMouseFix::SetAimQueueTracking(false);
            }
        }
        g_wasPrimaryCamInControl = primaryNow;

        uint32_t camIdx = *reinterpret_cast<uint32_t*>(camMgr + 0x28C);
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);

        HeadLiveState headNow{};
        const bool hasHeadNow = g_predictEnabled && ReadHeadCamLiveState(camMgr, false, headNow);

        auto resetHeadSession = [&]() {
            g_hasHeadTrueAim     = hasHeadNow;
            g_lastHeadWormIdx    = hasHeadNow ? headNow.wormIdx : 0xFFFFFFFFu;
            g_headEntryBlend     = 0.0f;
            g_headEntryStartDist = -1.0f;
            g_smoothSwayYaw      = hasHeadNow ? headNow.swayYaw   : 0.0f;
            g_smoothSwayPitch    = hasHeadNow ? headNow.swayPitch : 0.0f;
            g_lastHeadFrameQpc   = now;
            g_aimPitchClampDir   = 0;
            WumMouseFix::SetAimQueueTracking(hasHeadNow);
        };

        if (!g_hasPose) {
            g_prevPose    = newPose;
            g_currPose    = newPose;
            g_lastTickQpc = now;
            g_lastCamIdx  = camIdx;
            if (wasSceneCam) {
                StepTickPhasePll(now, logicTimeMs);
            } else {
                ResetTickPhasePll(now, logicTimeMs, true);
            }
            g_hasPose = true;
            resetHeadSession();
            if (!wasSceneCam) ClearNodeCaches();
            WumMouseFix::ResetPendingMatchPixels();
            AdvanceLogicTick();
            return hr;
        }

        double dtSec = static_cast<double>(now.QuadPart - g_lastTickQpc.QuadPart) /
                       static_cast<double>(g_qpcFreq.QuadPart);

        if (dtSec > 0.25) {
            ClearNodeCaches();
        }

        bool hardCut = (camIdx != g_lastCamIdx) || (dtSec > 0.15) || IsHardCameraCut(g_currPose, newPose);
        if (hardCut) {
            g_prevPose    = newPose;
            g_currPose    = newPose;
            g_lastTickQpc = now;
            g_lastCamIdx  = camIdx;
            ResetTickPhasePll(now, logicTimeMs, true);
            resetHeadSession();
            WumMouseFix::ResetPendingMatchPixels();
            AdvanceLogicTick();
            return hr;
        }

        if (dtSec < 0.004) {
            // Catch-up sub-tick within same render frame: fold into current tick without double-advancing prev state
            if (g_predictEnabled && bakedPred.kind == PredKind::DefaultOrbit) {
                g_prevPose = ApplyPredictionToPose(g_prevPose, bakedPred);
            }
            if (!hasHeadNow || !g_hasHeadTrueAim || headNow.wormIdx != g_lastHeadWormIdx) {
                resetHeadSession();
            }
            g_currPose        = newPose;
            g_lastTickQpc     = now;
            g_lastCamIdx      = camIdx;
            ResetTickPhasePll(now, logicTimeMs, true);
            g_frameAlphaReady = false;
            return hr;
        }

        StepTickPhasePll(now, logicTimeMs);

        // Continuity-preserving start pose for DefaultCam Stage 2
        g_prevPose = (g_predictEnabled && bakedPred.kind == PredKind::DefaultOrbit)
            ? ApplyPredictionToPose(g_currPose, bakedPred)
            : g_currPose;

        if (!hasHeadNow || !g_hasHeadTrueAim || headNow.wormIdx != g_lastHeadWormIdx) {
            resetHeadSession();
        }

        g_currPose    = newPose;
        g_lastTickQpc = now;
        g_lastCamIdx  = camIdx;
        AdvanceLogicTick();
        return hr;
    }

    // Locks the active worm's 1st-person held weapon (yaw, torso twist, and aim-pitch animation)
    // directly to the exact rendered HeadCam pose at display FPS (fixes 50 Hz weapon jitter in Q
    // for both Stage 1 interpolated camera and Stage 2 0 ms predicted camera).
    void SyncFirstPersonWeapon(BYTE* camMgr, const CamPose& camPose) {
        if (!g_enabled || !g_sceneInterpActive || g_inSyncFirstPerson || !IsPrimaryCameraInControl(camMgr)) return;
        void* activeCam = GetActiveCameraObj(camMgr);
        if (!activeCam) return;

        const uintptr_t vt        = *reinterpret_cast<const uintptr_t*>(activeCam);
        const uintptr_t vtHeadCam = reinterpret_cast<uintptr_t>(MemUtil::VaToPtr(VA_VTABLE_HEAD_CAM));
        if (vt != vtHeadCam) return;

        BYTE* weaponAcc = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_WEAPON_ACCESSORY));
        if (!weaponAcc || weaponAcc[0xBC] == 0u) return; // Only when 1st-person weapon mode is active

        BYTE* wormGfx = *reinterpret_cast<BYTE**>(MemUtil::VaToPtr(VA_G_ACTIVE_WORM_GFX));
        void* gfxInst = wormGfx ? *reinterpret_cast<void**>(wormGfx + 0x24) : nullptr;
        if (!gfxInst) return;

        Vec3 vec = VecSub(camPose.lookAt, camPose.pos);
        float len = VecLen(vec);
        if (len < 1e-4f) return;
        Vec3 fwd = VecScale(vec, 1.0f / len);

        const float wormYaw   = std::atan2(fwd.x, fwd.z);
        const float wormPitch = std::asin(std::clamp(fwd.y, -0.9999f, 0.9999f));
        if (!std::isfinite(wormYaw) || !std::isfinite(wormPitch)) return;

        g_inSyncFirstPerson = true;

        // 1. Neutralize 50 Hz torso-twist lag (0x5A0120: 1.0f = zero twist between body and head)
        const int32_t twistAnimId = *reinterpret_cast<const int32_t*>(wormGfx + 0xC4);
        if (twistAnimId != -1) {
            auto fnSetAnim = reinterpret_cast<FnGfxSetAnimTime>(MemUtil::VaToPtr(VA_GFX_SET_ANIM_TIME));
            if (fnSetAnim) {
                fnSetAnim(gfxInst, nullptr, twistAnimId, 1.0f, 1.0f);
            }
        }

        // 2. Vertical aim-pitch animation on worm + weapon (matches WeaponAccessoryEntity::0x5954F0)
        const uint32_t state = *reinterpret_cast<const uint32_t*>(weaponAcc + 0xB0);
        float weight = -1.0f;
        if (state == 1u) {
            float d8 = *reinterpret_cast<const float*>(weaponAcc + 0xD8);
            float dc = *reinterpret_cast<const float*>(weaponAcc + 0xDC);
            weight = (std::isfinite(d8) && std::isfinite(dc) && d8 > 1e-5f && dc < d8)
                ? std::clamp(dc / d8, 0.0f, 1.0f)
                : 1.0f;
        } else if (state == 2u) {
            float w = *reinterpret_cast<const float*>(weaponAcc + 0x100);
            weight = std::isfinite(w) ? std::clamp(1.0f - w, 0.0f, 1.0f) : 1.0f;
        } else if (state == 4u || state == 5u) {
            weight = 1.0f;
        }

        if (weight >= 0.0f) {
            const int32_t wormAimAnimId = *reinterpret_cast<const int32_t*>(weaponAcc + 0x130);
            const int32_t weapAimAnimId = *reinterpret_cast<const int32_t*>(weaponAcc + 0x138);
            const float   animTime      = std::clamp(wormPitch / (kPi * 0.5f) + 1.0f, 0.0f, 2.0f);
            auto fnWeapAnim = reinterpret_cast<FnWeaponAccSetAnim>(MemUtil::VaToPtr(VA_WEAPON_ACC_SET_ANIM));
            if (fnWeapAnim && (wormAimAnimId != -1 || weapAimAnimId != -1)) {
                fnWeapAnim(weaponAcc, nullptr, wormAimAnimId, weapAimAnimId, animTime, weight);
            }
        }

        // 3. Horizontal yaw on WXWormGraphicEntity's XGraphicInstance (force=1 so root XMatrix updates immediately)
        void** vtGfx = *reinterpret_cast<void***>(gfxInst);
        auto setRot  = vtGfx ? reinterpret_cast<FnGfxSetVec3>(vtGfx[0x54 / 4]) : nullptr;
        if (setRot) {
            const float rotX = *reinterpret_cast<const float*>(wormGfx + 0x158);
            const float rotY = *reinterpret_cast<const float*>(wormGfx + 0x150);
            const float rotZ = *reinterpret_cast<const float*>(wormGfx + 0x15C);
            if (std::isfinite(rotX) && std::isfinite(rotY) && std::isfinite(rotZ)) {
                g_fpWeaponSavedRot    = { rotX, rotY, rotZ };
                g_fpWeaponGfxInst     = gfxInst;
                g_fpWeaponRotModified = true;
                Vec3 newRot{ rotX, wormYaw, rotZ };
                setRot(gfxInst, &newRot, 1);
            }
        }

        // 4. Immediately evaluate worm skeleton bones (dt=0.0f) and propagate hand-bone matrix to held weapon (0x6A02B0)
        if (vtGfx && *reinterpret_cast<void* const*>(reinterpret_cast<const BYTE*>(gfxInst) + 0xC8) != nullptr) {
            auto updateAnim = reinterpret_cast<FnGfxUpdateAnim>(vtGfx[0x2C / 4]);
            if (updateAnim) {
                updateAnim(gfxInst, 0.0f);
            }
        }

        void* weapGfx = *reinterpret_cast<void* const*>(weaponAcc + 0x90);
        if (weapGfx && *reinterpret_cast<void* const*>(reinterpret_cast<const BYTE*>(weapGfx) + 0xC8) != nullptr) {
            void** vtWeap = *reinterpret_cast<void***>(weapGfx);
            auto updateWeapAnim = vtWeap ? reinterpret_cast<FnGfxUpdateAnim>(vtWeap[0x2C / 4]) : nullptr;
            if (updateWeapAnim) {
                updateWeapAnim(weapGfx, 0.0f);
            }
        }

        // Record root XMatrix nodes so Hook_CullSort_XMatrix never lags them back to 50 Hz
        auto readRootNode = [](void* inst) -> void* {
            if (!inst) return nullptr;
            const auto* holder = *reinterpret_cast<const BYTE* const*>(reinterpret_cast<const BYTE*>(inst) + 0x7C);
            return holder ? *reinterpret_cast<void* const*>(holder + 0x30) : nullptr;
        };
        g_fpWormRootNode = readRootNode(gfxInst);
        g_fpWeapRootNode = readRootNode(weapGfx);
        g_inSyncFirstPerson = false;
    }

    void __fastcall Hook_ApplyRenderCamera(void* camMgr, void* edx) {
        RestoreRenderCamNow();

        if (orig_ApplyRenderCamera) {
            orig_ApplyRenderCamera(camMgr, edx);
        }
        if (!g_enabled || !camMgr || g_qpcFreq.QuadPart <= 0) {
            g_sceneInterpActive = false;
            return;
        }

        if (*reinterpret_cast<void**>(reinterpret_cast<BYTE*>(camMgr) + 0x2B4) != nullptr) {
            // XSceneCamera (helicopter airstrike / cutscenes): do not touch XCamera, keep scene/payload interp active
            g_hasPose    = false;
            g_inSceneCam = true;
            EnsureFrameAlpha();
            ApplyMarkerInterpolation();
            ReprojectText3DEntities();
            return;
        }

        if (!g_hasPose) {
            g_sceneInterpActive = false;
            return;
        }

        EnsureFrameAlpha();
        ApplyMarkerInterpolation();

        void* xcam = GetRenderXCam();
        if (!xcam) return;

        CamPose livePose{};
        if (!ReadXCamPose(xcam, livePose)) return;
        if (!VecNearlyEq(livePose.pos, g_currPose.pos, 0.05f) ||
            !VecNearlyEq(livePose.lookAt, g_currPose.lookAt, 0.05f))
        {
            g_prevPose = livePose;
            g_currPose = livePose;
            QueryPerformanceCounter(&g_lastTickQpc);
            ResetTickPhasePll(g_lastTickQpc, 0, false);
            return;
        }

        bool frustumChanged = false;
        if (g_prevPose.hasFrustum && g_currPose.hasFrustum &&
            g_prevPose.frustumFlags == g_currPose.frustumFlags)
        {
            for (int i = 0; i < 6; ++i) {
                if (std::fabs(g_currPose.frustum[i] - g_prevPose.frustum[i]) > 1e-5f) {
                    frustumChanged = true;
                    break;
                }
            }
        }
        auto* camMgrBytes = reinterpret_cast<BYTE*>(camMgr);
        PredDelta livePred{ PredKind::None, 0.0f, 0.0f, -1.45f, 1.45f };
        if (g_predictEnabled) {
            double pendX = 0.0, pendY = 0.0;
            WumMouseFix::GetPendingMatchPixels(pendX, pendY);
            if (std::fabs(pendX) > 1e-6 || std::fabs(pendY) > 1e-6) {
                livePred = ComputePredictionDelta(camMgrBytes, g_currPose, pendX, pendY);
            }
        }

        // Check if HeadCam live invariant aim is active:
        // 1) Blend view direction smoothly toward (aimYaw, aimPitch) SIMULTANEOUSLY with the 3rd->1st person fly-in
        //    so aiming happens in one continuous swoop (no centering snap, no 2-stage "look straight then tilt").
        // 2) Separate instant mouse aim (worm->aimYaw + ctrlWorm->e4*20*zoom + unpushed RawInput) from
        //    20 Hz sniper breathing sway (worm->extraYaw/extraPitch), smoothing ONLY the sway at display FPS.
        const bool baseMoved = frustumChanged ||
            !VecNearlyEq(g_prevPose.pos, g_currPose.pos, 1e-4f) ||
            !VecNearlyEq(g_prevPose.lookAt, g_currPose.lookAt, 1e-4f) ||
            !VecNearlyEq(g_prevPose.up, g_currPose.up, 1e-4f);

        HeadLiveState headLive{};
        bool hasHeadInstant = false;
        float headWeight = 0.0f;
        if (g_predictEnabled && g_hasHeadTrueAim &&
            ReadHeadCamLiveState(camMgrBytes, true, headLive) &&
            headLive.wormIdx == g_lastHeadWormIdx)
        {
            LARGE_INTEGER fNow{};
            QueryPerformanceCounter(&fNow);
            double frameDt = (g_lastHeadFrameQpc.QuadPart > 0 && g_qpcFreq.QuadPart > 0)
                ? static_cast<double>(fNow.QuadPart - g_lastHeadFrameQpc.QuadPart) / static_cast<double>(g_qpcFreq.QuadPart)
                : 0.006;
            frameDt = std::clamp(frameDt, 0.0005, 0.05);
            g_lastHeadFrameQpc = fNow;

            // Smooth 20 Hz sniper breathing sway independently of instant 0 ms mouse aim (tau = 45 ms)
            const float swayAlpha = 1.0f - std::exp(static_cast<float>(-frameDt / 0.045));
            g_smoothSwayYaw   += (headLive.swayYaw   - g_smoothSwayYaw)   * swayAlpha;
            g_smoothSwayPitch += (headLive.swayPitch - g_smoothSwayPitch) * swayAlpha;

            const Vec3 estPos = baseMoved ? VecLerp(g_prevPose.pos, g_currPose.pos, g_frameAlpha) : g_currPose.pos;
            const float liveDist = VecLen(VecSub(estPos, headLive.headPos));
            if (g_headEntryStartDist < 0.0f) {
                g_headEntryStartDist = liveDist;
            }

            if (liveDist <= 1.2f) {
                g_headEntryBlend = std::min(1.0f, g_headEntryBlend + static_cast<float>(frameDt / 0.08));
            } else if (g_headEntryStartDist > 2.5f) {
                const float distProg = 1.0f - std::clamp((liveDist - 0.6f) / (g_headEntryStartDist - 0.6f), 0.0f, 1.0f);
                const float maxStep  = static_cast<float>(frameDt / 0.10);
                const float desired  = std::max(g_headEntryBlend, distProg);
                g_headEntryBlend     = std::min(1.0f, std::min(desired, g_headEntryBlend + maxStep));
            } else {
                g_headEntryBlend = std::min(1.0f, g_headEntryBlend + static_cast<float>(frameDt / 0.12));
            }
            headWeight     = g_headEntryBlend * g_headEntryBlend * (3.0f - 2.0f * g_headEntryBlend);
            hasHeadInstant = (headWeight > 0.001f);
        }

        const bool hasLiveDefPred = (livePred.kind == PredKind::DefaultOrbit) &&
                                    (std::fabs(livePred.dYaw) >= 1e-6f || std::fabs(livePred.dPitch) >= 1e-6f);

        if (!baseMoved && !hasLiveDefPred && !hasHeadInstant) {
            g_lastRenderedCamPose    = g_currPose;
            g_hasLastRenderedCamPose = true;
            ReprojectText3DEntities();
            SyncFirstPersonWeapon(camMgrBytes, g_currPose);
            return;
        }

        float alpha = g_frameAlpha;
        CamPose interp = g_currPose;
        if (baseMoved) {
            float posMove  = VecLen(VecSub(g_currPose.pos, g_prevPose.pos));
            float lookMove = VecLen(VecSub(g_currPose.lookAt, g_prevPose.lookAt));

            if (posMove <= lookMove * 0.35f) {
                interp.pos = VecLerp(g_prevPose.pos, g_currPose.pos, alpha);
                Vec3 prevVec = VecSub(g_prevPose.lookAt, g_prevPose.pos);
                Vec3 currVec = VecSub(g_currPose.lookAt, g_currPose.pos);
                float prevD = VecLen(prevVec);
                float currD = VecLen(currVec);
                Vec3 dir = SlerpDir(
                    VecNormalize(prevVec, { 0.0f, 0.0f, 1.0f }),
                    VecNormalize(currVec, { 0.0f, 0.0f, 1.0f }),
                    alpha);
                float d = prevD + (currD - prevD) * alpha;
                interp.lookAt = VecAdd(interp.pos, VecScale(dir, d));
            } else {
                interp.lookAt = VecLerp(g_prevPose.lookAt, g_currPose.lookAt, alpha);
                Vec3 prevOff = VecSub(g_prevPose.pos, g_prevPose.lookAt);
                Vec3 currOff = VecSub(g_currPose.pos, g_currPose.lookAt);
                float prevR = VecLen(prevOff);
                float currR = VecLen(currOff);
                Vec3 offDir = SlerpDir(
                    VecNormalize(prevOff, { 0.0f, 0.0f, -1.0f }),
                    VecNormalize(currOff, { 0.0f, 0.0f, -1.0f }),
                    alpha);
                float r = prevR + (currR - prevR) * alpha;
                interp.pos = VecAdd(interp.lookAt, VecScale(offDir, r));
            }

            interp.up = SlerpDir(
                VecNormalize(g_prevPose.up, { 0.0f, 1.0f, 0.0f }),
                VecNormalize(g_currPose.up, { 0.0f, 1.0f, 0.0f }),
                alpha);

            if (frustumChanged) {
                for (int i = 0; i < 6; ++i) {
                    interp.frustum[i] = g_prevPose.frustum[i] +
                        (g_currPose.frustum[i] - g_prevPose.frustum[i]) * alpha;
                }
            }
        }

        if (hasHeadInstant) {
            const float yFinal = headLive.aimYaw + g_smoothSwayYaw;
            const float pFinal = std::clamp(headLive.aimPitch + g_smoothSwayPitch, -1.48f, 1.48f);
            const float cp = std::cos(pFinal);
            Vec3 instantFwd = { -cp * std::sin(yFinal), std::sin(pFinal), -cp * std::cos(yFinal) };
            Vec3 curVec = VecSub(interp.lookAt, interp.pos);
            float d = std::max(1.0f, VecLen(curVec));
            Vec3 finalFwd = (headWeight >= 0.999f)
                ? instantFwd
                : SlerpDir(VecNormalize(curVec, instantFwd), instantFwd, headWeight);
            interp.lookAt = VecAdd(interp.pos, VecScale(finalFwd, d));
        } else if (hasLiveDefPred) {
            interp = ApplyPredictionToPose(interp, livePred);
        }

        WriteXCamPose(xcam, interp, frustumChanged);
        g_poseAppliedToRenderCam = true;
        g_frustumModified        = frustumChanged;
        g_lastAppliedXCam        = xcam;
        g_lastRenderedCamPose    = interp;
        g_hasLastRenderedCamPose = true;

        ReprojectText3DEntities();
        SyncFirstPersonWeapon(camMgrBytes, interp);
    }
}

namespace SmoothCamera {
    void Install(bool enabled, bool predictEnabled, MemUtil::LogFn log) {
        g_enabled                = false;
        g_predictEnabled         = false;
        g_sceneHooksActive       = false;
        g_wasPrimaryCamInControl = false;
        g_hasHeadTrueAim         = false;
        g_lastHeadWormIdx        = 0xFFFFFFFFu;
        g_headEntryBlend         = 0.0f;
        g_headEntryStartDist     = -1.0f;
        g_smoothSwayYaw          = 0.0f;
        g_smoothSwayPitch        = 0.0f;
        g_lastHeadFrameQpc.QuadPart = 0;
        g_aimPitchScale          = 0.0f;
        g_aimPitchMin            = -1.48f;
        g_aimPitchMax            =  1.48f;
        g_aimPitchClampDir       = 0;
        g_inText3DReproject      = false;
        g_inSyncFirstPerson      = false;
        g_fpWeaponRotModified    = false;
        g_hasLastRenderedCamPose = false;
        g_fpWeaponGfxInst        = nullptr;
        g_fpWormRootNode         = nullptr;
        g_fpWeapRootNode         = nullptr;
        g_hasPose                = false;
        g_inSceneCam             = false;
        g_tickPhaseQpcD          = 0.0;
        g_phaseMinErrSec         = 1e9;
        g_phaseErrCount          = 0;
        g_lastLogicTimeMs        = 0;
        g_hasLogicTime           = false;
        g_camMouseAccepted       = true;
        g_camMouseMissTicks      = 0;
        g_sceneInterpActive      = false;
        g_frameAlphaReady        = false;
        g_poseAppliedToRenderCam = false;
        g_frustumModified        = false;
        g_lastAppliedXCam        = nullptr;
        g_logicTickId            = 1;
        g_renderFrameId          = 1;
        g_frameAlpha             = 1.0f;
        ClearNodeCaches();

        if (!enabled) return;

        if (!QueryPerformanceFrequency(&g_qpcFreq) || g_qpcFreq.QuadPart <= 0) {
            if (log) log("[SmoothCamera] QPC unavailable, skipped");
            return;
        }

        static const BYTE expZCam[]       = { 0x56, 0x8B, 0x35, 0x70, 0xC3, 0x95, 0x00 };
        static const BYTE expApply[]      = { 0x6A, 0xFF, 0x68, 0x9B, 0x32, 0x7D, 0x00 };
        static const BYTE expAimPitch[]   = { 0x83, 0xEC, 0x0C, 0x53, 0x55, 0x56, 0x8B, 0xF1 };
        static const BYTE expWormMsg[]    = { 0x6A, 0xFF, 0x68, 0x48, 0x72, 0x7D, 0x00 };
        static const BYTE expWormPos[]    = { 0x83, 0xEC, 0x0C, 0x8B, 0x44, 0x24, 0x10 };
        static const BYTE expWormGfxUpd[] = { 0x83, 0xEC, 0x0C, 0x56, 0x8B, 0x74, 0x24, 0x14 };
        static const BYTE expWeapAccUpd[] = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x6A, 0xFF };
        static const BYTE expPayPos[]     = { 0x83, 0xEC, 0x0C, 0x53, 0x56, 0x8B, 0xF1 };
        static const BYTE expText3D[]     = { 0x83, 0xEC, 0x4C, 0x53, 0x55, 0x8B, 0x6C, 0x24, 0x58 };
        static const BYTE expHealthText[] = { 0x83, 0xEC, 0x6C, 0x53, 0x55, 0x8B, 0x6C, 0x24, 0x78 };
        static const BYTE expCullMat[]    = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08 };

        bool okZ = MemUtil::InstallDetour(
            VA_ZCAM_UPDATE_FUDGE, expZCam, sizeof(expZCam),
            reinterpret_cast<void*>(&Hook_ZCamUpdate),
            reinterpret_cast<void**>(&orig_ZCamUpdate), log);
        bool okA = MemUtil::InstallDetour(
            VA_APPLY_RENDER_CAMERA, expApply, sizeof(expApply),
            reinterpret_cast<void*>(&Hook_ApplyRenderCamera),
            reinterpret_cast<void**>(&orig_ApplyRenderCamera), log);

        if (okZ && okA) {
            bool okWorm = MemUtil::InstallDetour(
                VA_WORM_SET_VISUAL_POS, expWormPos, sizeof(expWormPos),
                reinterpret_cast<void*>(&Hook_WormSetVisualPos),
                reinterpret_cast<void**>(&orig_WormSetVisualPos), log);
            bool okWormGfx = MemUtil::InstallDetour(
                VA_WORM_GFX_UPDATE, expWormGfxUpd, sizeof(expWormGfxUpd),
                reinterpret_cast<void*>(&Hook_WormGfxUpdate),
                reinterpret_cast<void**>(&orig_WormGfxUpdate), log);
            bool okWeapAcc = MemUtil::InstallDetour(
                VA_WEAPON_ACC_UPDATE, expWeapAccUpd, sizeof(expWeapAccUpd),
                reinterpret_cast<void*>(&Hook_WeaponAccUpdate),
                reinterpret_cast<void**>(&orig_WeaponAccUpdate), log);
            bool okPayload = MemUtil::InstallDetour(
                VA_PAYLOAD_UPDATE_POS, expPayPos, sizeof(expPayPos),
                reinterpret_cast<void*>(&Hook_PayloadUpdatePos),
                reinterpret_cast<void**>(&orig_PayloadUpdatePos), log);
            bool okText3D = MemUtil::InstallDetour(
                VA_TEXT3D_UPDATE, expText3D, sizeof(expText3D),
                reinterpret_cast<void*>(&Hook_Text3DUpdate),
                reinterpret_cast<void**>(&orig_Text3DUpdate), log);
            bool okHealthText = MemUtil::InstallDetour(
                VA_HEALTH_TEXT3D_UPDATE, expHealthText, sizeof(expHealthText),
                reinterpret_cast<void*>(&Hook_HealthText3DUpdate),
                reinterpret_cast<void**>(&orig_HealthText3DUpdate), log);
            bool okCull = MemUtil::InstallDetour(
                VA_CULLSORT_XMATRIX, expCullMat, sizeof(expCullMat),
                reinterpret_cast<void*>(&Hook_CullSort_XMatrix),
                reinterpret_cast<void**>(&orig_CullSort_XMatrix), log);

            bool okAimPitch = false;
            bool okWormMsg  = false;
            if (predictEnabled) {
                okAimPitch = MemUtil::InstallDetour(
                    VA_AIM_PITCH_MOUSE, expAimPitch, sizeof(expAimPitch),
                    reinterpret_cast<void*>(&Hook_AimPitchMouse),
                    reinterpret_cast<void**>(&orig_AimPitchMouse), log);
                okWormMsg = MemUtil::InstallDetour(
                    VA_WORM_HANDLE_MSG, expWormMsg, sizeof(expWormMsg),
                    reinterpret_cast<void*>(&Hook_WormHandleMsg),
                    reinterpret_cast<void**>(&orig_WormHandleMsg), log);
                g_predictEnabled = true;
            }

            g_sceneHooksActive = (okWorm || okPayload || okText3D || okHealthText || okCull);
            g_enabled = true;
            if (log) {
                log("[SmoothCamera] 50 Hz -> display FPS interpolation active (cam=0x533C90/0x51BCE0, worm=0x5A00B0:%d, fpWeap=0x5A4740:%d/0x5941F0:%d, payload=0x57B3B0:%d, text3d=0x5FB4F0:%d/0x5EC860:%d, scene=0x6EBE38:%d, predict0ms=%d aimPitch=0x5452C0:%d wormYaw=0x5AC6E0:%d)",
                    okWorm ? 1 : 0, okWormGfx ? 1 : 0, okWeapAcc ? 1 : 0,
                    okPayload ? 1 : 0, okText3D ? 1 : 0, okHealthText ? 1 : 0, okCull ? 1 : 0,
                    g_predictEnabled ? 1 : 0, okAimPitch ? 1 : 0, okWormMsg ? 1 : 0);
            }
        } else if (log) {
            log("[SmoothCamera] Hook mismatch (zcam=%d apply=%d), disabled", okZ ? 1 : 0, okA ? 1 : 0);
        }
    }

    void RestoreLogicPose() {
        if (!g_enabled) return;
        RestoreRenderCamNow();
        g_frameAlphaReady = false;
    }
}
