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

// ============================================================================
// PoliceLights.asi by moduri.ro
//
// Dynamic Emergency Vehicle Lights & Coronas:
//   - Detects attached emergency light objects (19419 / 19420 lightbars) on faction/police cars.
//   - Projects real-time dynamic red & blue point lights (CPointLights)
//     onto vehicle body, road, and nearby walls with deferred reflections.
//   - Renders high-intensity soft strobe coronas (CCoronas) with realistic
//     quad-pulse alternating flash patterns.
//   - Applies 4-state animated 512x256 HD lightbar lens texture.
//
// Supports SA-MP 0.3.7-R1, R2, R3, R3-1, R4, R4-2, R5-1, and 0.3.DL-R1.
// ============================================================================

#pragma comment(linker, "/EXPORT:police_lights_info=_police_lights_info@0")

extern "C" __declspec(dllexport) const char* __stdcall police_lights_info()
{
    return "PoliceLights.asi v1.0 by moduri.ro - Emergency Police Lights & HD Lightbar";
}

// ----------------------------------------------------------------------------
// RenderWare 3.6 & GTA SA 1.0 US Data Structures
// ----------------------------------------------------------------------------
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
    uint8_t* originalPixels;
    int32_t  originalWidth;
    int32_t  originalHeight;
    int32_t  originalStride;
    // +0x34: D3D9 texture extension
    IDirect3DTexture9* pD3DTex;
};

static_assert(offsetof(RwRasterPartial, cFormat) == 0x23, "RwRasterPartial::cFormat offset mismatch");
static_assert(offsetof(RwRasterPartial, pD3DTex)  == 0x34, "RwRasterPartial::pD3DTex offset mismatch");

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

struct RpMaterialPartial
{
    RwTexturePartial* texture;
    uint8_t           colorR;
    uint8_t           colorG;
    uint8_t           colorB;
    uint8_t           colorA;
    void*             pipeline;
    float             ambient;
    float             specular;
    float             diffuse;
};
static_assert(offsetof(RpMaterialPartial, ambient) == 0x0C, "RpMaterialPartial::ambient offset mismatch");
static_assert(offsetof(RpMaterialPartial, diffuse) == 0x14, "RpMaterialPartial::diffuse offset mismatch");

struct RpGeometryPartial
{
    uint32_t rwObjectType;
    uint32_t rwObjectSub;
    uint32_t flags;
};
static_assert(offsetof(RpGeometryPartial, flags) == 0x08, "RpGeometryPartial::flags offset mismatch");

struct CVector3D
{
    float x, y, z;
};

static constexpr uint8_t RW_RASTERFORMAT_8888 = 0x05;
static constexpr uint8_t RW_RASTERFORMAT_888  = 0x06;
static constexpr int     RW_RENDERSTATE_ALPHATESTFUNCTIONREF = 30;

// GTA SA Engine Callbacks
typedef void(__cdecl* CPointLights_AddLightFn)(
    uint8_t   lightType,
    CVector3D point,
    CVector3D direction,
    float     radius,
    float     red,
    float     green,
    float     blue,
    uint8_t   fogType,
    bool      generateExtraShadows,
    void*     affectedTarget
);
static CPointLights_AddLightFn g_pAddPointLight = reinterpret_cast<CPointLights_AddLightFn>(0x007000E0);

typedef void(__cdecl* CCoronas_RegisterCoronaFn)(
    uint32_t         id,
    void*            attachTo,
    uint8_t          red,
    uint8_t          green,
    uint8_t          blue,
    uint8_t          alpha,
    const CVector3D& posn,
    float            radius,
    float            farClip,
    int              coronaType,
    int              flareType,
    bool             enableReflection,
    bool             checkObstacles,
    int              _param_not_used,
    float            angle,
    bool             longDistance,
    float            nearClip,
    uint8_t          fadeState,
    float            fadeSpeed,
    bool             onlyFromBelow,
    bool             reflectionDelay
);
static CCoronas_RegisterCoronaFn g_pRegisterCorona = reinterpret_cast<CCoronas_RegisterCoronaFn>(0x006FC580);

#include "Config.h"
#include "SettingsMenu.h"
#include "../../../shared/ModuriD3D9ResetHook.h"

// ----------------------------------------------------------------------------
// Globals & Configuration
// ----------------------------------------------------------------------------
static HMODULE g_hSelf = nullptr;
static HANDLE  g_hInitThread = nullptr;
static volatile LONG g_bShuttingDown = 0;

static char g_moduleDir[MAX_PATH] = {};
static char g_logPath[MAX_PATH]   = {};

// Trampolines
static void* g_origCObjectRender = nullptr;

// Emergency lights per-object frame tracker
struct LightObjectTracker
{
    void*    pObject;
    uint32_t lastFrame;
};
static LightObjectTracker g_lightTrackers[64] = {};
static int                g_lightTrackerCount = 0;

// ----------------------------------------------------------------------------
// Logging & Config Helpers
// ----------------------------------------------------------------------------
static void InitModulePaths()
{
    char path[MAX_PATH] = {};
    if (GetModuleFileNameA(g_hSelf, path, MAX_PATH))
    {
        char* slash = strrchr(path, '\\');
        if (slash)
        {
            size_t dirLen = static_cast<size_t>(slash - path);
            if (dirLen < sizeof(g_moduleDir))
            {
                memcpy(g_moduleDir, path, dirLen);
                g_moduleDir[dirLen] = '\0';
            }
        }
    }
    if (g_moduleDir[0] == '\0')
        strcpy_s(g_moduleDir, ".");

    snprintf(g_logPath, sizeof(g_logPath), "%s\\PoliceLights.log", g_moduleDir);
}

static void Log(const char* fmt, ...)
{
    if (!Config::GetEnableLog())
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

// ----------------------------------------------------------------------------
// Memory & Clean x86 Jump Hook Helper (Cross-Module Thread-Safe)
// ----------------------------------------------------------------------------
static inline bool IsLikelyUserPtr(const void* ptr)
{
    uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= 0x10000u && addr <= 0x7FFF0000u;
}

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

static bool InstallJumpHook(void* targetAddr, void* detourAddr, void** outOrigTrampoline, size_t copyLen)
{
    ScopedHookMutex lock;
    uint8_t* target = reinterpret_cast<uint8_t*>(targetAddr);
    DWORD oldProt = 0;
    if (!VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &oldProt))
        return false;

    // Chain cleanly if target already starts with a relative JMP (0xE9)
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
        *reinterpret_cast<int32_t*>(tramp + 1) =
            static_cast<int32_t>(prevTarget - (tramp + 5));

        *reinterpret_cast<int32_t*>(target + 1) =
            static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));

        FlushInstructionCache(GetCurrentProcess(), tramp, 5);
        FlushInstructionCache(GetCurrentProcess(), target, 5);
        VirtualProtect(target, 16, oldProt, &oldProt);

        *outOrigTrampoline = tramp;
        return true;
    }

    uint8_t* tramp = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, copyLen + 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp)
    {
        VirtualProtect(target, 16, oldProt, &oldProt);
        return false;
    }

    memcpy(tramp, target, copyLen);
    tramp[copyLen] = 0xE9;
    *reinterpret_cast<int32_t*>(tramp + copyLen + 1) =
        static_cast<int32_t>((target + copyLen) - (tramp + copyLen + 5));

    target[0] = 0xE9;
    *reinterpret_cast<int32_t*>(target + 1) =
        static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
    for (size_t i = 5; i < copyLen; ++i)
        target[i] = 0x90;

    FlushInstructionCache(GetCurrentProcess(), tramp, copyLen + 5);
    FlushInstructionCache(GetCurrentProcess(), target, copyLen);
    VirtualProtect(target, 16, oldProt, &oldProt);

    *outOrigTrampoline = tramp;
    return true;
}

// ----------------------------------------------------------------------------
// HD Lightbar Texture System (512x256 32-bit ARGB) — Animated Dynamic Strobe
// ----------------------------------------------------------------------------
enum LightbarState {
    LIGHTBAR_OFF      = 0,
    LIGHTBAR_LEFT_ON  = 1,
    LIGHTBAR_RIGHT_ON = 2,
    LIGHTBAR_BOTH_ON  = 3
};

static IDirect3DTexture9* g_pLightbarTex[4]        = { nullptr, nullptr, nullptr, nullptr };
static bool               g_bHDLightbarInitialized = false;

static inline uint8_t ClampU8(float v)
{
    if (v < 0.0f) return 0;
    if (v > 255.0f) return 255;
    return static_cast<uint8_t>(v);
}

static void GenerateHDLightbarPixels(uint32_t* pOutPixels, bool leftLit, bool rightLit)
{
    const int width = 512;
    const int height = 256;

    for (int y = 0; y < height; ++y)
    {
        // Continuous lens coordinates spanning the full 3D model height (y = 8 to 178, vertical center 93)
        float gy = (y - 93.0f) / 85.0f;
        float depthShade = (std::max)(0.0f, 1.0f - 0.28f * (gy * gy));

        for (int x = 0; x < width; ++x)
        {
            uint8_t r = 0, g = 0, b = 0, a = 255;

            if (y < 184) // Main lens face & full lightbar height (front, rear, and side caps)
            {
                bool isChromeBezel = (y < 8 || y > 176);
                bool isSubBezel    = (y < 13 || y > 171);

                if (x < 174) // Left (Red)
                {
                    if (!leftLit)
                    {
                        // TURNED OFF: Deep ruby polycarbonate, unlit dark chrome reflector
                        float rf = 48.0f * depthShade;
                        float gf = 4.0f;
                        float bf = 5.0f;

                        int centers[2] = { 48, 126 };
                        for (int c = 0; c < 2; ++c)
                        {
                            float dx = (x - centers[c]) / 34.0f;
                            float dy = (y - 93.0f) / 60.0f;
                            float d2 = dx * dx + dy * dy;
                            if (d2 < 1.0f)
                            {
                                float dist = sqrtf(d2);
                                float angle = atan2f(dy, dx);
                                float facets = sinf(angle * 10.0f) * 0.08f;
                                float refl = (std::max)(0.0f, (1.0f - dist) + facets);
                                rf = rf * 0.5f + (60.0f + 8.0f * cosf(angle * 6.0f)) * refl;
                                gf = gf * 0.4f + (8.0f + 3.0f * refl) * refl;
                                bf = gf;
                                if (dist < 0.20f)
                                {
                                    rf = 38.0f; gf = 6.0f; bf = 6.0f; // dark unlit diode chip
                                }
                            }
                        }

                        int flute = (x % 6);
                        if (flute == 0) rf += 7.0f;
                        else if (flute == 1) rf += 3.0f;
                        else if (flute == 4) rf -= 4.0f;
                        else if (flute == 5) rf -= 7.0f;

                        if (isChromeBezel)
                        {
                            float cVal = 80.0f + 10.0f * sinf(x / 5.0f);
                            rf = cVal; gf = cVal + 2.0f; bf = cVal + 3.0f;
                        }
                        else if (isSubBezel)
                        {
                            float cVal = 32.0f + 5.0f * cosf(x / 4.0f);
                            rf = cVal; gf = cVal; bf = cVal;
                        }

                        r = ClampU8(rf); g = ClampU8(gf); b = ClampU8(bf);
                    }
                    else
                    {
                        // LIT UP: Blazing strobe red + white core
                        float rf = 225.0f;
                        float gf = 30.0f;
                        float bf = 30.0f;

                        int centers[2] = { 48, 126 };
                        for (int c = 0; c < 2; ++c)
                        {
                            float dx = (x - centers[c]) / 34.0f;
                            float dy = (y - 93.0f) / 60.0f;
                            float d2 = dx * dx + dy * dy;
                            if (d2 < 1.0f)
                            {
                                float dist = sqrtf(d2);
                                float refl = (std::max)(0.0f, 1.0f - dist);
                                rf = 255.0f;
                                gf = 110.0f * refl + 35.0f;
                                bf = 40.0f * refl + 20.0f;
                                if (dist < 0.16f)
                                {
                                    rf = 255.0f; gf = 250.0f; bf = 230.0f; // Blinding white core
                                }
                                else if (dist < 0.28f)
                                {
                                    rf = 255.0f; gf = 195.0f; bf = 110.0f; // Blazing hot halo
                                }
                                else if (dist < 0.45f)
                                {
                                    rf = 255.0f; gf = 95.0f; bf = 50.0f;
                                }
                            }
                        }

                        int flute = (x % 6);
                        if (flute == 0 || flute == 1) rf = (std::min)(255.0f, rf + 15.0f);

                        if (isChromeBezel)
                        {
                            float cVal = 140.0f + 20.0f * sinf(x / 5.0f);
                            rf = cVal + 40.0f; gf = cVal; bf = cVal;
                        }
                        else if (isSubBezel)
                        {
                            rf = 90.0f; gf = 20.0f; bf = 20.0f;
                        }

                        r = ClampU8(rf); g = ClampU8(gf); b = ClampU8(bf);
                    }
                }
                else if (x < 338) // Center chrome speaker
                {
                    float metal = 68.0f + 10.0f * sinf(x * 1.8f) + (y % 2) * 4.0f;
                    float dx = static_cast<float>(x - 256);
                    float dy = static_cast<float>(y - 93);
                    float dist = sqrtf(dx * dx + dy * dy);

                    if (dist < 48.0f)
                    {
                        float throat = dist / 48.0f;
                        float ring = sinf(dist * 0.8f);
                        metal = 18.0f + 30.0f * throat + 12.0f * ring;
                        if (dist < 14.0f) metal = 90.0f - dist * 3.5f;
                        else if (dist < 17.0f) metal = 16.0f;
                    }
                    else
                    {
                        bool isHole = ((x / 3 + y / 3) % 2 == 0) && ((x % 3 != 0) && (y % 3 != 0));
                        if (isHole) metal = 15.0f;
                        else
                        {
                            int louver = (y % 6);
                            if (louver == 0) metal = 98.0f;
                            else if (louver == 1) metal = 82.0f;
                            else if (louver >= 4) metal = 38.0f;
                        }
                    }

                    if (isChromeBezel) metal = 98.0f + 10.0f * sinf(x / 4.0f);
                    else if (isSubBezel) metal = 36.0f;

                    r = ClampU8(metal); g = ClampU8(metal + 1.0f); b = ClampU8(metal + 2.0f);
                }
                else // Right (Blue)
                {
                    if (!rightLit)
                    {
                        // TURNED OFF: Deep navy/sapphire polycarbonate, unlit dark chrome reflector
                        float rf = 4.0f;
                        float gf = 12.0f * depthShade;
                        float bf = 56.0f * depthShade;

                        int centers[2] = { 386, 464 };
                        for (int c = 0; c < 2; ++c)
                        {
                            float dx = (x - centers[c]) / 34.0f;
                            float dy = (y - 93.0f) / 60.0f;
                            float d2 = dx * dx + dy * dy;
                            if (d2 < 1.0f)
                            {
                                float dist = sqrtf(d2);
                                float angle = atan2f(dy, dx);
                                float facets = sinf(angle * 10.0f) * 0.08f;
                                float refl = (std::max)(0.0f, (1.0f - dist) + facets);
                                rf = rf * 0.4f + (8.0f + 3.0f * refl) * refl;
                                gf = gf * 0.4f + (18.0f + 5.0f * refl) * refl;
                                bf = bf * 0.5f + (68.0f + 8.0f * cosf(angle * 6.0f)) * refl;
                                if (dist < 0.20f)
                                {
                                    rf = 5.0f; gf = 14.0f; bf = 40.0f; // dark unlit diode chip
                                }
                            }
                        }

                        int flute = (x % 6);
                        if (flute == 0) bf += 7.0f;
                        else if (flute == 1) bf += 3.0f;
                        else if (flute == 4) bf -= 4.0f;
                        else if (flute == 5) bf -= 7.0f;

                        if (isChromeBezel)
                        {
                            float cVal = 80.0f + 10.0f * sinf(x / 5.0f);
                            rf = cVal; gf = cVal + 2.0f; bf = cVal + 4.0f;
                        }
                        else if (isSubBezel)
                        {
                            float cVal = 32.0f + 5.0f * cosf(x / 4.0f);
                            rf = cVal; gf = cVal; bf = cVal;
                        }

                        r = ClampU8(rf); g = ClampU8(gf); b = ClampU8(bf);
                    }
                    else
                    {
                        // LIT UP: Blazing strobe blue + white core
                        float rf = 30.0f;
                        float gf = 140.0f;
                        float bf = 255.0f;

                        int centers[2] = { 386, 464 };
                        for (int c = 0; c < 2; ++c)
                        {
                            float dx = (x - centers[c]) / 34.0f;
                            float dy = (y - 93.0f) / 60.0f;
                            float d2 = dx * dx + dy * dy;
                            if (d2 < 1.0f)
                            {
                                float dist = sqrtf(d2);
                                float refl = (std::max)(0.0f, 1.0f - dist);
                                rf = 70.0f * refl + 30.0f;
                                gf = 175.0f * refl + 60.0f;
                                bf = 255.0f;
                                if (dist < 0.16f)
                                {
                                    rf = 230.0f; gf = 250.0f; bf = 255.0f; // Blinding white core
                                }
                                else if (dist < 0.28f)
                                {
                                    rf = 120.0f; gf = 215.0f; bf = 255.0f; // Blazing cyan halo
                                }
                                else if (dist < 0.45f)
                                {
                                    rf = 50.0f; gf = 170.0f; bf = 255.0f;
                                }
                            }
                        }

                        int flute = (x % 6);
                        if (flute == 0 || flute == 1) bf = 255.0f;

                        if (isChromeBezel)
                        {
                            float cVal = 140.0f + 20.0f * sinf(x / 5.0f);
                            rf = cVal; gf = cVal + 10.0f; bf = cVal + 50.0f;
                        }
                        else if (isSubBezel)
                        {
                            rf = 20.0f; gf = 40.0f; bf = 100.0f;
                        }

                        r = ClampU8(rf); g = ClampU8(gf); b = ClampU8(bf);
                    }
                }
            }
            else // y >= 184: Mounting chassis & hardware
            {
                float rail = 15.0f + (y % 4) * 2.0f + ((x + y) % 3);
                int feet[4] = { 75, 150, 362, 437 };
                for (int f = 0; f < 4; ++f)
                {
                    if (abs(x - feet[f]) < 22)
                    {
                        rail = 20.0f + 4.0f * cosf((x - feet[f]) / 5.0f);
                        float dx = static_cast<float>(x - feet[f]);
                        float dy = static_cast<float>(y - 218);
                        float bd = sqrtf(dx * dx + dy * dy);
                        if (bd < 9.0f)
                        {
                            float hAngle = atan2f(dy, dx);
                            float hexFacet = fabsf(cosf(hAngle * 3.0f));
                            rail = 50.0f + 25.0f * hexFacet;
                            if (bd < 3.0f) rail = 30.0f;
                        }
                        else if (bd < 13.0f) rail = 26.0f;
                    }
                }
                r = ClampU8(rail); g = ClampU8(rail + 1.0f); b = ClampU8(rail + 1.0f);
            }

            pOutPixels[y * width + x] = (static_cast<uint32_t>(a) << 24) |
                                        (static_cast<uint32_t>(r) << 16) |
                                        (static_cast<uint32_t>(g) << 8)  |
                                        static_cast<uint32_t>(b);
        }
    }
}

static IDirect3DDevice9* s_pLastLightbarDev = nullptr;

static void EnsureHDLightbarTextures()
{
    if (!Config::GetHDLightbarTexture())
        return;

    IDirect3DDevice9* pDev = reinterpret_cast<IDirect3DDevice9* (__cdecl*)()>(0x007F9D50)();
    if (!pDev || !IsLikelyUserPtr(pDev))
        return;

    bool needRecreate = !g_bHDLightbarInitialized || (s_pLastLightbarDev != pDev);
    if (!needRecreate)
    {
        for (int i = 0; i < 4; ++i)
        {
            if (!g_pLightbarTex[i])
            {
                needRecreate = true;
                break;
            }
        }
    }
    if (!needRecreate && g_pLightbarTex[0])
    {
        __try {
            D3DSURFACE_DESC desc = {};
            if (FAILED(g_pLightbarTex[0]->GetLevelDesc(0, &desc)))
                needRecreate = true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            needRecreate = true;
        }
    }

    if (!needRecreate)
        return;

    // Release old / reset textures
    for (int i = 0; i < 4; ++i)
    {
        if (g_pLightbarTex[i])
        {
            __try {
                g_pLightbarTex[i]->Release();
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
            g_pLightbarTex[i] = nullptr;
        }
    }
    g_bHDLightbarInitialized = false;
    s_pLastLightbarDev = pDev;

    const int width = 512;
    const int height = 256;

    uint32_t* tempPixels = static_cast<uint32_t*>(malloc(width * height * sizeof(uint32_t)));
    if (!tempPixels)
        return;

    bool allCreated = true;
    for (int state = 0; state < 4; ++state)
    {
        bool leftLit  = (state & 1) != 0;
        bool rightLit = (state & 2) != 0;

        GenerateHDLightbarPixels(tempPixels, leftLit, rightLit);

        HRESULT hr = pDev->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_pLightbarTex[state], nullptr);
        if (SUCCEEDED(hr) && g_pLightbarTex[state])
        {
            D3DLOCKED_RECT lr = {};
            if (SUCCEEDED(g_pLightbarTex[state]->LockRect(0, &lr, nullptr, 0)))
            {
                for (int y = 0; y < height; ++y)
                {
                    memcpy(static_cast<uint8_t*>(lr.pBits) + y * lr.Pitch, tempPixels + y * width, width * 4);
                }
                g_pLightbarTex[state]->UnlockRect(0);
            }
        }
        else
        {
            allCreated = false;
        }
    }

    if (allCreated)
    {
        g_bHDLightbarInitialized = true;
        Log("[SampFixes] D3D9 4-state animated strobe textures ready (OFF=%p, L_ON=%p, R_ON=%p, BOTH=%p)\n",
            g_pLightbarTex[0], g_pLightbarTex[1], g_pLightbarTex[2], g_pLightbarTex[3]);
    }

    free(tempPixels);
}

static float GetVehicleSpeedKmH(void* pObject)
{
    if (pObject && IsLikelyUserPtr(pObject))
    {
        uint8_t* pObjBytes = reinterpret_cast<uint8_t*>(pObject);
        // Check attached-to physical entity first (e.g. car the lightbar is attached to)
        void* pAttached = *reinterpret_cast<void**>(pObjBytes + 0xFC);
        if (pAttached && IsLikelyUserPtr(pAttached))
        {
            const float* vel = reinterpret_cast<const float*>(reinterpret_cast<uint8_t*>(pAttached) + 0x44); // m_vecMoveSpeed
            float speedSq = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2];
            return sqrtf(speedSq) * 180.0f; // GTA speed units to km/h
        }

        // Fallback: object's own velocity
        const float* vel = reinterpret_cast<const float*>(pObjBytes + 0x44);
        float speedSq = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2];
        if (speedSq > 0.0001f)
            return sqrtf(speedSq) * 180.0f;
    }

    // Secondary fallback: local player's vehicle if player is driving
    typedef void* (__cdecl* FindPlayerVehicleFn)(int, bool);
    FindPlayerVehicleFn pFindVeh = reinterpret_cast<FindPlayerVehicleFn>(0x0056E0D0);
    if (pFindVeh)
    {
        void* pVeh = pFindVeh(-1, false);
        if (pVeh && IsLikelyUserPtr(pVeh))
        {
            const float* vel = reinterpret_cast<const float*>(reinterpret_cast<uint8_t*>(pVeh) + 0x44);
            float speedSq = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2];
            return sqrtf(speedSq) * 180.0f;
        }
    }

    return 0.0f;
}

static float GetDynamicStrobeSpeed(float speedKmH)
{
    // Real-Life Emergency Vehicle Standard (SAE J595 / Whelen CometFlash / Federal Signal):
    // Real lightbars maintain an authoritative, certified cadence (~75-90 cycles/min).
    // Parked / slow (< 10 km/h): 1.00x steady cadence (~77 cycles/min)
    // Driving at speed (> 25 km/h up to 75 km/h): subtle, natural pursuit cadence (+15% tempo, ~88 cycles/min)
    // Never cartoonishly fast; keeps each flash heavy, crisp, and 100% authentic to real life!
    float speedT = std::clamp((speedKmH - 10.0f) / 50.0f, 0.0f, 1.0f);
    float dynamicMult = 1.00f + 0.15f * speedT; // Gentle 1.00x -> 1.15x
    return Config::GetFlashSpeed() * dynamicMult;
}

static float g_strobePhase = 0.0f;
static uint32_t g_lastStrobeTick = 0;
static uint32_t g_lastStrobeFrame = 0;

static float UpdateAndGetStrobePhase(void* pObject = nullptr)
{
    uint32_t now = GetTickCount();
    uint32_t curFrame = *reinterpret_cast<const uint32_t*>(0x00B7CB4C); // CTimer::m_FrameCounter

    if (g_lastStrobeTick == 0)
    {
        g_lastStrobeTick = now;
        g_lastStrobeFrame = curFrame;
        return 0.0f;
    }

    if (curFrame != g_lastStrobeFrame)
    {
        uint32_t dtMs = now - g_lastStrobeTick;
        g_lastStrobeTick = now;
        g_lastStrobeFrame = curFrame;
        if (dtMs > 100) dtMs = 100;

        float speedKmH = GetVehicleSpeedKmH(pObject);
        float speedMult = GetDynamicStrobeSpeed(speedKmH);
        const float basePeriodMs = 780.0f; // Authentic ~77 cycles/min (~300 FPM total)
        g_strobePhase += (static_cast<float>(dtMs) / basePeriodMs) * speedMult;
        if (g_strobePhase >= 1.0f)
            g_strobePhase -= floorf(g_strobePhase);
    }

    return g_strobePhase;
}

struct EmergencyLightEvaluator
{
    bool leftOn;
    bool rightOn;
    int  state;
};

static EmergencyLightEvaluator EvaluateEmergencyLights(void* pObject)
{
    EmergencyLightEvaluator ev = { false, false, LIGHTBAR_OFF };
    if (!Config::GetEmergencyLights())
        return ev;

    float t = UpdateAndGetStrobePhase(pObject);

    // Authentic Real-Life Law Enforcement Quad-Flash (Whelen CometFlash / Federal Signal Quad):
    // 0.00 to 0.42: Left side (Red) 4 crisp, punchy bursts (each ~52ms ON, 30ms OFF)
    // 0.42 to 0.50: Clean dwell pause (scene dark break ~62ms)
    // 0.50 to 0.92: Right side (Blue) 4 crisp, punchy bursts (each ~52ms ON, 30ms OFF)
    // 0.92 to 1.00: Clean dwell pause (scene dark break ~62ms)
    // This side-to-side burst gives the unmistakable authority and presence of real police lightbars.
    if (t < 0.42f)
    {
        int pulse = static_cast<int>(t / 0.105f);
        ev.leftOn = ((t - pulse * 0.105f) < 0.065f);
    }
    else if (t >= 0.50f && t < 0.92f)
    {
        int pulse = static_cast<int>((t - 0.50f) / 0.105f);
        ev.rightOn = ((t - 0.50f - pulse * 0.105f) < 0.065f);
    }

    if (ev.leftOn)  ev.state |= LIGHTBAR_LEFT_ON;
    if (ev.rightOn) ev.state |= LIGHTBAR_RIGHT_ON;
    return ev;
}

static int GetCurrentEmergencyLightState(void* pObject = nullptr)
{
    return EvaluateEmergencyLights(pObject).state;
}

typedef void* (*RpMaterialCallBack)(void* material, void* data);
typedef void* (*RpAtomicCallBack)(void* atomic, void* data);

struct SavedRasterSlot
{
    RwRasterPartial*   raster;
    IDirect3DTexture9* origD3D;
    int32_t            origWidth;
    int32_t            origHeight;
    uint8_t            origFormat;
};

struct SavedMaterialSlot
{
    RpMaterialPartial* pMaterial;
    uint8_t            origColorR;
    uint8_t            origColorG;
    uint8_t            origColorB;
    uint8_t            origColorA;
    float              origAmbient;
    float              origSpecular;
    float              origDiffuse;
};

struct SavedGeometrySlot
{
    RpGeometryPartial* pGeometry;
    uint32_t           origFlags;
};

struct LightbarSwapContext
{
    int                state;
    SavedRasterSlot*   pSavedRasters;
    int*               pSavedRasterCount;
    int                maxRasters;
    SavedMaterialSlot* pSavedMaterials;
    int*               pSavedMaterialCount;
    int                maxMaterials;
    SavedGeometrySlot* pSavedGeometries;
    int*               pSavedGeometryCount;
    int                maxGeometries;
};

// Check once whether Proper Shaders is loaded & enabled (vanilla D3D9 needs D3DRS_LIGHTING=TRUE + D3DRS_AMBIENT=white)
static bool IsProperShadersActive()
{
    static int s_cached = -1;
    if (s_cached != -1)
        return s_cached != 0;

    HMODULE hPS = GetModuleHandleA("ProperShaders.asi");
    if (!hPS)
    {
        s_cached = 0;
        return false;
    }

    char psPath[MAX_PATH] = {};
    if (GetModuleFileNameA(hPS, psPath, MAX_PATH))
    {
        char* slash = strrchr(psPath, '\\');
        if (slash)
        {
            *(slash + 1) = '\0';
            char baseIni[MAX_PATH] = {};
            snprintf(baseIni, sizeof(baseIni), "%ssettings\\ProperShaders - Base.ini", psPath);
            if (GetFileAttributesA(baseIni) != INVALID_FILE_ATTRIBUTES)
            {
                s_cached = (GetPrivateProfileIntA("Base", "EnabledMod", 1, baseIni) != 0) ? 1 : 0;
                return s_cached != 0;
            }
        }
    }

    s_cached = 1;
    return true;
}

static void* MaterialCallback_HDLightbar(void* material, void* data)
{
    if (!material || !IsLikelyUserPtr(material))
        return material;

    LightbarSwapContext* pCtx = reinterpret_cast<LightbarSwapContext*>(data);
    if (!pCtx)
        return material;

    int state = pCtx->state;
    if (state < 0 || state > 3) state = 0;

    RpMaterialPartial* mat = reinterpret_cast<RpMaterialPartial*>(material);
    if (mat->texture && IsLikelyUserPtr(mat->texture))
    {
        if (mat->texture->name[0] != '\0' &&
            _strnicmp(mat->texture->name, "police_lights", 13) == 0)
        {
            RwRasterPartial* raster = mat->texture->raster;
            if (raster && IsLikelyUserPtr(raster))
            {
                IDirect3DTexture9* pTargetTex = g_pLightbarTex[state];
                if (pTargetTex && raster->pD3DTex != pTargetTex)
                {
                    // Check if this raster is already saved in the current render call
                    bool alreadySaved = false;
                    if (pCtx->pSavedRasters && pCtx->pSavedRasterCount)
                    {
                        for (int i = 0; i < *pCtx->pSavedRasterCount; ++i)
                        {
                            if (pCtx->pSavedRasters[i].raster == raster)
                            {
                                alreadySaved = true;
                                break;
                            }
                        }
                        if (!alreadySaved && *pCtx->pSavedRasterCount < pCtx->maxRasters)
                        {
                            SavedRasterSlot& s = pCtx->pSavedRasters[(*pCtx->pSavedRasterCount)++];
                            s.raster     = raster;
                            s.origD3D    = raster->pD3DTex;
                            s.origWidth  = raster->width;
                            s.origHeight = raster->height;
                            s.origFormat = raster->cFormat;
                        }
                    }

                    raster->pD3DTex = pTargetTex;
                    raster->width   = 512;
                    raster->height  = 256;

                    static int s_loggedHD = 0;
                    if (s_loggedHD < 10)
                    {
                        ++s_loggedHD;
                        Log("[SampFixes] Applied animated HD texture (state=%d) to %s material %p (raster=%p)\n",
                            state, mat->texture->name, mat, raster);
                    }
                }
            }

            // Save original material color & surface properties
            if (pCtx->pSavedMaterials && pCtx->pSavedMaterialCount)
            {
                bool alreadySaved = false;
                for (int i = 0; i < *pCtx->pSavedMaterialCount; ++i)
                {
                    if (pCtx->pSavedMaterials[i].pMaterial == mat)
                    {
                        alreadySaved = true;
                        break;
                    }
                }
                if (!alreadySaved && *pCtx->pSavedMaterialCount < pCtx->maxMaterials)
                {
                    SavedMaterialSlot& sm = pCtx->pSavedMaterials[(*pCtx->pSavedMaterialCount)++];
                    sm.pMaterial    = mat;
                    sm.origColorR   = mat->colorR;
                    sm.origColorG   = mat->colorG;
                    sm.origColorB   = mat->colorB;
                    sm.origColorA   = mat->colorA;
                    sm.origAmbient  = mat->ambient;
                    sm.origSpecular = mat->specular;
                    sm.origDiffuse  = mat->diffuse;
                }
            }

            // Make emergency siren completely emissive & unshadowed:
            // 1. Color = full 100% white (255, 255, 255, 255) so base texture renders un-dimmed
            mat->colorR = 255;
            mat->colorG = 255;
            mat->colorB = 255;
            mat->colorA = 255;

            if (IsProperShadersActive())
            {
                // Proper Shaders: Diffuse = 0 eliminates directional sun seam, Ambient = 1 keeps it emissive
                mat->diffuse  = 0.0f;
                mat->specular = 0.0f;
                mat->ambient  = 1.0f;
            }
            else
            {
                // Vanilla D3D9: keep diffuse & ambient = 1.0f (paired with D3DRS_AMBIENT=0xFFFFFFFF in Hook_CObject_Render)
                mat->diffuse  = 1.0f;
                mat->specular = 0.0f;
                mat->ambient  = 1.0f;
            }

            // Invalidate RenderWare's cached D3D9 texture so it rebinds pTargetTex immediately
            *reinterpret_cast<void**>(0x8E2444) = nullptr;
        }
    }
    return material;
}

static void* AtomicCallback_HDLightbar(void* atomic, void* data)
{
    if (!atomic || !IsLikelyUserPtr(atomic))
        return atomic;

    LightbarSwapContext* pCtx = reinterpret_cast<LightbarSwapContext*>(data);
    if (!pCtx)
        return atomic;

    uint8_t* pAtom = reinterpret_cast<uint8_t*>(atomic);
    RpGeometryPartial* pGeom = *reinterpret_cast<RpGeometryPartial**>(pAtom + 0x18); // atomic->geometry (offset 0x18)
    if (pGeom && IsLikelyUserPtr(pGeom))
    {
        // Save original geometry flags
        if (pCtx->pSavedGeometries && pCtx->pSavedGeometryCount)
        {
            bool alreadySaved = false;
            for (int i = 0; i < *pCtx->pSavedGeometryCount; ++i)
            {
                if (pCtx->pSavedGeometries[i].pGeometry == pGeom)
                {
                    alreadySaved = true;
                    break;
                }
            }
            if (!alreadySaved && *pCtx->pSavedGeometryCount < pCtx->maxGeometries)
            {
                SavedGeometrySlot& sg = pCtx->pSavedGeometries[(*pCtx->pSavedGeometryCount)++];
                sg.pGeometry = pGeom;
                sg.origFlags = pGeom->flags;
            }
        }

        // Clear rpGEOMETRYLIGHT (0x00000020) only under Proper Shaders; in vanilla D3D9, clearing it
        // disables material lighting and falls back to the lightbar DFF's black prelit vertex colors!
        if (IsProperShadersActive())
            pGeom->flags &= ~0x00000020u;

        typedef void* (__cdecl* RpGeometryForAllMaterialsFn)(void*, RpMaterialCallBack, void*);
        RpGeometryForAllMaterialsFn pGeomFn = reinterpret_cast<RpGeometryForAllMaterialsFn>(0x0074C790);
        pGeomFn(pGeom, MaterialCallback_HDLightbar, data);
    }
    return atomic;
}

static void ApplyHDLightbarToMeshScoped(
    void*               pObject,
    int                 state,
    SavedRasterSlot*    pSavedRasters,
    int*                pSavedRasterCount,
    int                 maxRasters,
    SavedMaterialSlot*  pSavedMaterials,
    int*                pSavedMaterialCount,
    int                 maxMaterials,
    SavedGeometrySlot*  pSavedGeometries,
    int*                pSavedGeometryCount,
    int                 maxGeometries)
{
    if (!pObject || !IsLikelyUserPtr(pObject))
        return;

    EnsureHDLightbarTextures();
    if (!g_pLightbarTex[0])
        return;

    uint8_t* pObj = reinterpret_cast<uint8_t*>(pObject);
    void* pRwObj = *reinterpret_cast<void**>(pObj + 0x18); // m_pRwObject
    if (!pRwObj || !IsLikelyUserPtr(pRwObj))
        return;

    LightbarSwapContext ctx = {};
    ctx.state               = state;
    ctx.pSavedRasters       = pSavedRasters;
    ctx.pSavedRasterCount   = pSavedRasterCount;
    ctx.maxRasters          = maxRasters;
    ctx.pSavedMaterials     = pSavedMaterials;
    ctx.pSavedMaterialCount = pSavedMaterialCount;
    ctx.maxMaterials        = maxMaterials;
    ctx.pSavedGeometries    = pSavedGeometries;
    ctx.pSavedGeometryCount = pSavedGeometryCount;
    ctx.maxGeometries       = maxGeometries;

    // In RenderWare, RwObject::type is at offset 0 (1 = rpATOMIC, 2 = rpCLUMP)
    uint8_t rwType = *reinterpret_cast<const uint8_t*>(pRwObj);
    if (rwType == 1) // rpATOMIC
    {
        AtomicCallback_HDLightbar(pRwObj, &ctx);
    }
    else // rpCLUMP or fallback
    {
        typedef void* (__cdecl* RpClumpForAllAtomicsFn)(void*, RpAtomicCallBack, void*);
        RpClumpForAllAtomicsFn pClumpFn = reinterpret_cast<RpClumpForAllAtomicsFn>(0x00749B70);
        pClumpFn(pRwObj, AtomicCallback_HDLightbar, &ctx);
    }
}

// ----------------------------------------------------------------------------
// Emergency Lights System
// ----------------------------------------------------------------------------
static inline bool IsEmergencyLightModel(int16_t modelId)
{
    // Restrict strictly to SA-MP faction police lightbars (19419 / 19420).
    // Excludes 18646 (SIREN_OBJECT), which is used on bugged-samp as a cosmetic ticket item
    // that players buy and attach to personal civilian cars (like ears/neon tickets).
    return (modelId == 19419 || modelId == 19420);
}

static void ProcessEmergencyLights(void* pObject, int16_t modelId)
{
    if (!Config::GetEmergencyLights() || !pObject)
        return;

    uint32_t curFrame = *reinterpret_cast<const uint32_t*>(0x00B7CB4C); // CTimer::m_FrameCounter

    // Avoid duplicate processing in multi-pass rendering
    int trackerIdx = -1;
    for (int i = 0; i < g_lightTrackerCount; ++i)
    {
        if (g_lightTrackers[i].pObject == pObject)
        {
            trackerIdx = i;
            break;
        }
    }

    if (trackerIdx != -1)
    {
        if (g_lightTrackers[trackerIdx].lastFrame == curFrame)
            return; // Already processed this frame
        g_lightTrackers[trackerIdx].lastFrame = curFrame;
    }
    else
    {
        if (g_lightTrackerCount < 64)
        {
            g_lightTrackers[g_lightTrackerCount].pObject   = pObject;
            g_lightTrackers[g_lightTrackerCount].lastFrame = curFrame;
            ++g_lightTrackerCount;
        }
        else
        {
            g_lightTrackers[0].pObject   = pObject;
            g_lightTrackers[0].lastFrame = curFrame;
        }
    }

    uint8_t* objBytes = reinterpret_cast<uint8_t*>(pObject);
    void* pMat = *reinterpret_cast<void**>(objBytes + 0x14); // m_matrix

    float posX = 0.0f, posY = 0.0f, posZ = 0.0f;
    float rightX = 1.0f, rightY = 0.0f, rightZ = 0.0f;
    float upX    = 0.0f, upY    = 0.0f, upZ    = 1.0f;

    if (pMat && IsLikelyUserPtr(pMat))
    {
        const float* m = reinterpret_cast<const float*>(pMat);
        rightX = m[0];  rightY = m[1];  rightZ = m[2];
        upX    = m[8];  upY    = m[9];  upZ    = m[10];
        posX   = m[12]; posY   = m[13]; posZ   = m[14];
    }
    else
    {
        const float* p = reinterpret_cast<const float*>(objBytes + 0x04);
        posX = p[0]; posY = p[1]; posZ = p[2];
    }

    EmergencyLightEvaluator ev = EvaluateEmergencyLights(pObject);
    bool leftOn  = ev.leftOn;
    bool rightOn = ev.rightOn;

    // Lightbar models (19419, 19420):
    // Native 2DFX defines two bulbs per side: inner (0.35m) and outer (0.68m) across the [0.226m, 0.805m] lens.
    // Attach coronas directly to pObject with local-space offsets so CCoronas::Render (0x006FAEC0) transforms
    // pObject->m_matrix * m_vPosn at render time on every frame (eliminating world-space lag/ghosting at speed).
    const float spanInner  = 0.35f;
    const float spanOuter  = 0.68f;
    const float spanMid    = 0.515f;
    const float upOff      = 0.035f;
    const float bulbRadius = Config::GetCoronaRadius() * 0.85f;
    const float nearClip   = 1.5f;
    const float fadeSpeed  = 120.0f;

    auto makeWorldSidePos = [&](float signedSpan) -> CVector3D {
        return {
            posX + rightX * signedSpan + upX * upOff,
            posY + rightY * signedSpan + upY * upOff,
            posZ + rightZ * signedSpan + upZ * upOff
        };
    };

    struct LightSideSpec {
        bool     active;
        float    sign;
        uint32_t innerMask;
        uint32_t outerMask;
        uint8_t  r, g, b;
        float    ptR, ptG, ptB;
    };

    const LightSideSpec sides[2] = {
        { leftOn,  -1.0f, 0x01u, 0x03u, 255, 15, 15, 0.55f, 0.04f, 0.04f },
        { rightOn,  1.0f, 0x02u, 0x04u,  20, 90, 255, 0.04f, 0.18f, 0.55f }
    };

    const uint32_t baseId = reinterpret_cast<uint32_t>(pObject);
    for (const LightSideSpec& s : sides)
    {
        if (Config::GetHighIntensityCoronas() && g_pRegisterCorona)
        {
            const uint8_t bulbAlpha = s.active ? 160 : 0;
            struct BulbSpec { uint32_t mask; float span; };
            const BulbSpec bulbs[2] = {
                { s.innerMask, spanInner },
                { s.outerMask, spanOuter }
            };
            for (const BulbSpec& bulb : bulbs)
            {
                const CVector3D localBulbPos = { s.sign * bulb.span, 0.0f, upOff };
                g_pRegisterCorona(
                    baseId ^ bulb.mask,
                    pObject, s.r, s.g, s.b, bulbAlpha,
                    localBulbPos, bulbRadius, 150.0f,
                    Config::GetCoronaType(), 0, false, false, 0, 0.0f, false, nearClip, 0, fadeSpeed, false, false);
            }
        }
        if (s.active && Config::GetDynamicPointLights() && g_pAddPointLight)
        {
            const CVector3D dir = { 0.0f, 0.0f, 0.0f };
            const CVector3D midPos = makeWorldSidePos(s.sign * spanMid);
            g_pAddPointLight(0, midPos, dir, Config::GetLightRadius(), s.ptR, s.ptG, s.ptB, 0, false, nullptr);
        }
    }
}

// ----------------------------------------------------------------------------
// CEntity::ProcessLightsForEntity (0x006FC7A0) Hook — 2DFX Emergency Lights Override
// ----------------------------------------------------------------------------
typedef void (__thiscall *ProcessLightsForEntityFn)(void* self);
static void* g_origProcessLightsForEntity = nullptr;

static void __fastcall Hook_ProcessLightsForEntity(void* self, void* /*edx*/)
{
    if (self && IsLikelyUserPtr(self))
    {
        int16_t modelId = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(self) + 0x22);
        if (IsEmergencyLightModel(modelId))
        {
            // If Emergency Lights are disabled in menu, skip native 2DFX coronas entirely!
            // This turns off all lights on 19419 / 19420 / etc. with 0 overhead.
            if (!Config::GetEmergencyLights())
                return;

            // When enabled, run our enhanced custom lights with real-time slider controls
            // (flare size, strobe speed, optical style, point light radius) and skip native 2DFX
            ProcessEmergencyLights(self, modelId);
            return;
        }
    }

    if (g_origProcessLightsForEntity)
        reinterpret_cast<ProcessLightsForEntityFn>(g_origProcessLightsForEntity)(self);
}

// ----------------------------------------------------------------------------
// CObject::Render (0x0059F180) Hook — HD Emergency Lightbar Texture & Emissive State
// ----------------------------------------------------------------------------
static void __fastcall Hook_CObject_Render(void* self, void* /*edx*/)
{
    typedef void(__thiscall* CObjectRenderFn)(void*);
    CObjectRenderFn origFn = reinterpret_cast<CObjectRenderFn>(g_origCObjectRender);

    // Fast path: skip stack zeroing, SEH frame, and RwD3D9GetCurrentD3DDevice for 99.9% of world objects
    if (!self || !Config::GetHDLightbarTexture() || !IsLikelyUserPtr(self))
    {
        origFn(self);
        return;
    }
    const int16_t fastModelId = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(self) + 0x22);
    if (!IsEmergencyLightModel(fastModelId))
    {
        origFn(self);
        return;
    }

    SavedRasterSlot   saved[16] = {};
    int               savedCount = 0;
    SavedMaterialSlot savedMaterials[8] = {};
    int               savedMaterialCount = 0;
    SavedGeometrySlot savedGeometries[8] = {};
    int               savedGeometryCount = 0;
    bool              isEmergencyLight = false;

    // Apply HD lightbar texture and emissive unlit state on emergency light models (scoped for this render call only)
    __try {
        if (self && IsLikelyUserPtr(self) && Config::GetHDLightbarTexture())
        {
            int16_t modelId = *reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(self) + 0x22);
            if (IsEmergencyLightModel(modelId))
            {
                isEmergencyLight = true;
                int state = GetCurrentEmergencyLightState(self);
                ApplyHDLightbarToMeshScoped(
                    self, state,
                    saved, &savedCount, 16,
                    savedMaterials, &savedMaterialCount, 8,
                    savedGeometries, &savedGeometryCount, 8);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    IDirect3DDevice9* pDev = reinterpret_cast<IDirect3DDevice9* (__cdecl*)()>(0x007F9D50)();
    DWORD origD3DLighting = TRUE;
    DWORD origD3DAmbient = 0;
    bool d3dLightingOverridden = false;
    bool d3dAmbientOverridden = false;
    if (isEmergencyLight && pDev && IsLikelyUserPtr(pDev))
    {
        if (IsProperShadersActive())
        {
            if (SUCCEEDED(pDev->GetRenderState(D3DRS_LIGHTING, &origD3DLighting)))
            {
                pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
                d3dLightingOverridden = true;
            }
        }
        else
        {
            // Vanilla D3D9: keep lighting enabled and boost ambient to white so the HD lightbar
            // texture renders bright and unshadowed instead of falling back to black vertex colors.
            if (SUCCEEDED(pDev->GetRenderState(D3DRS_AMBIENT, &origD3DAmbient)))
            {
                pDev->SetRenderState(D3DRS_AMBIENT, 0xFFFFFFFFu);
                d3dAmbientOverridden = true;
            }
        }
    }

    origFn(self);

    if (d3dLightingOverridden && pDev && IsLikelyUserPtr(pDev))
    {
        pDev->SetRenderState(D3DRS_LIGHTING, origD3DLighting);
    }
    if (d3dAmbientOverridden && pDev && IsLikelyUserPtr(pDev))
    {
        pDev->SetRenderState(D3DRS_AMBIENT, origD3DAmbient);
    }

    if (savedGeometryCount > 0)
    {
        __try {
            for (int i = 0; i < savedGeometryCount; ++i)
            {
                RpGeometryPartial* pGeom = savedGeometries[i].pGeometry;
                if (IsLikelyUserPtr(pGeom))
                {
                    pGeom->flags = savedGeometries[i].origFlags;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    if (savedMaterialCount > 0)
    {
        __try {
            for (int i = 0; i < savedMaterialCount; ++i)
            {
                RpMaterialPartial* pMat = savedMaterials[i].pMaterial;
                if (IsLikelyUserPtr(pMat))
                {
                    pMat->colorR   = savedMaterials[i].origColorR;
                    pMat->colorG   = savedMaterials[i].origColorG;
                    pMat->colorB   = savedMaterials[i].origColorB;
                    pMat->colorA   = savedMaterials[i].origColorA;
                    pMat->ambient  = savedMaterials[i].origAmbient;
                    pMat->specular = savedMaterials[i].origSpecular;
                    pMat->diffuse  = savedMaterials[i].origDiffuse;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    if (savedCount > 0)
    {
        __try {
            for (int i = savedCount - 1; i >= 0; --i)
            {
                RwRasterPartial* raster = saved[i].raster;
                if (IsLikelyUserPtr(raster))
                {
                    raster->pD3DTex = saved[i].origD3D;
                    raster->width   = saved[i].origWidth;
                    raster->height  = saved[i].origHeight;
                    raster->cFormat = saved[i].origFormat;
                }
            }
            // Invalidate RenderWare's cached D3D9 texture and state caches so native rendering is refreshed
            *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
            *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
            *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
            *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
            *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}

// ----------------------------------------------------------------------------
// Render Hook (0x0053EBA2) — SettingsMenu & UI Rendering
// ----------------------------------------------------------------------------
static void* g_origCoronasRender = reinterpret_cast<void*>(0x0058D490);

static void __cdecl Hook_DrawAfterFade()
{
    if (g_origCoronasRender)
        reinterpret_cast<void(__cdecl*)()>(g_origCoronasRender)();
    else
        reinterpret_cast<void(__cdecl*)()>(0x0058D490)();

    if (SettingsMenu::ShouldSuppressEscPause())
    {
        *reinterpret_cast<uint8_t*>(0x00BA67A4) = 0; // FrontEndMenuManager.m_bMenuActive = 0
        *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;        // CTimer::m_UserPause = 0
        *reinterpret_cast<int16_t*>(0x00B72CA0) = 0;        // CPad ESC key
    }

    SettingsMenu::Render();
}

static bool HookCall(void* callSite, void* newTarget, void** outOrigTarget)
{
    ScopedHookMutex lock;
    uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
    DWORD oldProt = 0;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        return false;

    if (p[0] == 0xE8) // CALL rel32
    {
        int32_t disp = *reinterpret_cast<int32_t*>(p + 1);
        if (outOrigTarget)
            *outOrigTarget = p + 5 + disp;

        int32_t newDisp = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
        *reinterpret_cast<int32_t*>(p + 1) = newDisp;
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        VirtualProtect(p, 5, oldProt, &oldProt);
        return true;
    }
    VirtualProtect(p, 5, oldProt, &oldProt);
    return false;
}

// ----------------------------------------------------------------------------
// Initialization Thread
// ----------------------------------------------------------------------------
static DWORD WINAPI InitThread(LPVOID /*param*/)
{
    Log("[PoliceLights] v1.0 loaded (dir=%s)\n", g_moduleDir);

    // Wait for samp.dll (handles ModLoader/ASI load order differences)
    HMODULE hSamp = nullptr;
    for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
    {
        hSamp = GetModuleHandleA("samp.dll");
        if (hSamp) break;
        Sleep(50);
    }

    if (!hSamp || g_bShuttingDown)
    {
        Log("[PoliceLights] samp.dll not detected; exiting.\n");
        return 0;
    }

    // Give samp.dll a moment to complete PE relocation/init if just loaded
    Sleep(150);
    if (g_bShuttingDown) return 0;

    // Initialize SettingsMenu & register /policelights, /lights, /mods, /moduri
    SettingsMenu::Initialize();

    // Hook main game render loop after fade (0x0053EBA2) to render SettingsMenu
    HookCall(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origCoronasRender);
    Log("[PoliceLights] Installed SettingsMenu render hook at 0x0053EBA2\n");

    // Hook all 13 RenderWare D3D9 Lost/Reset sites so SettingsMenu ID3DXFonts release cleanly on Alt+Tab
    ModuriD3D9Reset::Install(&SettingsMenu::OnLostDevice, &SettingsMenu::OnResetDevice);

    // Install CObject::Render (0x0059F180) hook for HD Lightbar texture
    void* cObjectRenderAddr = reinterpret_cast<void*>(0x0059F180);
    if (!InstallJumpHook(cObjectRenderAddr, &Hook_CObject_Render, &g_origCObjectRender, 9))
    {
        Log("[PoliceLights] ERROR: Failed to hook CObject::Render at 0x0059F180.\n");
        return 0;
    }
    Log("[PoliceLights] Hooked CObject::Render at 0x0059F180 (tramp=%p).\n", g_origCObjectRender);

    // Hook CEntity::ProcessLightsForEntity (0x006FC7A0) to control emergency lights & 2DFX coronas
    void* processLightsAddr = reinterpret_cast<void*>(0x006FC7A0);
    if (!InstallJumpHook(processLightsAddr, &Hook_ProcessLightsForEntity, &g_origProcessLightsForEntity, 6))
    {
        Log("[PoliceLights] ERROR: Failed to hook CEntity::ProcessLightsForEntity at 0x006FC7A0.\n");
    }
    else
    {
        Log("[PoliceLights] Hooked CEntity::ProcessLightsForEntity at 0x006FC7A0 (tramp=%p).\n", g_origProcessLightsForEntity);
    }

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        InitModulePaths();
        Config::Load();
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        ModuriD3D9Reset::Disable();
        SettingsMenu::Shutdown();
        if (g_hInitThread)
        {
            CloseHandle(g_hInitThread);
            g_hInitThread = nullptr;
        }
        for (int i = 0; i < 4; ++i)
        {
            if (g_pLightbarTex[i])
            {
                g_pLightbarTex[i]->Release();
                g_pLightbarTex[i] = nullptr;
            }
        }
    }
    return TRUE;
}
