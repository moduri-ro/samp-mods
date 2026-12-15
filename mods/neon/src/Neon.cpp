#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include "Config.h"
#include "SettingsMenu.h"
#include "../../tools/shared/ModuriD3D9ResetHook.h"

// ============================================================================
// Neon.asi by moduri.ro
//
// Modern GTA V Ground-Projected Underglow for SA-MP (models 18647-18652):
//   - Intercepts SA-MP vehicle-attached neon tubes (18647..18652) inside
//     CEntity::ProcessLightsForEntity (0x006FC7A0), suppressing their 22
//     blinding 40m omnidirectional point lights, star coronas & crude blobs.
//   - Projects high-resolution 256x256 procedural GTA V-style ground underglow
//     strictly beneath the vehicle via CShadows::StoreShadowToBeRendered
//     (SHADOW_ADDITIVE) — zero light bleed onto roofs, hoods, or buildings.
//   - Full support for single-color & merged dual-color neons (smooth center
//     blend), bikes & cars (reads exact vehicle CBoundingBox), day/night
//     adaptive brightness, live /modneon settings menu, and Proper Shaders.
//   - Leaves world-placed decorative neon objects (not attached to vehicles)
//     completely untouched.
// ============================================================================

#pragma comment(linker, "/EXPORT:neon_mod_info=_neon_mod_info@0")

extern "C" __declspec(dllexport) const char* __stdcall neon_mod_info()
{
    return "Neon.asi v1.0 by moduri.ro - Modern GTA V Ground-Projected Underglow for SA-MP";
}

namespace
{
    struct CVector3D
    {
        float x, y, z;
    };

    struct RwRasterPartial
    {
        void*    parent;
        uint8_t* cpPixels;
        uint8_t* palette;
        int32_t  width;
        int32_t  height;
        int32_t  depth;
        int32_t  stride;
        int16_t  nOffsetX;
        int16_t  nOffsetY;
        uint8_t  cType;
        uint8_t  cFlags;
        uint8_t  privateFlags;
        uint8_t  cFormat;
    };

    struct RwTexturePartial
    {
        RwRasterPartial* raster;
        void*            dict;
        void*            lInDictionary[2];
        char             name[32];
        char             mask[32];
        uint32_t         filterAddressing;
        int32_t          refCount;
    };

    struct CPoolRaw
    {
        uint8_t* m_pObjects;
        uint8_t* m_byteMap;
        int32_t  m_nSize;
        int32_t  m_nFirstFree;
        bool     m_bOwnsAllocations;
        bool     field_11;
    };

    struct CBoundingBoxRaw
    {
        CVector3D min;
        CVector3D max;
    };

    static constexpr int16_t MODEL_NEON_RED    = 18647;
    static constexpr int16_t MODEL_NEON_BLUE   = 18648;
    static constexpr int16_t MODEL_NEON_GREEN  = 18649;
    static constexpr int16_t MODEL_NEON_YELLOW = 18650;
    static constexpr int16_t MODEL_NEON_PINK   = 18651;
    static constexpr int16_t MODEL_NEON_WHITE  = 18652;

    static constexpr uint8_t  SHADOW_ADDITIVE           = 2;
    static constexpr uint32_t VEH_POOL_STRIDE           = 0xA18; // sizeof(CHeli)
    static constexpr int      RW_RASTER_TEX_8888        = 0x0504; // rwRASTERTYPETEXTURE (0x04) | rwRASTERFORMAT8888 (0x0500)
    static constexpr int      RW_RASTER_LOCK_WRITE      = 0x01;
    static constexpr uint32_t RW_FILTER_LIN_CLAMP_UV    = 0x00003302u; // rwFILTERLINEAR (2) | CLAMP U (3<<8) | CLAMP V (3<<12)
    static constexpr int      TEX_SIZE                  = 256;

    // GTA SA 1.0 US engine functions
    typedef RwRasterPartial*  (__cdecl* RwRasterCreateFn)(int32_t w, int32_t h, int32_t depth, int32_t flags);
    typedef int32_t           (__cdecl* RwRasterDestroyFn)(RwRasterPartial* raster);
    typedef uint8_t*          (__cdecl* RwRasterLockFn)(RwRasterPartial* raster, uint8_t level, int32_t lockMode);
    typedef RwRasterPartial*  (__cdecl* RwRasterUnlockFn)(RwRasterPartial* raster);
    typedef RwTexturePartial* (__cdecl* RwTextureCreateFn)(RwRasterPartial* raster);
    typedef int32_t           (__cdecl* RwTextureDestroyFn)(RwTexturePartial* texture);

    typedef void (__cdecl* StoreShadowFullFn)(
        uint8_t type, RwTexturePartial* texture, const CVector3D* posn,
        float topX, float topY, float rightX, float rightY,
        int16_t intensity, uint8_t red, uint8_t green, uint8_t blue,
        float zDistance, bool drawOnWater, float scale, void* realTimeShadow, bool drawOnBuildings);

    typedef void (__cdecl* AddPointLightFn)(
        uint8_t lightType, CVector3D pos, CVector3D dir, float radius,
        float r, float g, float b, uint8_t fogType, bool generateExtraShadows, void* entityAffected);

    typedef void (__thiscall* ProcessLightsForEntityFn)(void* self);
    typedef void (__thiscall* CObjectRenderFn)(void* self);
    typedef void (__cdecl* RenderStoredShadowsFn)();

    const RwRasterCreateFn  g_fnRwRasterCreate  = reinterpret_cast<RwRasterCreateFn>(0x007FB230);
    const RwRasterDestroyFn g_fnRwRasterDestroy = reinterpret_cast<RwRasterDestroyFn>(0x007FB020);
    const RwRasterLockFn    g_fnRwRasterLock    = reinterpret_cast<RwRasterLockFn>(0x007FB2D0);
    const RwRasterUnlockFn  g_fnRwRasterUnlock  = reinterpret_cast<RwRasterUnlockFn>(0x007FAEC0);
    const RwTextureCreateFn g_fnRwTextureCreate = reinterpret_cast<RwTextureCreateFn>(0x007F37C0);
    const RwTextureDestroyFn g_fnRwTextureDestroy = reinterpret_cast<RwTextureDestroyFn>(0x007F3820);
    const StoreShadowFullFn g_fnStoreShadow     = reinterpret_cast<StoreShadowFullFn>(0x00707390);
    const AddPointLightFn   g_fnAddPointLight   = reinterpret_cast<AddPointLightFn>(0x007000E0);

    HMODULE g_hSelf = nullptr;
    HANDLE  g_hInitThread = nullptr;
    volatile LONG g_bShuttingDown = 0;
    char g_logPath[MAX_PATH] = {};

    void* g_origProcessLightsForEntity = nullptr;
    void* g_origCObjectRender          = nullptr;
    void* g_origRenderStoredShadows    = nullptr;
    void* g_origDrawAfterFade          = reinterpret_cast<void*>(0x0058D490);

    // Procedural lightmap textures: 3 styles x 3 halves (0=Full, 1=Left, 2=Right) + 3 hot-core halves
    RwTexturePartial* g_styleTex[3][3] = {};
    RwTexturePartial* g_coreTex[3]     = {};
    bool              g_texturesBuilt  = false;

    struct VehicleNeonRecord
    {
        void*    pVehicle;
        int16_t  leftModel;
        int16_t  rightModel;
        uint32_t leftFrame;
        uint32_t rightFrame;
        uint32_t lastFrame;
    };

    static constexpr int MAX_TRACKED_VEHICLES = 64;
    VehicleNeonRecord g_vehNeons[MAX_TRACKED_VEHICLES] = {};
    int               g_vehNeonCount = 0;

    inline bool IsLikelyUserPtr(const void* ptr)
    {
        uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
        return addr >= 0x10000u && addr <= 0x7FFF0000u;
    }

    inline bool IsNeonModel(int16_t modelId)
    {
        return modelId >= MODEL_NEON_RED && modelId <= MODEL_NEON_WHITE;
    }

    void Log(const char* fmt, ...)
    {
        if (!Config::GetEnableLog() || g_logPath[0] == '\0')
            return;

        char buf[512];
        va_list va;
        va_start(va, fmt);
        vsnprintf(buf, sizeof(buf), fmt, va);
        va_end(va);

        OutputDebugStringA(buf);
        FILE* f = fopen(g_logPath, "a");
        if (f)
        {
            fputs(buf, f);
            fclose(f);
        }
    }

    // ------------------------------------------------------------------------
    // Thread-Safe Jump/Call Hook Helpers (Compatible with PoliceLights & SampFixes)
    // ------------------------------------------------------------------------
    struct ScopedHookMutex
    {
        HANDLE hMutex;
        ScopedHookMutex()
        {
            hMutex = CreateMutexA(nullptr, FALSE, "Local\\ModuriAsiHookMutex");
            if (hMutex)
                WaitForSingleObject(hMutex, 5000);
        }
        ~ScopedHookMutex()
        {
            if (hMutex)
            {
                ReleaseMutex(hMutex);
                CloseHandle(hMutex);
            }
        }
    };

    bool InstallJumpHook(void* targetAddr, void* detourAddr, void** outOrigTrampoline, size_t copyLen)
    {
        ScopedHookMutex lock;
        uint8_t* target = reinterpret_cast<uint8_t*>(targetAddr);
        DWORD oldProt = 0;
        if (!VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &oldProt))
            return false;

        // Chain cleanly if another mod (e.g. PoliceLights.asi) already installed a JMP here
        if (target[0] == 0xE9)
        {
            int32_t existingDisp = *reinterpret_cast<int32_t*>(target + 1);
            uint8_t* prevTarget = target + 5 + existingDisp;

            uint8_t* tramp = reinterpret_cast<uint8_t*>(
                VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
            if (!tramp)
            {
                VirtualProtect(target, 16, oldProt, &oldProt);
                return false;
            }
            tramp[0] = 0xE9;
            *reinterpret_cast<int32_t*>(tramp + 1) = static_cast<int32_t>(prevTarget - (tramp + 5));
            FlushInstructionCache(GetCurrentProcess(), tramp, 16);

            if (outOrigTrampoline)
                *outOrigTrampoline = tramp;

            *reinterpret_cast<int32_t*>(target + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
            FlushInstructionCache(GetCurrentProcess(), target, 16);
            VirtualProtect(target, 16, oldProt, &oldProt);
            return true;
        }

        uint8_t* tramp = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!tramp)
        {
            VirtualProtect(target, 16, oldProt, &oldProt);
            return false;
        }

        memcpy(tramp, target, copyLen);
        tramp[copyLen] = 0xE9;
        *reinterpret_cast<int32_t*>(tramp + copyLen + 1) =
            static_cast<int32_t>((target + copyLen) - (tramp + copyLen + 5));
        FlushInstructionCache(GetCurrentProcess(), tramp, 32);

        if (outOrigTrampoline)
            *outOrigTrampoline = tramp;

        target[0] = 0xE9;
        *reinterpret_cast<int32_t*>(target + 1) =
            static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
        for (size_t i = 5; i < copyLen; ++i)
            target[i] = 0x90;

        FlushInstructionCache(GetCurrentProcess(), target, 16);
        VirtualProtect(target, 16, oldProt, &oldProt);
        return true;
    }

    bool HookCall(void* callSite, void* newTarget, void** outOrigTarget)
    {
        HANDLE hMutex = CreateMutexA(nullptr, FALSE, "Local\\ModuriRo_GtaSaHookPatchMutex");
        if (hMutex)
            WaitForSingleObject(hMutex, 5000);

        uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
        DWORD oldProt = 0;
        bool ok = false;
        if (VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            if (p[0] == 0xE8)
            {
                int32_t disp = *reinterpret_cast<int32_t*>(p + 1);
                if (outOrigTarget)
                    *outOrigTarget = p + 5 + disp;

                int32_t newDisp = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
                *reinterpret_cast<int32_t*>(p + 1) = newDisp;
                FlushInstructionCache(GetCurrentProcess(), p, 5);
                ok = true;
            }
            VirtualProtect(p, 5, oldProt, &oldProt);
        }

        if (hMutex)
        {
            ReleaseMutex(hMutex);
            CloseHandle(hMutex);
        }
        return ok;
    }

    // ------------------------------------------------------------------------
    // Procedural 256x256 Modern GTA V Underglow Lightmap Generator
    // ------------------------------------------------------------------------
    inline float Smoothstep(float edge0, float edge1, float x)
    {
        float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    float EvaluateStyleMask(int style, float u, float v)
    {
        // Strict smooth zero-boundary vignette so texture edges never show a box seam
        const float edgeMask = Smoothstep(1.0f, 0.74f, fabsf(u)) * Smoothstep(1.0f, 0.62f, fabsf(v));
        if (edgeMask <= 0.0001f)
            return 0.0f;

        const float au = fabsf(u);
        const float av = fabsf(v);

        if (style == 0) // Undercar (Default: even saturated under-chassis & side-skirt pool, NO over-bright white line, NO front/rear spill)
        {
            // Lengthwise window strictly between wheel arches (tapers cleanly to 0 before bumpers)
            const float lenMask = Smoothstep(0.92f, 0.42f, av);
            // Even, smooth underbody pool with soft skirt edge (no sharp spike that clips HDR/ACES to white)
            const float outU = (std::max)(0.0f, au - 0.48f);
            const float bodyFill = expf(-outU * outU * 16.0f) * 0.84f;
            const float sideSoft = expf(-((au - 0.52f) * (au - 0.52f)) / 0.040f) * 0.16f;
            const float val = std::clamp((bodyFill + sideSoft) * lenMask, 0.0f, 1.0f);
            return val * edgeMask;
        }
        else if (style == 1) // Side Tubes (Two crisp left/right neon strips, darker center tunnel, NO front/rear)
        {
            const float dy = (std::max)(0.0f, av - 0.44f);
            const float dL2 = (u + 0.56f) * (u + 0.56f) * 1.45f + dy * dy * 1.30f;
            const float dR2 = (u - 0.56f) * (u - 0.56f) * 1.45f + dy * dy * 1.30f;
            const float barL = expf(-dL2 * 13.5f);
            const float barR = expf(-dR2 * 13.5f);
            const float val = std::clamp((barL + barR) * 0.90f, 0.0f, 1.0f);
            return val * edgeMask;
        }
        else // 4-Side Wrap (Optional full perimeter underbody glow)
        {
            const float rx = 0.48f;
            const float ry = 0.54f;
            const float corner = 0.14f;
            const float dx = (std::max)(0.0f, au - (rx - corner));
            const float dy = (std::max)(0.0f, av - (ry - corner));
            const float sd = sqrtf(dx * dx + dy * dy) - corner;
            const float outDist = (std::max)(0.0f, sd);
            return expf(-outDist * outDist * 14.0f) * edgeMask;
        }
    }

    float EvaluateCoreMask(float u, float v)
    {
        const float edgeMask = Smoothstep(1.0f, 0.78f, fabsf(u)) * Smoothstep(1.0f, 0.66f, fabsf(v));
        if (edgeMask <= 0.0001f)
            return 0.0f;

        const float au = fabsf(u);
        const float av = fabsf(v);
        // Tight side-only LED tube highlight under rocker panels (zero front/rear protrusion)
        const float sideStrip = expf(-((au - 0.54f) * (au - 0.54f)) / 0.010f) * Smoothstep(0.76f, 0.40f, av);
        return std::clamp(sideStrip, 0.0f, 1.0f) * edgeMask;
    }

    RwTexturePartial* CreateLightmapTexture(int style, bool isCore, int halfMode)
    {
        // halfMode: 0 = Full, 1 = Left Half (u < 0), 2 = Right Half (u > 0)
        RwRasterPartial* raster = g_fnRwRasterCreate(TEX_SIZE, TEX_SIZE, 32, RW_RASTER_TEX_8888);
        if (!raster)
            return nullptr;

        uint8_t* pixels = g_fnRwRasterLock(raster, 0, RW_RASTER_LOCK_WRITE);
        if (!pixels)
        {
            g_fnRwRasterDestroy(raster);
            return nullptr;
        }

        const int stride = (raster->stride > 0) ? raster->stride : (TEX_SIZE * 4);
        for (int py = 0; py < TEX_SIZE; ++py)
        {
            const float v = ((static_cast<float>(py) + 0.5f) / static_cast<float>(TEX_SIZE)) * 2.0f - 1.0f;
            uint8_t* row = pixels + py * stride;
            for (int px = 0; px < TEX_SIZE; ++px)
            {
                const float u = ((static_cast<float>(px) + 0.5f) / static_cast<float>(TEX_SIZE)) * 2.0f - 1.0f;
                float val = isCore ? EvaluateCoreMask(u, v) : EvaluateStyleMask(style, u, v);

                if (halfMode == 1)
                    val *= Smoothstep(0.22f, -0.22f, u);
                else if (halfMode == 2)
                    val *= Smoothstep(-0.22f, 0.22f, u);

                // Subtle gamma curve for silky additive falloff on dark asphalt
                val = powf(std::clamp(val, 0.0f, 1.0f), 1.15f);
                const uint8_t b = static_cast<uint8_t>(std::clamp(static_cast<int>(val * 255.0f + 0.5f), 0, 255));
                row[px * 4 + 0] = b;
                row[px * 4 + 1] = b;
                row[px * 4 + 2] = b;
                row[px * 4 + 3] = b;
            }
        }

        g_fnRwRasterUnlock(raster);

        RwTexturePartial* tex = g_fnRwTextureCreate(raster);
        if (!tex)
        {
            g_fnRwRasterDestroy(raster);
            return nullptr;
        }

        tex->filterAddressing = RW_FILTER_LIN_CLAMP_UV;
        snprintf(tex->name, sizeof(tex->name), "neon_%s_%d_%d", isCore ? "c" : "s", style, halfMode);
        return tex;
    }

    void EnsureTextures()
    {
        if (g_texturesBuilt)
            return;

        for (int s = 0; s < 3; ++s)
        {
            for (int h = 0; h < 3; ++h)
                g_styleTex[s][h] = CreateLightmapTexture(s, false, h);
        }
        for (int h = 0; h < 3; ++h)
            g_coreTex[h] = CreateLightmapTexture(0, true, h);

        g_texturesBuilt = true;
        Log("[Neon] Generated 12 procedural 256x256 GTA V underglow lightmaps.\n");
    }

    void ReleaseTextures()
    {
        for (int s = 0; s < 3; ++s)
        {
            for (int h = 0; h < 3; ++h)
            {
                if (g_styleTex[s][h])
                {
                    g_fnRwTextureDestroy(g_styleTex[s][h]);
                    g_styleTex[s][h] = nullptr;
                }
            }
        }
        for (int h = 0; h < 3; ++h)
        {
            if (g_coreTex[h])
            {
                g_fnRwTextureDestroy(g_coreTex[h]);
                g_coreTex[h] = nullptr;
            }
        }
        g_texturesBuilt = false;
    }

    // ------------------------------------------------------------------------
    // Neon Color Palette (Modern LED Balanced vs Vanilla SA-MP)
    // ------------------------------------------------------------------------
    struct RgbColor { float r, g, b; };

    RgbColor GetNeonColor(int16_t modelId)
    {
        const bool vanilla = (Config::GetColorMode() == 1);
        switch (modelId)
        {
        case MODEL_NEON_RED:
            return RgbColor{ 255.0f,   0.0f,   0.0f };
        case MODEL_NEON_BLUE:
            return vanilla ? RgbColor{   0.0f,   0.0f, 255.0f } : RgbColor{   0.0f,  58.0f, 255.0f };
        case MODEL_NEON_GREEN:
            return vanilla ? RgbColor{   0.0f, 255.0f,   0.0f } : RgbColor{   0.0f, 255.0f,  18.0f };
        case MODEL_NEON_YELLOW:
            return vanilla ? RgbColor{ 255.0f, 255.0f,   0.0f } : RgbColor{ 255.0f, 195.0f,   0.0f };
        case MODEL_NEON_PINK:
            return vanilla ? RgbColor{ 255.0f,   0.0f, 255.0f } : RgbColor{ 255.0f,   0.0f, 185.0f };
        case MODEL_NEON_WHITE:
            return vanilla ? RgbColor{ 255.0f, 255.0f, 255.0f } : RgbColor{ 230.0f, 238.0f, 255.0f };
        default:
            return RgbColor{ 255.0f, 255.0f, 255.0f };
        }
    }

    // ------------------------------------------------------------------------
    // Entity / Vehicle Geometry Helpers
    // ------------------------------------------------------------------------
    bool GetEntityTransform(const void* pEntity, CVector3D& outPos, CVector3D& outRight, CVector3D& outFwd, CVector3D& outUp)
    {
        if (!pEntity || !IsLikelyUserPtr(pEntity))
            return false;

        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(pEntity);
        const void* pMat = *reinterpret_cast<void* const*>(bytes + 0x14); // CPlaceable::m_matrix
        if (pMat && IsLikelyUserPtr(pMat))
        {
            const float* m = reinterpret_cast<const float*>(pMat);
            outRight = { m[0],  m[1],  m[2]  };
            outFwd   = { m[4],  m[5],  m[6]  };
            outUp    = { m[8],  m[9],  m[10] };
            outPos   = { m[12], m[13], m[14] };
            return true;
        }

        const float* pos = reinterpret_cast<const float*>(bytes + 0x04);
        const float heading = *reinterpret_cast<const float*>(bytes + 0x10);
        const float c = cosf(heading);
        const float s = sinf(heading);
        outPos   = { pos[0], pos[1], pos[2] };
        outRight = {  c,  s, 0.0f };
        outFwd   = { -s,  c, 0.0f };
        outUp    = { 0.0f, 0.0f, 1.0f };
        return true;
    }

    bool GetEntityBoundingBox(const void* pEntity, CBoundingBoxRaw& outBox)
    {
        outBox = { { -1.0f, -2.2f, -0.8f }, { 1.0f, 2.2f, 0.8f } };
        if (!pEntity || !IsLikelyUserPtr(pEntity))
            return false;

        const int16_t modelId = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(pEntity) + 0x22);
        if (modelId < 0 || modelId >= 20000)
            return false;

        // Read ms_modelInfoPtrs pointer dynamically from CStreaming::RequestModelStream (limit-adjuster safe)
        void** const* ppModelTable = reinterpret_cast<void** const*>(0x0040CD67);
        void** modelTable = *ppModelTable;
        if (!modelTable || !IsLikelyUserPtr(modelTable))
            return false;

        const uint8_t* pModelInfo = reinterpret_cast<const uint8_t*>(modelTable[modelId]);
        if (!pModelInfo || !IsLikelyUserPtr(pModelInfo))
            return false;

        const uint8_t* pColModel = *reinterpret_cast<const uint8_t* const*>(pModelInfo + 0x14);
        if (!pColModel || !IsLikelyUserPtr(pColModel))
            return false;

        outBox = *reinterpret_cast<const CBoundingBoxRaw*>(pColModel);
        return true;
    }

    bool IsVehiclePointerAlive(const void* pVehicle)
    {
        if (!pVehicle || !IsLikelyUserPtr(pVehicle))
            return false;

        const CPoolRaw* vehPool = *reinterpret_cast<CPoolRaw* const*>(0x00B74494);
        if (!vehPool || !IsLikelyUserPtr(vehPool) || !vehPool->m_pObjects || !vehPool->m_byteMap || vehPool->m_nSize <= 0)
            return false;

        const uintptr_t base = reinterpret_cast<uintptr_t>(vehPool->m_pObjects);
        const uintptr_t addr = reinterpret_cast<uintptr_t>(pVehicle);
        if (addr < base)
            return false;

        const uintptr_t diff = addr - base;
        if ((diff % VEH_POOL_STRIDE) != 0)
            return false;

        const int32_t idx = static_cast<int32_t>(diff / VEH_POOL_STRIDE);
        if (idx < 0 || idx >= vehPool->m_nSize)
            return false;

        return (vehPool->m_byteMap[idx] & 0x80) == 0;
    }

    // Matches a neon CObject (18647..18652) to its parent CVehicle by testing vehicle-local bounding box
    void* FindParentVehicleForNeon(const CVector3D& objPos, float& outLocalX)
    {
        outLocalX = 0.0f;
        const CPoolRaw* vehPool = *reinterpret_cast<CPoolRaw* const*>(0x00B74494);
        if (!vehPool || !IsLikelyUserPtr(vehPool) || !vehPool->m_pObjects || !vehPool->m_byteMap || vehPool->m_nSize <= 0)
            return nullptr;

        void* bestVeh = nullptr;
        float bestDistSq = 25.0f; // 5.0m quick reject
        float bestLx = 0.0f;

        for (int32_t i = 0; i < vehPool->m_nSize; ++i)
        {
            if (vehPool->m_byteMap[i] & 0x80)
                continue;

            void* pVeh = vehPool->m_pObjects + static_cast<size_t>(i) * VEH_POOL_STRIDE;
            CVector3D vPos, vRight, vFwd, vUp;
            if (!GetEntityTransform(pVeh, vPos, vRight, vFwd, vUp))
                continue;

            const float dx = objPos.x - vPos.x;
            const float dy = objPos.y - vPos.y;
            const float dz = objPos.z - vPos.z;
            const float distSq = dx * dx + dy * dy + dz * dz;
            if (distSq >= bestDistSq)
                continue;

            // Project into vehicle local coordinates
            const float lx = dx * vRight.x + dy * vRight.y + dz * vRight.z;
            const float ly = dx * vFwd.x   + dy * vFwd.y   + dz * vFwd.z;
            const float lz = dx * vUp.x    + dy * vUp.y    + dz * vUp.z;

            CBoundingBoxRaw bb;
            GetEntityBoundingBox(pVeh, bb);

            // Attached neons sit beneath or inside the chassis footprint (even for bikes / custom offsets)
            if (lx >= bb.min.x - 0.65f && lx <= bb.max.x + 0.65f &&
                ly >= bb.min.y - 0.65f && ly <= bb.max.y + 0.65f &&
                lz >= bb.min.z - 0.85f && lz <= bb.max.z + 0.35f)
            {
                bestDistSq = distSq;
                bestVeh = pVeh;
                bestLx = lx;
            }
        }

        outLocalX = bestLx;
        return bestVeh;
    }

    void RecordVehicleNeon(void* pVeh, int16_t modelId, float localX, uint32_t curFrame)
    {
        int slot = -1;
        int oldestSlot = 0;
        uint32_t oldestAge = 0;

        for (int i = 0; i < g_vehNeonCount; ++i)
        {
            if (g_vehNeons[i].pVehicle == pVeh)
            {
                slot = i;
                break;
            }
            uint32_t age = curFrame - g_vehNeons[i].lastFrame;
            if (age > oldestAge)
            {
                oldestAge = age;
                oldestSlot = i;
            }
        }

        if (slot == -1)
        {
            if (g_vehNeonCount < MAX_TRACKED_VEHICLES)
                slot = g_vehNeonCount++;
            else
                slot = oldestSlot;

            g_vehNeons[slot] = {};
            g_vehNeons[slot].pVehicle = pVeh;
        }

        VehicleNeonRecord& rec = g_vehNeons[slot];
        rec.lastFrame = curFrame;

        if (localX < -0.05f)
        {
            rec.leftModel = modelId;
            rec.leftFrame = curFrame;
        }
        else if (localX > 0.05f)
        {
            rec.rightModel = modelId;
            rec.rightFrame = curFrame;
        }
        else
        {
            // Center-mounted single neon (e.g. motorcycle with 1 neon)
            rec.leftModel  = modelId;
            rec.rightModel = modelId;
            rec.leftFrame  = curFrame;
            rec.rightFrame = curFrame;
        }
    }

    float ComputeDayNightMultiplier()
    {
        if (!Config::GetDaytimeDimming())
            return 1.0f;

        const uint8_t hour   = *reinterpret_cast<const uint8_t*>(0x00B70153); // CClock::ms_nGameClockHours
        const uint8_t minute = *reinterpret_cast<const uint8_t*>(0x00B70152); // CClock::ms_nGameClockMinutes
        const float h = static_cast<float>(hour) + static_cast<float>(minute) / 60.0f;

        // Full 1.00x intensity at night (20:00..05:00), smooth ramp down to 0.62x in midday sunlight (08:00..17:00)
        if (h >= 20.0f || h < 5.0f)
            return 1.00f;
        if (h >= 8.0f && h <= 17.0f)
            return 0.62f;
        if (h >= 5.0f && h < 8.0f)
        {
            float t = (h - 5.0f) / 3.0f;
            return 1.00f - 0.38f * t;
        }
        // 17:00 .. 20:00 dusk ramp up
        float t = (h - 17.0f) / 3.0f;
        return 0.62f + 0.38f * t;
    }

    float ComputePulseMultiplier()
    {
        if (!Config::GetBreathingPulse())
            return 1.0f;

        const float sec = static_cast<float>(GetTickCount() % 1000000u) * 0.001f;
        // Gentle luxury breathing curve (0.68 .. 1.00, 3.2s cycle)
        return 0.84f + 0.16f * sinf(sec * 1.9635f);
    }

    void EmitUnderglowPass(RwTexturePartial* tex, const CVector3D& posn,
                           float frontX, float frontY, float sideX, float sideY,
                           const RgbColor& col, float intensityMul, float zDist)
    {
        if (!tex)
            return;

        // Guard GTA SA's 48-slot shadow table (CShadows::ShadowsStoredToBeRendered @ 0xC403DC)
        const uint16_t storedCount = *reinterpret_cast<const uint16_t*>(0x00C403DC);
        if (storedCount >= 46)
            return;

        const uint8_t r = static_cast<uint8_t>(std::clamp(static_cast<int>(col.r * intensityMul + 0.5f), 0, 255));
        const uint8_t g = static_cast<uint8_t>(std::clamp(static_cast<int>(col.g * intensityMul + 0.5f), 0, 255));
        const uint8_t b = static_cast<uint8_t>(std::clamp(static_cast<int>(col.b * intensityMul + 0.5f), 0, 255));
        if (r == 0 && g == 0 && b == 0)
            return;

        g_fnStoreShadow(
            SHADOW_ADDITIVE,
            tex,
            &posn,
            frontX, frontY,
            sideX, sideY,
            255,
            r, g, b,
            zDist,
            true,    // drawOnWater
            1.0f,    // scale
            nullptr, // realTimeShadow
            true     // drawOnBuildings (bridges, parking decks, custom SA-MP roads)
        );
    }

    void RenderAllVehicleUnderglows()
    {
        if (!Config::GetEnabled() || g_vehNeonCount == 0)
            return;

        EnsureTextures();

        const uint32_t curFrame = *reinterpret_cast<const uint32_t*>(0x00B7CB4C); // CTimer::m_FrameCounter
        const int style = std::clamp(Config::GetGlowStyle(), 0, 2);
        const float brightness  = Config::GetBrightness();
        const float widthMult   = Config::GetWidthSpread();
        const float lengthMult  = Config::GetLengthSpread();
        const float coreMul     = Config::GetHotCore() ? Config::GetCoreIntensity() : 0.0f;
        const float projDepth   = Config::GetProjectionDepth();
        const bool  rimBounce   = Config::GetRimBounce();

        const float envMul = ComputeDayNightMultiplier() * ComputePulseMultiplier();
        // Keep peak luminance cleanly below Proper Shaders ACES/Bloom white-clip threshold (~0.70)
        // so Red/Blue/Green/Pink stay 100% pure & saturated with zero white/yellow desaturation.
        const float mainIntensity = std::clamp(brightness * 0.50f * envMul, 0.0f, 0.95f);
        const float coreIntensity = std::clamp(brightness * coreMul * 0.42f * envMul, 0.0f, 0.60f);

        // Compact dead / expired records while rendering active ones
        int writeIdx = 0;
        for (int i = 0; i < g_vehNeonCount; ++i)
        {
            VehicleNeonRecord rec = g_vehNeons[i];

            // Expire if not seen for > 4 frames or if vehicle was destroyed/unstreamed
            if ((curFrame - rec.lastFrame) > 4 || !IsVehiclePointerAlive(rec.pVehicle))
                continue;

            g_vehNeons[writeIdx++] = rec;

            // Resolve active left / right colors (with short grace window for frustum-clipped side tubes)
            const bool hasLeft  = (rec.leftModel != 0)  && ((curFrame - rec.leftFrame)  <= 6);
            const bool hasRight = (rec.rightModel != 0) && ((curFrame - rec.rightFrame) <= 6);
            if (!hasLeft && !hasRight)
                continue;

            const int16_t leftId  = hasLeft  ? rec.leftModel  : rec.rightModel;
            const int16_t rightId = hasRight ? rec.rightModel : rec.leftModel;
            const bool dualColor  = (leftId != rightId);

            CVector3D vPos, vRight, vFwd, vUp;
            if (!GetEntityTransform(rec.pVehicle, vPos, vRight, vFwd, vUp))
                continue;

            // Skip cars flipped completely upside-down (underglow pointing at the sky shouldn't project downward through the roof)
            if (vUp.z < 0.25f)
                continue;

            CBoundingBoxRaw bb;
            GetEntityBoundingBox(rec.pVehicle, bb);

            // Compute exact footprint from vehicle bounding box
            const float centerLocalX = (bb.min.x + bb.max.x) * 0.5f;
            const float centerLocalY = (bb.min.y + bb.max.y) * 0.5f;
            const float baseHalfW = std::clamp((bb.max.x - bb.min.x) * 0.5f, 0.58f, 2.20f);
            const float baseHalfL = std::clamp((bb.max.y - bb.min.y) * 0.5f, 1.05f, 5.50f);

            // Project from lower-chassis height (~0.55m above tires): safely catches ramps/curbs/slopes
            // while never projecting onto high ledges or vehicle roofs (CShadows only projects onto world ground).
            const float underZ = bb.min.z + 0.55f;
            CVector3D underPos = {
                vPos.x + vRight.x * centerLocalX + vFwd.x * centerLocalY + vUp.x * underZ,
                vPos.y + vRight.y * centerLocalX + vFwd.y * centerLocalY + vUp.y * underZ,
                vPos.z + vRight.z * centerLocalX + vFwd.z * centerLocalY + vUp.z * underZ
            };
            const float effectiveZDist = projDepth + 0.55f;

            const float halfW = baseHalfW * widthMult;
            const float halfL = baseHalfL * lengthMult;

            // Horizontal projection basis vectors aligned to vehicle heading
            float fx = vFwd.x;
            float fy = vFwd.y;
            float fLen = sqrtf(fx * fx + fy * fy);
            if (fLen < 0.001f) continue;
            fx /= fLen;
            fy /= fLen;

            // Orthogonal horizontal right vector in GTA SA (+X right when +Y forward: right = (+fy, -fx))
            const float rx = fy;
            const float ry = -fx;

            const float frontX = fx * halfL;
            const float frontY = fy * halfL;
            const float sideX  = rx * halfW;
            const float sideY  = ry * halfW;

            // Budget check: drop hot-core pass automatically if scene is packed with shadows
            const uint16_t storedCount = *reinterpret_cast<const uint16_t*>(0x00C403DC);
            const bool allowCore = (coreIntensity > 0.02f) && (storedCount < 38);

            if (!dualColor)
            {
                const RgbColor col = GetNeonColor(leftId);
                EmitUnderglowPass(g_styleTex[style][0], underPos, frontX, frontY, sideX, sideY, col, mainIntensity, effectiveZDist);

                if (allowCore)
                {
                    // Pure saturated LED strip core directly under the rocker panels (zero white washout!)
                    EmitUnderglowPass(g_coreTex[0], underPos,
                                      frontX * 0.92f, frontY * 0.92f,
                                      sideX * 0.88f,  sideY * 0.88f,
                                      col, coreIntensity, effectiveZDist * 0.85f);
                }

                if (rimBounce && g_fnAddPointLight)
                {
                    // Optional very subtle, ultra-low-Z tight radius bounce (never reaches the roof)
                    CVector3D bouncePos = { underPos.x, underPos.y, underPos.z - 0.35f };
                    CVector3D zeroDir   = { 0.0f, 0.0f, 0.0f };
                    const float pMul = 0.22f * brightness * envMul / 255.0f;
                    g_fnAddPointLight(0, bouncePos, zeroDir, 1.85f, col.r * pMul, col.g * pMul, col.b * pMul, 0, false, nullptr);
                }
            }
            else
            {
                // Dual-color merged neon: seamless left + right half additive projection
                const RgbColor colL = GetNeonColor(leftId);
                const RgbColor colR = GetNeonColor(rightId);

                EmitUnderglowPass(g_styleTex[style][1], underPos, frontX, frontY, sideX, sideY, colL, mainIntensity, effectiveZDist);
                EmitUnderglowPass(g_styleTex[style][2], underPos, frontX, frontY, sideX, sideY, colR, mainIntensity, effectiveZDist);

                if (allowCore && (*reinterpret_cast<const uint16_t*>(0x00C403DC) < 42))
                {
                    // Pure saturated dual-color LED strip cores (zero white washout!)
                    EmitUnderglowPass(g_coreTex[1], underPos,
                                      frontX * 0.92f, frontY * 0.92f,
                                      sideX * 0.88f,  sideY * 0.88f,
                                      colL, coreIntensity, effectiveZDist * 0.85f);
                    EmitUnderglowPass(g_coreTex[2], underPos,
                                      frontX * 0.92f, frontY * 0.92f,
                                      sideX * 0.88f,  sideY * 0.88f,
                                      colR, coreIntensity, effectiveZDist * 0.85f);
                }

                if (rimBounce && g_fnAddPointLight)
                {
                    CVector3D zeroDir = { 0.0f, 0.0f, 0.0f };
                    const float pMul = 0.18f * brightness * envMul / 255.0f;
                    CVector3D posL = { underPos.x - rx * (baseHalfW * 0.55f), underPos.y - ry * (baseHalfW * 0.55f), underPos.z - 0.35f };
                    CVector3D posR = { underPos.x + rx * (baseHalfW * 0.55f), underPos.y + ry * (baseHalfW * 0.55f), underPos.z - 0.35f };
                    g_fnAddPointLight(0, posL, zeroDir, 1.55f, colL.r * pMul, colL.g * pMul, colL.b * pMul, 0, false, nullptr);
                    g_fnAddPointLight(0, posR, zeroDir, 1.55f, colR.r * pMul, colR.g * pMul, colR.b * pMul, 0, false, nullptr);
                }
            }
        }
        g_vehNeonCount = writeIdx;
    }

    // ------------------------------------------------------------------------
    // Hook 1: CEntity::ProcessLightsForEntity (0x006FC7A0)
    // Intercepts vehicle-attached SA-MP neons (18647-18652) & suppresses their
    // ugly 2DFX 40m point lights, floating coronas, and overlapping blobs.
    // ------------------------------------------------------------------------
    void __fastcall Hook_ProcessLightsForEntity(void* self, void* /*edx*/)
    {
        if (Config::GetEnabled() && self && IsLikelyUserPtr(self))
        {
            const int16_t modelId = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(self) + 0x22);
            if (IsNeonModel(modelId))
            {
                CVector3D objPos, r, f, u;
                if (GetEntityTransform(self, objPos, r, f, u))
                {
                    float localX = 0.0f;
                    void* pParentVeh = FindParentVehicleForNeon(objPos, localX);
                    if (pParentVeh)
                    {
                        const uint32_t curFrame = *reinterpret_cast<const uint32_t*>(0x00B7CB4C);
                        RecordVehicleNeon(pParentVeh, modelId, localX, curFrame);
                        // Suppress native 2DFX spam completely for this vehicle neon!
                        return;
                    }
                }
            }
        }

        if (g_origProcessLightsForEntity)
            reinterpret_cast<ProcessLightsForEntityFn>(g_origProcessLightsForEntity)(self);
    }

    // ------------------------------------------------------------------------
    // Hook 1b: CObject::Render (0x0059F180)
    // Suppresses the physical glowing 3D neon tube mesh on vehicle-attached
    // neons (18647-18652) so the bright tube bar never creates a white line
    // underneath the car, while keeping world decorative neons visible.
    // ------------------------------------------------------------------------
    void __fastcall Hook_CObject_Render(void* self, void* /*edx*/)
    {
        if (Config::GetEnabled() && self && IsLikelyUserPtr(self))
        {
            const int16_t modelId = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(self) + 0x22);
            if (IsNeonModel(modelId))
            {
                CVector3D objPos, r, f, u;
                if (GetEntityTransform(self, objPos, r, f, u))
                {
                    float localX = 0.0f;
                    void* pParentVeh = FindParentVehicleForNeon(objPos, localX);
                    if (pParentVeh)
                    {
                        const uint32_t curFrame = *reinterpret_cast<const uint32_t*>(0x00B7CB4C);
                        RecordVehicleNeon(pParentVeh, modelId, localX, curFrame);
                        // Skip rendering the physical tube mesh & its 2DFX lights
                        return;
                    }
                }
            }
        }

        if (g_origCObjectRender)
            reinterpret_cast<CObjectRenderFn>(g_origCObjectRender)(self);
    }

    // ------------------------------------------------------------------------
    // Hook 2: CShadows::RenderStoredShadows (0x0070A960)
    // Emits crisp GTA V ground-projected underglow shadows right before GTA SA
    // renders the ground shadow/light-decal pass.
    // ------------------------------------------------------------------------
    void __cdecl Hook_RenderStoredShadows()
    {
        __try
        {
            RenderAllVehicleUnderglows();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }

        if (g_origRenderStoredShadows)
            reinterpret_cast<RenderStoredShadowsFn>(g_origRenderStoredShadows)();
    }

    // ------------------------------------------------------------------------
    // Hook 3: Post-Fade Render (0x0053EBA2) — SettingsMenu UI
    // ------------------------------------------------------------------------
    void __cdecl Hook_DrawAfterFade()
    {
        if (g_origDrawAfterFade)
            reinterpret_cast<void(__cdecl*)()>(g_origDrawAfterFade)();
        else
            reinterpret_cast<void(__cdecl*)()>(0x0058D490)();

        if (SettingsMenu::ShouldSuppressEscPause())
        {
            *reinterpret_cast<uint8_t*>(0x00BA67A4) = 0; // FrontEndMenuManager.m_bMenuActive
            *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;        // CTimer::m_UserPause
            *reinterpret_cast<int16_t*>(0x00B72CA0) = 0;        // CPad ESC key
        }

        SettingsMenu::Render();
    }

    // ------------------------------------------------------------------------
    // Init Thread
    // ------------------------------------------------------------------------
    DWORD WINAPI InitThread(LPVOID)
    {
        HMODULE hSamp = nullptr;
        for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
        {
            hSamp = GetModuleHandleA("samp.dll");
            if (hSamp) break;
            Sleep(50);
        }
        if (!hSamp || g_bShuttingDown)
            return 0;

        Sleep(200);
        if (g_bShuttingDown)
            return 0;

        SettingsMenu::Initialize();
        HookCall(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origDrawAfterFade);
        ModuriD3D9Reset::Install(&SettingsMenu::OnLostDevice, &SettingsMenu::OnResetDevice);

        if (InstallJumpHook(reinterpret_cast<void*>(0x006FC7A0), &Hook_ProcessLightsForEntity, &g_origProcessLightsForEntity, 6))
            Log("[Neon] Hooked CEntity::ProcessLightsForEntity @ 0x006FC7A0\n");
        else
            Log("[Neon] ERROR: Failed to hook 0x006FC7A0\n");

        if (InstallJumpHook(reinterpret_cast<void*>(0x0059F180), &Hook_CObject_Render, &g_origCObjectRender, 9))
            Log("[Neon] Hooked CObject::Render @ 0x0059F180\n");
        else
            Log("[Neon] ERROR: Failed to hook 0x0059F180\n");

        if (InstallJumpHook(reinterpret_cast<void*>(0x0070A960), &Hook_RenderStoredShadows, &g_origRenderStoredShadows, 6))
            Log("[Neon] Hooked CShadows::RenderStoredShadows @ 0x0070A960\n");
        else
            Log("[Neon] ERROR: Failed to hook 0x0070A960\n");

        return 0;
    }

    bool QueryVehicleNeon(const void* pVehicle, float* outLeftRgb, float* outRightRgb, float* outIntensity)
    {
        if (!pVehicle || !Config::GetEnabled())
            return false;

        const uint32_t curFrame = *reinterpret_cast<const uint32_t*>(0x00B7CB4C);
        for (int i = 0; i < g_vehNeonCount; ++i)
        {
            const VehicleNeonRecord& rec = g_vehNeons[i];
            if (rec.pVehicle != pVehicle)
                continue;
            if ((curFrame - rec.lastFrame) > 6)
                return false;

            const bool hasLeft  = (rec.leftModel != 0)  && ((curFrame - rec.leftFrame)  <= 6);
            const bool hasRight = (rec.rightModel != 0) && ((curFrame - rec.rightFrame) <= 6);
            if (!hasLeft && !hasRight)
                return false;

            const int16_t leftId  = hasLeft  ? rec.leftModel  : rec.rightModel;
            const int16_t rightId = hasRight ? rec.rightModel : rec.leftModel;
            const RgbColor colL = GetNeonColor(leftId);
            const RgbColor colR = GetNeonColor(rightId);

            if (outLeftRgb)
            {
                outLeftRgb[0] = colL.r / 255.0f;
                outLeftRgb[1] = colL.g / 255.0f;
                outLeftRgb[2] = colL.b / 255.0f;
            }
            if (outRightRgb)
            {
                outRightRgb[0] = colR.r / 255.0f;
                outRightRgb[1] = colR.g / 255.0f;
                outRightRgb[2] = colR.b / 255.0f;
            }
            if (outIntensity)
            {
                *outIntensity = std::clamp(Config::GetBrightness(), 0.20f, 1.80f);
            }
            return true;
        }
        return false;
    }
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_GetVehicleNeon(
    const void* pVehicle, float* outLeftRgb, float* outRightRgb, float* outIntensity)
{
    return QueryVehicleNeon(pVehicle, outLeftRgb, outRightRgb, outIntensity);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        Config::Load();
        snprintf(g_logPath, sizeof(g_logPath), "%s\\Neon.log", Config::GetModuleDir());
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        ModuriD3D9Reset::Disable();
        SettingsMenu::Shutdown();
        ReleaseTextures();
        if (g_hInitThread)
        {
            CloseHandle(g_hInitThread);
            g_hInitThread = nullptr;
        }
    }
    return TRUE;
}
