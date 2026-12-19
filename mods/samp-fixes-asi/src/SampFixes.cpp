#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <tlhelp32.h>
#include <d3d9.h>
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>

// ============================================================================
// SampFixes.asi by moduri.ro
//
// Standalone SA-MP Engine, TextDraw & Shader Compatibility Fix Plugin:
//   1. MaterialText & Shader Compatibility:
//      - Resolves missing / distorted text & black plates under Proper Shaders
//        (Map = 1 / DeferredRenderer = 1) by bridging real D3D textures on
//        RwRaster during CObject::Render.
//      - Blocks SetDynamicObjectMaterial(..., "none", "none") ("blanktex")
//        from drawing dark reflective rectangular boxes in shader passes.
//      - Crisp cutout alpha-testing for transparent-background MaterialText
//        without forward reflection tint boxes.
//   2. TextDraw & HUD Help Box Wrap Fix:
//      - Fixes inverted left-aligned TextDraw background boxes and vertical
//        1-word-per-line text wrapping when CFont::m_fWrapx < posX.
//      - Sanitizes corrupted CHud::m_fHelpMessageBoxWidth (0x008D0934).
//      - Suppresses singleplayer hunger ("NOTEAT" help box & health/fat drain)
//        triggered by rapid clock changes in SA-MP.
//
// Supports SA-MP 0.3.7-R1, R2, R3, R3-1, R4, R4-2, R5-1, and 0.3.DL-R1.
// ============================================================================

#pragma comment(linker, "/EXPORT:samp_fixes_info=_samp_fixes_info@0")

extern "C" __declspec(dllexport) const char* __stdcall samp_fixes_info()
{
    return "SampFixes.asi v1.0 by moduri.ro - SA-MP Engine, TextDraw & Shader Compatibility Fixes";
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

static constexpr uint8_t RW_RASTERFORMAT_8888 = 0x05;
static constexpr uint8_t RW_RASTERFORMAT_888  = 0x06;
static constexpr int     RW_RENDERSTATE_ALPHATESTFUNCTIONREF = 30;

// ----------------------------------------------------------------------------
// Globals & Configuration
// ----------------------------------------------------------------------------
static HMODULE g_hSelf = nullptr;
static HANDLE  g_hInitThread = nullptr;
static volatile LONG g_bShuttingDown = 0;

static char g_moduleDir[MAX_PATH] = {};
static char g_logPath[MAX_PATH]   = {};
static char g_iniPath[MAX_PATH]   = {};

static bool g_bFixMaterialText          = true;
static bool g_bHideBlankTex             = true;
static int  g_nCutoutAlphaRef           = 96;
static bool g_bCutoutTransparent        = true;
static bool g_bFixPreviewModels         = true;
static bool g_bFixHelpBoxWidth          = true;
static bool g_bFixVerticalMouseSens     = true;
static bool g_bDefaultRadioOff          = true;
static int  g_nBulletTraceLifetimeMs    = 5000;
static bool g_bBulletHoles              = true;
static int  g_nBulletHoleLifetimeMs     = 60000;
static bool g_bWeaponsOnBack            = true;
static bool g_bBicycleLights            = true;
static bool g_bDisableFrameLimiter      = false;
static bool g_bUnlockFpsLimit           = true;
static bool g_bFixVideoMode             = true;
static bool g_bDisableNvidiaThreadedOpt = true;
static bool g_bCustomEscMenu            = true;
static bool g_bRememberCameraZoom       = true;
static int  g_nSavedPedZoom             = -1;
static int  g_nSavedCarZoom             = -1;
static bool g_bEnableMultiprocess       = true;
static bool g_bEnableRecon              = true;
static bool g_bCarSpeedFpsFix           = true;
static bool g_bInfiniteRun              = true;
static bool g_bMapZoomFix               = true;
static bool g_bPSBulletHolesConfigured  = false;
static bool g_bEnableLog                = false;

// SA-MP runtime pointers & struct offsets
static uint32_t*          g_pbIsRenderingSampObject      = nullptr;
static uint8_t**          g_ppCurrentRenderingSampObject = nullptr;
static RwTexturePartial** g_ppBlankTex                   = nullptr;
static uint32_t           g_offMatTex    = 0;
static uint32_t           g_offDummyD3D  = 0;
static uint32_t           g_offRealD3D   = 0;

// Proper Shaders runtime pointers
static int32_t*       g_pPSRenderPass       = nullptr;
static const uint8_t* g_pbPSDeferredEnabled = nullptr;
static uint8_t*       g_pbPSSampDetected    = nullptr;
static uint8_t*       g_pbPSReversedDepth   = nullptr;
static int32_t*       g_pPSMapPipeline      = nullptr;
static int32_t*       g_pPSVehiclesPipeline = nullptr;
static int32_t*       g_pPSSkinsPipeline    = nullptr;
static uint8_t*       g_pbPSBatchMap        = nullptr;
static uint8_t*       g_pbPSBatchVeh        = nullptr;
static uint8_t*       g_pbPSBatchPed        = nullptr;
static const uint8_t* g_pbPSInWaterRefl     = nullptr;
static const uint8_t* g_pbPSInShadowPass    = nullptr;
static const uint8_t* g_pbPSInEnvMapPass    = nullptr;
static void* const*   g_ppPSReflCamera      = nullptr;

// Trampolines
static void* g_origCObjectRender          = nullptr;
static void* g_origPSAlphaCheck           = nullptr;
static void* g_origPSDrawPrim             = nullptr;
static void* g_origCHudDrawHelpText       = nullptr;
static void* g_origRwCameraBeginUpdate    = nullptr;
static void* g_origRwCameraEndUpdate      = nullptr;
static void* g_origPSMapRenderCB          = nullptr;
static void* g_origPSVehRenderCB          = nullptr;
static void* g_origPSSkinRenderCB         = nullptr;

// Render-time state (game render thread)
struct ActiveTextSlot
{
    RwTexturePartial* rwTex;
    bool              isTransparent;
};

static int            g_sampObjRenderDepth = 0;
static ActiveTextSlot g_activeTextSlots[16] = {};
static int            g_activeTextCount = 0;
static bool           g_bCurMeshUseCutoutAlphaRef = false;

typedef int(__cdecl* RwRenderStateSetFn)(int state, uint32_t value);
static RwRenderStateSetFn g_origRwRenderStateSet = nullptr;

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

    snprintf(g_logPath, sizeof(g_logPath), "%s\\SampFixes.log", g_moduleDir);
    snprintf(g_iniPath, sizeof(g_iniPath), "%s\\SampFixes.ini", g_moduleDir);
}

static void LoadConfig()
{
    DWORD attr = GetFileAttributesA(g_iniPath);
    if (attr == INVALID_FILE_ATTRIBUTES)
    {
        FILE* f = fopen(g_iniPath, "w");
        if (f)
        {
            fputs(
                "; ==============================================================================\n"
                "; SampFixes.ini by moduri.ro\n"
                "; Configuration file for SampFixes.asi (SA-MP Engine, UI & Shader Compatibility)\n"
                "; ==============================================================================\n\n"
                "[MaterialFix]\n"
                "FixMaterialText=1\n"
                "HideBlankTex=1\n"
                "CutoutAlphaRef=96\n"
                "CutoutTransparentText=1\n"
                "FixPreviewModels=1\n\n"
                "[UIFix]\n"
                "FixHelpBoxWidth=1\n\n"
                "[AudioFix]\n"
                "DefaultRadioOff=1\n\n"
                "[VisualFix]\n"
                "BulletTraceLifetimeMs=5000\n"
                "BulletHoles=1\n"
                "BulletHoleLifetimeMs=60000\n"
                "WeaponsOnBack=1\n"
                "BicycleLights=1\n"
                "CarSpeedFpsFix=1\n"
                "DisableFrameLimiter=0\n"
                "UnlockFpsLimit=1\n"
                "FixVideoMode=1\n"
                "DisableNvidiaThreadedOpt=1\n\n"
                "[PauseFix]\n"
                "CustomEscMenu=1\n\n"
                "[CameraFix]\n"
                "RememberCameraZoom=1\n"
                "PedCameraZoom=-1\n"
                "CarCameraZoom=-1\n\n"
                "[Multiprocess]\n"
                "EnableMultiprocess=1\n\n"
                "[NetworkFix]\n"
                "EnableRecon=1\n\n"
                "[GameplayFix]\n"
                "InfiniteRun=1\n\n"
                "[Diagnostics]\n"
                "EnableLog=0\n",
                f);
            fclose(f);
        }
    }

    g_bFixMaterialText          = GetPrivateProfileIntA("MaterialFix", "FixMaterialText", 1, g_iniPath) != 0;
    g_bHideBlankTex             = GetPrivateProfileIntA("MaterialFix", "HideBlankTex", 1, g_iniPath) != 0;
    g_nCutoutAlphaRef           = std::clamp(static_cast<int>(GetPrivateProfileIntA("MaterialFix", "CutoutAlphaRef", 96, g_iniPath)), 1, 254);
    g_bCutoutTransparent        = GetPrivateProfileIntA("MaterialFix", "CutoutTransparentText", 1, g_iniPath) != 0;
    g_bFixPreviewModels         = GetPrivateProfileIntA("MaterialFix", "FixPreviewModels", 1, g_iniPath) != 0;

    g_bFixHelpBoxWidth          = GetPrivateProfileIntA("UIFix", "FixHelpBoxWidth", 1, g_iniPath) != 0;
    g_bFixVerticalMouseSens     = GetPrivateProfileIntA("InputFix", "FixVerticalMouseSens", 1, g_iniPath) != 0;
    g_bDefaultRadioOff          = GetPrivateProfileIntA("AudioFix", "DefaultRadioOff", 1, g_iniPath) != 0;
    g_nBulletTraceLifetimeMs    = std::clamp(static_cast<int>(GetPrivateProfileIntA("VisualFix", "BulletTraceLifetimeMs", 5000, g_iniPath)), 0, 15000);
    g_bBulletHoles              = GetPrivateProfileIntA("VisualFix", "BulletHoles", 1, g_iniPath) != 0;
    g_nBulletHoleLifetimeMs     = std::clamp(static_cast<int>(GetPrivateProfileIntA("VisualFix", "BulletHoleLifetimeMs", 60000, g_iniPath)), 5000, 300000);
    g_bWeaponsOnBack            = GetPrivateProfileIntA("VisualFix", "WeaponsOnBack", 1, g_iniPath) != 0;
    g_bBicycleLights            = GetPrivateProfileIntA("VisualFix", "BicycleLights", 1, g_iniPath) != 0;
    g_bCarSpeedFpsFix           = GetPrivateProfileIntA("VisualFix", "CarSpeedFpsFix", 1, g_iniPath) != 0;
    g_bMapZoomFix               = GetPrivateProfileIntA("VisualFix", "MapZoomFix", 1, g_iniPath) != 0;
    g_bDisableFrameLimiter      = GetPrivateProfileIntA("VisualFix", "DisableFrameLimiter", 0, g_iniPath) != 0;
    g_bUnlockFpsLimit           = GetPrivateProfileIntA("VisualFix", "UnlockFpsLimit", 1, g_iniPath) != 0;
    g_bFixVideoMode             = GetPrivateProfileIntA("VisualFix", "FixVideoMode", 1, g_iniPath) != 0;
    g_bDisableNvidiaThreadedOpt = GetPrivateProfileIntA("VisualFix", "DisableNvidiaThreadedOpt", 1, g_iniPath) != 0;
    g_bCustomEscMenu            = GetPrivateProfileIntA("PauseFix", "CustomEscMenu", 1, g_iniPath) != 0;
    g_bRememberCameraZoom       = GetPrivateProfileIntA("CameraFix", "RememberCameraZoom", 1, g_iniPath) != 0;
    g_nSavedPedZoom             = static_cast<int>(GetPrivateProfileIntA("CameraFix", "PedCameraZoom", -1, g_iniPath));
    g_nSavedCarZoom             = static_cast<int>(GetPrivateProfileIntA("CameraFix", "CarCameraZoom", -1, g_iniPath));
    g_bEnableMultiprocess       = GetPrivateProfileIntA("Multiprocess", "EnableMultiprocess", 1, g_iniPath) != 0;
    g_bEnableRecon              = GetPrivateProfileIntA("NetworkFix", "EnableRecon", 1, g_iniPath) != 0;
    g_bInfiniteRun              = GetPrivateProfileIntA("GameplayFix", "InfiniteRun", 1, g_iniPath) != 0;

    g_bEnableLog                = GetPrivateProfileIntA("Diagnostics", "EnableLog", 0, g_iniPath) != 0;
}

static void Log(const char* fmt, ...)
{
    if (!g_bEnableLog)
        return;

    char buf[512];
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);

    OutputDebugStringA(buf);

    // Bound normal diagnostics without touching the separate crash report.
    static volatile LONG lines = 0;
    LONG line = InterlockedIncrement(&lines);
    if (line > 256) return;
    FILE* f = fopen(g_logPath, line == 1 ? "w" : "a");
    if (f)
    {
        fputs(buf, f);
        fclose(f);
    }
}

// ----------------------------------------------------------------------------
// Memory & PE Pattern Helpers
// ----------------------------------------------------------------------------
static inline bool IsLikelyUserPtr(const void* ptr)
{
    uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= 0x10000u && addr <= 0x7FFF0000u;
}

static bool GetModuleTextSection(HMODULE hMod, const uint8_t*& outStart, size_t& outSize)
{
    if (!hMod) return false;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(hMod);
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
    {
        if (memcmp(sec[i].Name, ".text", 5) == 0)
        {
            outStart = base + sec[i].VirtualAddress;
            outSize  = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            return true;
        }
    }

    outStart = base + nt->OptionalHeader.BaseOfCode;
    outSize  = nt->OptionalHeader.SizeOfCode;
    return outSize > 0;
}

static const uint8_t* FindPattern(const uint8_t* start, size_t size, const uint8_t* pat, const char* mask)
{
    size_t patLen = strlen(mask);
    if (size < patLen) return nullptr;
    size_t limit = size - patLen;
    for (size_t i = 0; i <= limit; ++i)
    {
        bool match = true;
        for (size_t j = 0; j < patLen; ++j)
        {
            if (mask[j] == 'x' && start[i + j] != pat[j])
            {
                match = false;
                break;
            }
        }
        if (match)
            return start + i;
    }
    return nullptr;
}

static const uint8_t* FindBytesInModule(HMODULE hMod, const uint8_t* bytes, size_t len)
{
    const uint8_t* base = reinterpret_cast<const uint8_t*>(hMod);
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
    {
        size_t sLen = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        if (sLen < len) continue;
        const uint8_t* sPtr = base + sec[i].VirtualAddress;
        if ((sec[i].Characteristics & IMAGE_SCN_MEM_READ) == 0) continue;
        for (size_t k = 0; k <= sLen - len; ++k)
        {
            if (memcmp(sPtr + k, bytes, len) == 0)
                return sPtr + k;
        }
    }
    return nullptr;
}

// ----------------------------------------------------------------------------
// Clean x86 Jump Hook Helper (Cross-Module Thread-Safe)
// ----------------------------------------------------------------------------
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

        FlushInstructionCache(GetCurrentProcess(), tramp, 5);
        *outOrigTrampoline = tramp;

        *reinterpret_cast<int32_t*>(target + 1) =
            static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));

        FlushInstructionCache(GetCurrentProcess(), target, 5);
        VirtualProtect(target, 16, oldProt, &oldProt);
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

    FlushInstructionCache(GetCurrentProcess(), tramp, copyLen + 5);
    *outOrigTrampoline = tramp;

    target[0] = 0xE9;
    *reinterpret_cast<int32_t*>(target + 1) =
        static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
    for (size_t i = 5; i < copyLen; ++i)
        target[i] = 0x90;

    FlushInstructionCache(GetCurrentProcess(), target, copyLen);
    VirtualProtect(target, 16, oldProt, &oldProt);
    return true;
}

// ----------------------------------------------------------------------------
// SA-MP Runtime Discovery
// ----------------------------------------------------------------------------
static const char* GetSampVersionName(HMODULE hSamp)
{
    const uint8_t* base = reinterpret_cast<const uint8_t*>(hSamp);
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return "Unknown";
    const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return "Unknown";

    switch (nt->OptionalHeader.AddressOfEntryPoint)
    {
    case 0x31DF13: return "0.3.7-R1";
    case 0x3195DD: return "0.3.7-R2";
    case 0xCC490:  return "0.3.7-R3";
    case 0xCC4D0:  return "0.3.7-R3-1";
    case 0xCBCB0:  return "0.3.7-R4";
    case 0xCBCD0:  return "0.3.7-R4-2";
    case 0xCBC90:  return "0.3.7-R5-1";
    case 0xFDB60:  return "0.3.DL-R1";
    default:       return "Unknown";
    }
}

static bool ResolveSampOffsets(HMODULE hSamp)
{
    const uint8_t* textStart = nullptr;
    size_t textSize = 0;
    if (!GetModuleTextSection(hSamp, textStart, textSize))
        return false;

    static const uint8_t kSetTexPat[] = {
        0xA1, 0,0,0,0, 0x85, 0xC0, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x14,
        0x74, 0, 0x8B, 0x0D, 0,0,0,0, 0x85, 0xC9, 0x74, 0, 0x33, 0xC0
    };
    const uint8_t* m = FindPattern(textStart, textSize, kSetTexPat, "x????xxxxxxxxx?xx????xxx?xx");
    if (!m)
    {
        Log("[SampFixes] ERROR: SetTexture signature not found in samp.dll (%s).\n",
            GetSampVersionName(hSamp));
        return false;
    }

    g_pbIsRenderingSampObject      = *reinterpret_cast<uint32_t* const*>(m + 1);
    g_ppCurrentRenderingSampObject = *reinterpret_cast<uint8_t** const*>(m + 17);

    const uint8_t* scan = m + sizeof(kSetTexPat);
    for (int k = 0; k < 48; ++k)
    {
        if (scan[k] == 0x39 && (scan[k + 1] & 0xC7) == 0x84)
        {
            uint32_t off1 = *reinterpret_cast<const uint32_t*>(scan + k + 3);
            if (off1 >= 0x400 && off1 <= 0x4000)
            {
                for (int j = k + 7; j < k + 24; ++j)
                {
                    if (scan[j] == 0x8B && (scan[j + 1] & 0xC7) == 0x84)
                    {
                        uint32_t off2 = *reinterpret_cast<const uint32_t*>(scan + j + 3);
                        if (off2 == off1 + 0x40)
                        {
                            g_offDummyD3D = off1;
                            g_offRealD3D  = off2;
                            break;
                        }
                    }
                }
            }
            if (g_offDummyD3D != 0)
                break;
        }
    }

    if (!g_offDummyD3D || !g_offRealD3D)
    {
        Log("[SampFixes] ERROR: Failed to extract D3D texture array offsets from SetTexture.\n");
        return false;
    }

    static const uint8_t kMatTextPat[] = {
        0x83, 0xFB, 0x10, 0x56, 0x8B, 0xF1, 0x0F, 0x8F, 0,0,0,0, 0x8B, 0x84
    };
    const uint8_t* mt = FindPattern(textStart, textSize, kMatTextPat, "xxxxxxxx????xx");
    if (mt)
    {
        uint32_t candidate = *reinterpret_cast<const uint32_t*>(mt + 15);
        if (candidate >= 0x100 && candidate < g_offDummyD3D)
            g_offMatTex = candidate;
    }
    if (g_offMatTex == 0)
        g_offMatTex = g_offDummyD3D - 0xEF4;

    const uint8_t* blankStr = FindBytesInModule(hSamp, reinterpret_cast<const uint8_t*>("blanktex"), 9);
    if (blankStr)
    {
        uint32_t strVA = reinterpret_cast<uint32_t>(blankStr);
        uint8_t pushPat[10] = { 0x68, 0,0,0,0, 0x68, 0,0,0,0 };
        *reinterpret_cast<uint32_t*>(pushPat + 1) = strVA;
        *reinterpret_cast<uint32_t*>(pushPat + 6) = strVA;

        const uint8_t* cur = textStart;
        size_t rem = textSize;
        while (rem > 32)
        {
            const uint8_t* hit = FindPattern(cur, rem, pushPat, "xxxxxxxxxx");
            if (!hit) break;
            for (int k = 10; k < 32; ++k)
            {
                if (hit[k] == 0xA3) // mov [g_pBlankTex], eax
                {
                    g_ppBlankTex = *reinterpret_cast<RwTexturePartial** const*>(hit + k + 1);
                    break;
                }
            }
            if (g_ppBlankTex) break;
            size_t adv = static_cast<size_t>((hit - cur) + 1);
            cur += adv;
            rem -= adv;
        }
    }

    Log("[SampFixes] SA-MP %s resolved: active=0x%p, curObj=0x%p, matTex=+0x%X, dummy=+0x%X, real=+0x%X, blank=0x%p\n",
        GetSampVersionName(hSamp),
        g_pbIsRenderingSampObject,
        g_ppCurrentRenderingSampObject,
        g_offMatTex,
        g_offDummyD3D,
        g_offRealD3D,
        g_ppBlankTex ? *g_ppBlankTex : nullptr);

    return true;
}

// ----------------------------------------------------------------------------
// SA-MP 2D TextDraw Preview Model Render Fix (Proper Shaders Compatibility)
//
// Resolves flat blue-grey silhouettes and missing textures on /skins, /showid,
// /pass, inventory, and all other SA-MP TextDraw preview models (Font 5).
//
// Verified Root Cause Under Proper Shaders:
//   SA-MP's CSnapshotHelper renders Ped, Object, and Vehicle preview snapshots
//   into an offscreen 256x256 RwCamera texture (curCamera != Scene.m_pRwCamera)
//   at world position (0, 0, 50) using a white ambient RpLight.
//   Proper Shaders replaces the RenderWare D3D9 node render callbacks on:
//     - CCustomBuildingPipeline / BuildingDNPipeline -> LitMap  (0x10081A40)
//     - CCustomCarEnvMapPipeline                     -> LitVeh  (0x1012F580)
//     - RpSkin D3D9 pipeline (patched at 0x007CB276) -> LitSkin (0x10113480)
//   When those custom shaders execute on SA-MP's offscreen snapshot camera
//   (outside RenderScene's deferred G-buffer and kilometers from the 3D world
//   camera), atmosphere/distance fog & deferred shaders flatten every model
//   into a solid blue-grey silhouette (#505B6F).
//
// Fix:
//   1. Hook RwCameraBeginUpdate (0x007EE190) & RwCameraEndUpdate (0x007EE180)
//      to detect SA-MP offscreen snapshot rendering (curCamera != mainCamera
//      and not inside Proper Shaders' shadow/envmap/water reflection passes),
//      isolating D3D9 state with a stateblock and resetting leftover shader,
//      MRT, fog, and texture stage states cleanly.
//   2. Hook Proper Shaders' 3 actual render callbacks (MapRenderCB, VehRenderCB,
//      SkinRenderCB) and redirect snapshot draws directly to GTA SA's native
//      vanilla callbacks (rxD3D9DefaultRenderCallback 0x00756DF0 for static
//      objects & vehicles, _rxD3D9SkinAtomicAllInOneRenderCB 0x00761030 for peds).
// ----------------------------------------------------------------------------
typedef void*(__cdecl* RwCameraUpdateFn)(void* camera);
typedef void (__cdecl* RwD3D9RenderCBFn)(void* repEntry, void* object, uint8_t type, uint32_t flags);
typedef void (__cdecl* RwD3D9SkinRenderCBFn)(void* resEntryHeader, void* mesh);
typedef int  (__cdecl* RwD3D9SetRenderStateFn)(uint32_t state, uint32_t value);
typedef int  (__cdecl* RwD3D9SetTextureStageStateFn)(uint32_t stage, uint32_t type, uint32_t value);
typedef int  (__cdecl* RwD3D9SetTextureFn)(void* rwTexture, uint32_t stage);
typedef void (__cdecl* RwD3D9FlushStatesFn)();

static int                     s_nSnapshotDepth       = 0;
static void*                   s_pActiveSnapshotCam   = nullptr;
static IDirect3DVertexShader9* s_pSnapshotOrigVS      = nullptr;
static IDirect3DPixelShader9*  s_pSnapshotOrigPS      = nullptr;
static IDirect3DSurface9*      s_pSnapshotOrigMRT[3]  = {};
static DWORD                   s_savedRS[12]          = {};
static bool                    s_hasSavedRS           = false;
static int                     s_logBeginCount        = 0;
static int                     s_logMapCount          = 0;
static int                     s_logVehCount          = 0;
static int                     s_logSkinCount         = 0;

static const D3DRENDERSTATETYPE kSnapshotSavedRS[12] = {
    D3DRS_FOGENABLE,
    D3DRS_ALPHATESTENABLE,
    D3DRS_ALPHAREF,
    D3DRS_ALPHAFUNC,
    D3DRS_STENCILENABLE,
    D3DRS_SEPARATEALPHABLENDENABLE,
    D3DRS_SRGBWRITEENABLE,
    D3DRS_SCISSORTESTENABLE,
    D3DRS_CLIPPLANEENABLE,
    D3DRS_COLORWRITEENABLE,
    D3DRS_ZFUNC,
    D3DRS_BLENDOP
};

static void InvalidateRwD3D9ShaderCache()
{
    *reinterpret_cast<unsigned*>(0x008E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x008E2444)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E2448)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E244C)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E2450)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    // Also invalidate RwD3D9SetSurfaceProperties (0x007FC4D0) cache so D3DMATERIAL9 is always re-applied
    *reinterpret_cast<uint32_t*>(0x00C9A5F4) = 0xFFFFFFFFu;
}

static void ForceRwAndD3DRenderState(IDirect3DDevice9* pDev, uint32_t state, uint32_t val)
{
    // Poison RW's render-state cache slot (0x00C991D0 + state*8) so RW always tracks & flushes
    *reinterpret_cast<uint32_t*>(0x00C991D0 + state * 8) = val ^ 0xFFFFFFFFu;
    reinterpret_cast<RwD3D9SetRenderStateFn>(0x007FC2D0)(state, val);
    if (pDev)
        pDev->SetRenderState(static_cast<D3DRENDERSTATETYPE>(state), val);
}

static void ForceRwAndD3DTSS(IDirect3DDevice9* pDev, uint32_t stage, uint32_t type, uint32_t val)
{
    uint32_t idx = stage * 33 + type;
    *reinterpret_cast<uint32_t*>(0x00C980F8 + idx * 8) = val ^ 0xFFFFFFFFu;
    reinterpret_cast<RwD3D9SetTextureStageStateFn>(0x007FC340)(stage, type, val);
    if (pDev)
        pDev->SetTextureStageState(stage, static_cast<D3DTEXTURESTAGESTATETYPE>(type), val);
}

static void SyncRwCachedStateToD3D(IDirect3DDevice9* pDev, uint32_t state)
{
    if (!pDev) return;
    uint32_t cachedVal = *reinterpret_cast<uint32_t*>(0x00C991D0 + state * 8);
    pDev->SetRenderState(static_cast<D3DRENDERSTATETYPE>(state), cachedVal);
}

static bool IsNonPSOffscreenCamera(void* cam)
{
    if (!cam || !IsLikelyUserPtr(cam))
        return false;

    void* mainCam = *reinterpret_cast<void**>(0x00C1703C); // Scene.m_pRwCamera
    if (cam == mainCam)
        return false;

    // Never interfere with Proper Shaders' own shadow / envmap / water reflection passes
    if (g_pbPSInShadowPass && *g_pbPSInShadowPass != 0)
        return false;
    if (g_pbPSInEnvMapPass && *g_pbPSInEnvMapPass != 0)
        return false;
    if (g_pbPSInWaterRefl && *g_pbPSInWaterRefl != 0)
        return false;
    if (g_ppPSReflCamera && *g_ppPSReflCamera == cam)
        return false;

    // SA-MP preview snapshot cameras use a square render target >= 128x128 (256x256 default);
    // skip GTA SA's small 64x64 shadow cameras.
    __try {
        RwRasterPartial* fb = *reinterpret_cast<RwRasterPartial**>(reinterpret_cast<uint8_t*>(cam) + 0x60);
        if (!fb || !IsLikelyUserPtr(fb) || fb->width < 128 || fb->height < 128 || fb->width != fb->height)
            return false;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }

    return true;
}

static bool IsSampSnapshotActive()
{
    if (!g_bFixPreviewModels)
        return false;
    if (s_nSnapshotDepth > 0)
        return true;

    // Fallback check using RenderWare's active camera pointer
    uint8_t* rwGlobals = *reinterpret_cast<uint8_t**>(0x00C97B24);
    if (!rwGlobals || !IsLikelyUserPtr(rwGlobals))
        return false;
    void* curCam = *reinterpret_cast<void**>(rwGlobals);
    return IsNonPSOffscreenCamera(curCam);
}

static void PrepareVanillaDrawState(bool isSkin)
{
    __try {
        IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        if (!pDev || !IsLikelyUserPtr(pDev))
            return;

        // Unbind any Proper Shaders pixel shader (and vertex shader for fixed-function objects/vehicles)
        pDev->SetPixelShader(nullptr);
        if (!isSkin)
            pDev->SetVertexShader(nullptr);

        // Invalidate RW's VDecl/IB/FVF and surface-property caches, and sync VS/PS cache to nullptr
        InvalidateRwD3D9ShaderCache();
        *reinterpret_cast<void**>(0x008E2450) = nullptr;
        if (!isSkin)
            *reinterpret_cast<void**>(0x008E244C) = nullptr;

        // Flush any pending RW state changes and sync critical RW states onto D3D9 hardware
        reinterpret_cast<RwD3D9FlushStatesFn>(0x007FC200)();
        SyncRwCachedStateToD3D(pDev, D3DRS_LIGHTING);
        SyncRwCachedStateToD3D(pDev, D3DRS_AMBIENT);
        SyncRwCachedStateToD3D(pDev, D3DRS_ZENABLE);
        SyncRwCachedStateToD3D(pDev, D3DRS_ZWRITEENABLE);
        SyncRwCachedStateToD3D(pDev, D3DRS_ALPHABLENDENABLE);
        SyncRwCachedStateToD3D(pDev, D3DRS_SRCBLEND);
        SyncRwCachedStateToD3D(pDev, D3DRS_DESTBLEND);
        SyncRwCachedStateToD3D(pDev, D3DRS_CULLMODE);
        SyncRwCachedStateToD3D(pDev, D3DRS_SHADEMODE);
        SyncRwCachedStateToD3D(pDev, D3DRS_COLORVERTEX);
        SyncRwCachedStateToD3D(pDev, D3DRS_DIFFUSEMATERIALSOURCE);
        SyncRwCachedStateToD3D(pDev, D3DRS_AMBIENTMATERIALSOURCE);
        SyncRwCachedStateToD3D(pDev, D3DRS_EMISSIVEMATERIALSOURCE);
        SyncRwCachedStateToD3D(pDev, D3DRS_SPECULARMATERIALSOURCE);

        // Reset Proper Shaders' fog, high alpha-ref cutout (200/254), stencil, and separate-alpha states
        ForceRwAndD3DRenderState(pDev, D3DRS_FOGENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_ALPHATESTENABLE, TRUE);
        ForceRwAndD3DRenderState(pDev, D3DRS_ALPHAREF, 1);
        ForceRwAndD3DRenderState(pDev, D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        ForceRwAndD3DRenderState(pDev, D3DRS_STENCILENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_SRGBWRITEENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_SCISSORTESTENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_CLIPPLANEENABLE, 0);
        ForceRwAndD3DRenderState(pDev, D3DRS_COLORWRITEENABLE, 0x0Fu);
        ForceRwAndD3DRenderState(pDev, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        ForceRwAndD3DRenderState(pDev, D3DRS_BLENDOP, D3DBLENDOP_ADD);

        // Clear stage 0 texture cache & force clean stage 0/1/2 TSS so vanilla callback binds cleanly
        reinterpret_cast<RwD3D9SetTextureFn>(0x007FDE70)(nullptr, 0);
        pDev->SetTexture(0, nullptr);
        pDev->SetTexture(1, nullptr);
        pDev->SetTexture(2, nullptr);
        pDev->SetTexture(3, nullptr);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLOROP,   D3DTOP_MODULATE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAOP,   D3DTOP_MODULATE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        ForceRwAndD3DTSS(pDev, 1, D3DTSS_COLOROP,   D3DTOP_DISABLE);
        ForceRwAndD3DTSS(pDev, 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE);
        pDev->SetTextureStageState(2, D3DTSS_COLOROP, D3DTOP_DISABLE);
        pDev->SetTextureStageState(2, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void* __cdecl Hook_RwCameraBeginUpdate(void* cam)
{
    RwCameraUpdateFn origFn = reinterpret_cast<RwCameraUpdateFn>(g_origRwCameraBeginUpdate);
    if (!g_bFixPreviewModels || !origFn)
        return origFn ? origFn(cam) : nullptr;

    bool isSnap = IsNonPSOffscreenCamera(cam);
    if (isSnap && s_nSnapshotDepth == 0)
    {
        __try {
            IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
            if (pDev && IsLikelyUserPtr(pDev))
            {
                s_pSnapshotOrigVS = nullptr;
                s_pSnapshotOrigPS = nullptr;
                pDev->GetVertexShader(&s_pSnapshotOrigVS);
                pDev->GetPixelShader(&s_pSnapshotOrigPS);

                for (DWORD i = 0; i < 3; ++i)
                {
                    s_pSnapshotOrigMRT[i] = nullptr;
                    if (FAILED(pDev->GetRenderTarget(i + 1, &s_pSnapshotOrigMRT[i])))
                        s_pSnapshotOrigMRT[i] = nullptr;
                }

                for (int i = 0; i < 12; ++i)
                    pDev->GetRenderState(kSnapshotSavedRS[i], &s_savedRS[i]);
                s_hasSavedRS = true;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            s_hasSavedRS = false;
        }
    }

    void* ret = origFn(cam);

    if (isSnap)
    {
        if (s_nSnapshotDepth == 0)
        {
            s_pActiveSnapshotCam = cam;
            __try {
                IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
                if (pDev && IsLikelyUserPtr(pDev))
                {
                    // Unbind any Proper Shaders G-buffer MRTs so we only render to RT0 (SA-MP snapshot texture)
                    for (DWORD i = 1; i <= 3; ++i)
                        pDev->SetRenderTarget(i, nullptr);
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
            }
            PrepareVanillaDrawState(false);

            if (s_logBeginCount < 16)
            {
                ++s_logBeginCount;
                int w = 0, h = 0;
                __try {
                    RwRasterPartial* fb = *reinterpret_cast<RwRasterPartial**>(reinterpret_cast<uint8_t*>(cam) + 0x60);
                    if (fb && IsLikelyUserPtr(fb)) { w = fb->width; h = fb->height; }
                }
                __except (EXCEPTION_EXECUTE_HANDLER) {}
                Log("[SampFixes] Preview snapshot BeginUpdate #%d: cam=%p (%dx%d)\n", s_logBeginCount, cam, w, h);
            }
        }
        ++s_nSnapshotDepth;
    }

    return ret;
}

static void LogExceptionContext(const char* tag, DWORD code, void* addr)
{
    char modName[MAX_PATH] = "unknown";
    uintptr_t rva = reinterpret_cast<uintptr_t>(addr);
    HMODULE hMod = nullptr;
    if (addr && GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(addr), &hMod) && hMod)
    {
        char full[MAX_PATH] = {};
        if (GetModuleFileNameA(hMod, full, MAX_PATH))
        {
            const char* base = strrchr(full, '\\');
            strncpy_s(modName, base ? (base + 1) : full, _TRUNCATE);
        }
        rva = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(hMod);
    }
    Log("[SampFixes] EXCEPTION in %s: code=0x%08X addr=%p (%s+0x%X)\n",
        tag, code, addr, modName, static_cast<unsigned>(rva));
}

static int CaptureExceptionFilter(EXCEPTION_POINTERS* ep, DWORD* outCode, void** outAddr)
{
    if (ep && ep->ExceptionRecord)
    {
        if (outCode) *outCode = ep->ExceptionRecord->ExceptionCode;
        if (outAddr) *outAddr = ep->ExceptionRecord->ExceptionAddress;
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static bool CallVanillaRenderCBSafe(RwD3D9RenderCBFn fn, void* repEntry, void* object, uint8_t type, uint32_t flags, const char* tag)
{
    DWORD exCode = 0;
    void* exAddr = nullptr;
    __try {
        fn(repEntry, object, type, flags);
        return true;
    }
    __except (CaptureExceptionFilter(GetExceptionInformation(), &exCode, &exAddr)) {
        LogExceptionContext(tag, exCode, exAddr);
        return false;
    }
}

static bool CallVanillaSkinRenderCBSafe(RwD3D9SkinRenderCBFn fn, void* resEntryHeader, void* mesh, const char* tag)
{
    DWORD exCode = 0;
    void* exAddr = nullptr;
    __try {
        fn(resEntryHeader, mesh);
        return true;
    }
    __except (CaptureExceptionFilter(GetExceptionInformation(), &exCode, &exAddr)) {
        LogExceptionContext(tag, exCode, exAddr);
        return false;
    }
}

static int s_logEndCount = 0;

static void* __cdecl Hook_RwCameraEndUpdate(void* cam)
{
    RwCameraUpdateFn origFn = reinterpret_cast<RwCameraUpdateFn>(g_origRwCameraEndUpdate);
    void* ret = origFn ? origFn(cam) : nullptr;

    if (s_nSnapshotDepth > 0 && cam == s_pActiveSnapshotCam)
    {
        --s_nSnapshotDepth;
        if (s_nSnapshotDepth == 0)
        {
            s_pActiveSnapshotCam = nullptr;
            __try {
                IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
                if (pDev && IsLikelyUserPtr(pDev))
                {
                    for (DWORD i = 0; i < 3; ++i)
                    {
                        if (s_pSnapshotOrigMRT[i])
                        {
                            pDev->SetRenderTarget(i + 1, s_pSnapshotOrigMRT[i]);
                            s_pSnapshotOrigMRT[i]->Release();
                            s_pSnapshotOrigMRT[i] = nullptr;
                        }
                    }

                    if (s_hasSavedRS)
                    {
                        for (int i = 0; i < 12; ++i)
                            ForceRwAndD3DRenderState(pDev, kSnapshotSavedRS[i], s_savedRS[i]);
                        s_hasSavedRS = false;
                    }

                    pDev->SetVertexShader(s_pSnapshotOrigVS);
                    pDev->SetPixelShader(s_pSnapshotOrigPS);
                    if (s_pSnapshotOrigVS) { s_pSnapshotOrigVS->Release(); s_pSnapshotOrigVS = nullptr; }
                    if (s_pSnapshotOrigPS) { s_pSnapshotOrigPS->Release(); s_pSnapshotOrigPS = nullptr; }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
            }
            InvalidateRwD3D9ShaderCache();
            if (s_logEndCount < 16)
            {
                ++s_logEndCount;
                Log("[SampFixes] Preview snapshot EndUpdate #%d: cam=%p\n", s_logEndCount, cam);
            }
        }
    }

    return ret;
}

static void __cdecl Hook_PS_MapRenderCB(void* repEntry, void* object, uint8_t type, uint32_t flags)
{
    if (IsSampSnapshotActive())
    {
        if (!repEntry || !IsLikelyUserPtr(repEntry))
            return;

        bool loggedThis = false;
        if (s_logMapCount < 16)
        {
            ++s_logMapCount;
            loggedThis = true;
            int numMeshes = 0;
            uint32_t matCol = 0;
            void* matTex = nullptr;
            int vAlpha = -1;
            uint32_t rwLight = *reinterpret_cast<uint32_t*>(0x00C991D0 + D3DRS_LIGHTING * 8);
            uint32_t rwAmb   = *reinterpret_cast<uint32_t*>(0x00C991D0 + D3DRS_AMBIENT * 8);
            __try {
                uint8_t* hdr = reinterpret_cast<uint8_t*>(repEntry) + 0x18;
                numMeshes = *reinterpret_cast<int32_t*>(hdr + 0x04);
                if (numMeshes > 0)
                {
                    uint8_t* m0 = hdr + 0x40;
                    uint8_t* mat = *reinterpret_cast<uint8_t**>(m0 + 0x08);
                    vAlpha = *reinterpret_cast<int32_t*>(m0 + 0x0C);
                    if (mat && IsLikelyUserPtr(mat))
                    {
                        matTex = *reinterpret_cast<void**>(mat + 0x00);
                        matCol = *reinterpret_cast<uint32_t*>(mat + 0x04);
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            Log("[SampFixes] Snapshot MapCB #%d: obj=%p flags=0x%X meshes=%d tex=%p col=0x%08X vAlpha=%d light=%u amb=0x%08X\n",
                s_logMapCount, object, flags, numMeshes, matTex, matCol, vAlpha, rwLight, rwAmb);
        }
        PrepareVanillaDrawState(false);
        const bool ok = CallVanillaRenderCBSafe(
            reinterpret_cast<RwD3D9RenderCBFn>(0x00756DF0), repEntry, object, type, flags, "SnapshotMapCB");
        if (loggedThis)
            Log("[SampFixes] Snapshot MapCB #%d done (ok=%d)\n", s_logMapCount, ok ? 1 : 0);
        return;
    }
    if (g_origPSMapRenderCB)
        reinterpret_cast<RwD3D9RenderCBFn>(g_origPSMapRenderCB)(repEntry, object, type, flags);
}

static void __cdecl Hook_PS_VehRenderCB(void* repEntry, void* object, uint8_t type, uint32_t flags)
{
    if (IsSampSnapshotActive())
    {
        if (!repEntry || !IsLikelyUserPtr(repEntry))
            return;

        if (s_logVehCount < 10)
        {
            ++s_logVehCount;
            Log("[SampFixes] Preview snapshot VehRenderCB #%d -> vanilla rxD3D9DefaultRenderCallback (obj=%p, flags=0x%X)\n",
                s_logVehCount, object, flags);
        }
        PrepareVanillaDrawState(false);
        CallVanillaRenderCBSafe(
            reinterpret_cast<RwD3D9RenderCBFn>(0x00756DF0), repEntry, object, type, flags, "SnapshotVehCB");
        return;
    }
    if (g_origPSVehRenderCB)
        reinterpret_cast<RwD3D9RenderCBFn>(g_origPSVehRenderCB)(repEntry, object, type, flags);
}

static void __cdecl Hook_PS_SkinRenderCB(void* resEntryHeader, void* mesh)
{
    if (IsSampSnapshotActive())
    {
        if (!resEntryHeader || !IsLikelyUserPtr(resEntryHeader))
            return;

        if (s_logSkinCount < 10)
        {
            ++s_logSkinCount;
            Log("[SampFixes] Preview snapshot SkinRenderCB #%d -> vanilla _rxD3D9SkinAtomicAllInOneRenderCB (hdr=%p, mesh=%p)\n",
                s_logSkinCount, resEntryHeader, mesh);
        }
        PrepareVanillaDrawState(true);
        CallVanillaSkinRenderCBSafe(
            reinterpret_cast<RwD3D9SkinRenderCBFn>(0x00761030), resEntryHeader, mesh, "SnapshotSkinCB");
        return;
    }
    if (g_origPSSkinRenderCB)
        reinterpret_cast<RwD3D9SkinRenderCBFn>(g_origPSSkinRenderCB)(resEntryHeader, mesh);
}

// ----------------------------------------------------------------------------
// CObject::Render (0x0059F180) Hook — MaterialText D3D9 Bridge
// ----------------------------------------------------------------------------
struct SavedRasterSlot
{
    RwRasterPartial*   raster;
    IDirect3DTexture9* origD3D;
    int32_t            origWidth;
    int32_t            origHeight;
    uint8_t            origFormat;
};

static inline bool IsBlankTexture(const RwTexturePartial* tex)
{
    if (!IsLikelyUserPtr(tex)) return false;
    if (g_ppBlankTex && IsLikelyUserPtr(g_ppBlankTex) && tex == *g_ppBlankTex)
        return true;
    return strncmp(tex->name, "blanktex", 8) == 0;
}

static bool IsActiveTransparentMaterialText(const RwTexturePartial* tex)
{
    if (!tex || g_activeTextCount <= 0) return false;
    for (int i = 0; i < g_activeTextCount; ++i)
    {
        if (g_activeTextSlots[i].rwTex == tex)
            return g_activeTextSlots[i].isTransparent;
    }
    return false;
}

// ----------------------------------------------------------------------------
// Windows 10/11 Startup Video Mode Fix (psSelectDevice call at 0x0074629C)
// Fixes:
//   - "Cannot find 800x600x32 video mode" on missing/fresh gta_sa.set
//   - 16-bit color depth modes saved in gta_sa.set (broken on Windows 10/11)
//   - Stale / out-of-range monitor mode index after changing displays
// Silently picks matching WxHx32 or native desktop WxHx32 and notifies in
// SA-MP chat once connected (no blocking MessageBox popup).
// ----------------------------------------------------------------------------
struct RwVideoModeInfoPartial
{
    int32_t  width;
    int32_t  height;
    int32_t  depth;
    uint32_t flags;
    int32_t  refRate;
    int32_t  format;
};

static void* g_origGetVideoModeList       = nullptr;
static void* g_origSetRefreshRate         = nullptr;
static void* g_origRwD3D9ChangeVideoMode  = nullptr;
static bool  g_bVideoModeFixed            = false;
static bool  g_bVideoModeNotified         = false;
static int   g_nFixedResW                 = 0;
static int   g_nFixedResH                 = 0;
static int   g_nOldResDepth               = 0;
static DWORD g_dwVideoFixNotifyTick       = 0;
static volatile LONG g_lD3D9VideoResetFixesState = 0;

static DWORD GetDesktopRefreshRateSafe()
{
    DEVMODEW dm = {};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
        return dm.dmDisplayFrequency;
    return 0xFFFFFFFFu;
}

static int __cdecl Hook_RwD3D9ChangeVideoMode(int modeIndex);
static bool IsVideoModeUnsafe(int modeIdx, RwVideoModeInfoPartial* outInfo, D3DFORMAT* outRawFmt);
static int  FindSafe32BitVideoMode(int wantedW, int wantedH, D3DFORMAT oldFmt, int oldDepth);

static void PinModuleSafe(HMODULE hMod)
{
    if (!hMod)
        return;
    HMODULE hPinned = nullptr;
    GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCSTR>(hMod),
        &hPinned);
}

static void PinCriticalProxyModules()
{
    static const char* const kPinnedModules[] = {
        "ProperShaders.asi",
        "Borderless.asi",
        "CardHUD.asi"
    };
    for (const char* name : kPinnedModules)
    {
        if (HMODULE hMod = GetModuleHandleA(name))
            PinModuleSafe(hMod);
    }
}

static void BuildGtaRootFilePath(const char* fileName, char* outPath, size_t outSize)
{
    if (!outPath || outSize == 0)
        return;
    strncpy_s(outPath, outSize, fileName ? fileName : "", _TRUNCATE);

    char exePath[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exePath, MAX_PATH))
    {
        if (char* slash = strrchr(exePath, '\\'))
        {
            *(slash + 1) = '\0';
            snprintf(outPath, outSize, "%s%s", exePath, fileName ? fileName : "");
        }
    }
}

static bool IsProperShadersDepthBufferActive()
{
    HMODULE hPS = GetModuleHandleA("ProperShaders.asi");
    if (!hPS)
        return false;

    PinModuleSafe(hPS);

    char iniPath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(hPS, iniPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return true;

    char* slash = strrchr(iniPath, '\\');
    if (!slash)
        return true;
    *(slash + 1) = '\0';
    strncat(iniPath, "settings\\ProperShaders - Base.ini", sizeof(iniPath) - strlen(iniPath) - 1);

    const UINT enabledMod = GetPrivateProfileIntA("Base", "EnabledMod", 1, iniPath);
    const UINT useProxy   = GetPrivateProfileIntA("Base", "UseD3D9Proxy", 1, iniPath);
    const UINT genDepth   = GetPrivateProfileIntA("Base", "GenerateDepthBuffer", 1, iniPath);
    return enabledMod != 0 && useProxy != 0 && genDepth != 0;
}

static void EnforceNoMsaaForProperShaders()
{
    __try
    {
        // FrontEndMenuManager.m_nPrefsAntiAliasing (0x00BA6810) & Disp (0x00BA6814)
        // GTA SA uses 1-based values: 1 = OFF, 2 = 1x, 3 = 2x, 4 = 3x (0 is INVALID!).
        // Always heal 0 / out-of-range values loaded from an old gta_sa.set so deleting
        // Proper Shaders never leaves GTA with m_nPrefsAntiAliasing = 0.
        int32_t& prefsAA = *reinterpret_cast<int32_t*>(0x00BA6810);
        int32_t& dispAA  = *reinterpret_cast<int32_t*>(0x00BA6814);
        if (prefsAA < 1 || prefsAA > 4) prefsAA = 1;
        if (dispAA  < 1 || dispAA  > 4) dispAA  = 1;

        if (!IsProperShadersDepthBufferActive())
            return;

        prefsAA = 1;
        dispAA  = 1;
        // RwD3D9 MaxMultiSamplingLevels (0x008E242C), Selected (0x008E2430), Applied (0x008E2438)
        *reinterpret_cast<uint32_t*>(0x008E242C) = 1;
        *reinterpret_cast<uint32_t*>(0x008E2430) = 1;
        *reinterpret_cast<uint32_t*>(0x008E2438) = 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static void __cdecl Hook_RwD3D9EngineSetRefreshRate(uint32_t hz)
{
    if (hz == 0)
        hz = GetDesktopRefreshRateSafe();

    using Fn = void(__cdecl*)(uint32_t);
    reinterpret_cast<Fn>(g_origSetRefreshRate)(hz);
}

static int __cdecl Hook_RwD3D9ChangeVideoMode(int modeIndex)
{
    __try
    {
        PinCriticalProxyModules();
        uint32_t* pRefresh = reinterpret_cast<uint32_t*>(0x008E243C);
        if (*pRefresh == 0)
            *pRefresh = GetDesktopRefreshRateSafe();
        EnforceNoMsaaForProperShaders();

        RwVideoModeInfoPartial reqInfo = {};
        D3DFORMAT reqFmt = D3DFMT_UNKNOWN;
        if (IsVideoModeUnsafe(modeIndex, &reqInfo, &reqFmt))
        {
            const int safeMode = FindSafe32BitVideoMode(reqInfo.width, reqInfo.height, reqFmt, reqInfo.depth);
            if (safeMode > 0 && safeMode != modeIndex)
            {
                modeIndex = safeMode;
                *reinterpret_cast<int*>(0x00BA6820) = safeMode; // m_nPrefsVideoMode
                *reinterpret_cast<int*>(0x00BA681C) = safeMode; // m_nDisplayVideoMode
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    using Fn = int(__cdecl*)(int);
    int res = reinterpret_cast<Fn>(g_origRwD3D9ChangeVideoMode)(modeIndex);
    Log("[SampFixes] _rwD3D9ChangeVideoMode(%d) -> %d\n", modeIndex, res);
    return res;
}

static void LogAlways(const char* fmt, ...)
{
    if (!g_bEnableLog)
        return;

    char diagPath[MAX_PATH] = {};
    BuildGtaRootFilePath("moduri_d3d9.log", diagPath, sizeof(diagPath));

    char buf[512];
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);

    OutputDebugStringA(buf);
    FILE* f = fopen(diagPath, "a");
    if (f)
    {
        fputs(buf, f);
        fclose(f);
    }
}

static HRESULT __cdecl SafeRwD3D9Reset()
{
    void* retAddr = _ReturnAddress();
    IDirect3DDevice9* dev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
    D3DPRESENT_PARAMETERS* pp = reinterpret_cast<D3DPRESENT_PARAMETERS*>(0x00C9C040);
    if (!dev || !pp)
        return E_FAIL;

    if (IsProperShadersDepthBufferActive() &&
        (pp->MultiSampleType != D3DMULTISAMPLE_NONE || pp->MultiSampleQuality != 0))
    {
        pp->MultiSampleType = D3DMULTISAMPLE_NONE;
        pp->MultiSampleQuality = 0;
        EnforceNoMsaaForProperShaders();
    }

    if (!pp->Windowed && pp->FullScreen_RefreshRateInHz == 0)
    {
        DWORD hz = GetDesktopRefreshRateSafe();
        if (hz != 0xFFFFFFFFu && hz > 1)
            pp->FullScreen_RefreshRateInHz = hz;
    }

    D3DPRESENT_PARAMETERS origPP = *pp;
    if (g_bEnableLog)
    {
        static LONG s_resetTraceCount = 0;
        const LONG trace = InterlockedIncrement(&s_resetTraceCount);
        if (trace <= 12)
        {
            const auto frameLimiter = *reinterpret_cast<const uint8_t*>(0x00BA6794);
            const HRESULT coop = dev->TestCooperativeLevel();
            Log("[SampFixes] Before D3D9 Reset #%ld caller=%p coop=0x%08X limiter=%u override=%d "
                "win=%d %ux%u fmt=%d cnt=%u ms=%d/%lu swp=%d wnd=%p ds=%d/%d flg=0x%lX hz=%u int=0x%08X\n",
                trace, retAddr, static_cast<unsigned>(coop), static_cast<unsigned>(frameLimiter),
                g_bDisableFrameLimiter ? 1 : 0, origPP.Windowed ? 1 : 0,
                origPP.BackBufferWidth, origPP.BackBufferHeight, static_cast<int>(origPP.BackBufferFormat),
                origPP.BackBufferCount, static_cast<int>(origPP.MultiSampleType), origPP.MultiSampleQuality,
                static_cast<int>(origPP.SwapEffect), origPP.hDeviceWindow,
                origPP.EnableAutoDepthStencil ? 1 : 0, static_cast<int>(origPP.AutoDepthStencilFormat),
                origPP.Flags, origPP.FullScreen_RefreshRateInHz, origPP.PresentationInterval);
        }
    }
    // RenderWare recovery only. Startup mode changes must keep their original
    // path. Borderless owns the actual window mode and the menu resources.
    if (reinterpret_cast<uintptr_t>(retAddr)==0x007F9710)
    {
        using Recover = BOOL (WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*, HRESULT*);
        HMODULE borderless = GetModuleHandleA("Borderless.asi");
        auto recover = borderless ? reinterpret_cast<Recover>(
            GetProcAddress(borderless, "Moduri_RecoverWindowedDevice")) : nullptr;
        if (recover)
        {
            HRESULT result = E_FAIL;
            D3DPRESENT_PARAMETERS local = *pp;
            BOOL handled = recover(dev, &local, &result);
            static DWORD lastFailure = 0;
            DWORD now = GetTickCount();
            if (!lastFailure || now-lastFailure>=2000 || (handled && SUCCEEDED(result)))
            {
                LogAlways("[SampFixes] Window recovery handled=%d result=%08X device=%p\n",
                    int(handled), unsigned(result), dev);
                lastFailure = handled && SUCCEEDED(result) ? 0 : now;
            }
            if (handled) return result;
        }
    }
    HRESULT hr = dev->Reset(pp);
    // Let the first startup Reset complete through the entire shader chain.
    // RW's fullscreen toggle at 7F99E5 compares exactly ONE vs IMMEDIATE.
    // DEFAULT leaves timing to Borderless and avoids a second teardown.
    if (SUCCEEDED(hr) && reinterpret_cast<uintptr_t>(retAddr)==0x007F9A16 &&
        origPP.PresentationInterval==D3DPRESENT_INTERVAL_ONE && !origPP.Windowed)
    {
        static bool checkedStartup=false;
        if (!checkedStartup)
        {
            checkedStartup=true;
            using IsImmediate=BOOL (WINAPI*)(HWND);
            HMODULE mod=GetModuleHandleA("Borderless.asi");
            auto immediate=mod ? reinterpret_cast<IsImmediate>(
                GetProcAddress(mod,"Moduri_IsImmediateWindow")) : nullptr;
            if (immediate && immediate(origPP.hDeviceWindow))
            {
                pp->PresentationInterval=D3DPRESENT_INTERVAL_DEFAULT;
                LogAlways("[SampFixes] Startup interval delegated to Borderless after first reset.\n");
            }
        }
    }
    Log("[SampFixes] SafeRwD3D9Reset caller=%p hr=0x%08X win=%d %ux%u fmt=%d swp=%d\n",
        retAddr, static_cast<unsigned>(hr), pp->Windowed ? 1 : 0,
        pp->BackBufferWidth, pp->BackBufferHeight,
        static_cast<int>(pp->BackBufferFormat), static_cast<int>(pp->SwapEffect));
    static LONG s_failCount = 0;
    if (SUCCEEDED(hr))
        s_failCount = 0;
    // After a few failed attempts, stop retrying/logging every frame (it stalls the game
    // and floods moduri_d3d9.log with hundreds of KB per second).
    if (FAILED(hr) && InterlockedIncrement(&s_failCount) > 3)
        return hr;
    if (FAILED(hr) && (!pp->Windowed || GetModuleHandleA("Borderless.asi") == nullptr))
    {
        HRESULT coop = dev->TestCooperativeLevel();
        RECT cr = {};
        if (pp->hDeviceWindow)
            GetClientRect(pp->hDeviceWindow, &cr);
        LogAlways(
            "[SampFixes] Reset FAILED caller=%p hr=0x%08X coop=0x%08X wnd=%p(vis=%d,min=%d,fg=%p,client=%ldx%ld) "
            "win=%d %ux%u fmt=%d cnt=%u ms=%d/%lu swp=%d ds=%d/%d flg=0x%X hz=%u int=0x%X gHz=%u gMSAA=%u\n",
            retAddr, static_cast<unsigned>(hr), static_cast<unsigned>(coop),
            pp->hDeviceWindow,
            pp->hDeviceWindow ? (IsWindowVisible(pp->hDeviceWindow) ? 1 : 0) : -1,
            pp->hDeviceWindow ? (IsIconic(pp->hDeviceWindow) ? 1 : 0) : -1,
            GetForegroundWindow(),
            cr.right - cr.left, cr.bottom - cr.top,
            pp->Windowed ? 1 : 0,
            pp->BackBufferWidth, pp->BackBufferHeight,
            static_cast<int>(pp->BackBufferFormat), pp->BackBufferCount,
            static_cast<int>(pp->MultiSampleType), pp->MultiSampleQuality,
            static_cast<int>(pp->SwapEffect),
            pp->EnableAutoDepthStencil ? 1 : 0, static_cast<int>(pp->AutoDepthStencilFormat),
            pp->Flags, pp->FullScreen_RefreshRateInHz, pp->PresentationInterval,
            *reinterpret_cast<uint32_t*>(0x008E243C),
            *reinterpret_cast<uint32_t*>(0x008E2438));

        if (pp->MultiSampleType != D3DMULTISAMPLE_NONE || pp->MultiSampleQuality != 0 ||
            pp->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE)
        {
            pp->MultiSampleType = D3DMULTISAMPLE_NONE;
            pp->MultiSampleQuality = 0;
            if (pp->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE)
                pp->PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
            hr = dev->Reset(pp);
            LogAlways("[SampFixes] Reset retry1 (noMSAA/defInt) -> hr=0x%08X\n", static_cast<unsigned>(hr));
        }

        if (FAILED(hr))
        {
            dev->SetDepthStencilSurface(nullptr);
            for (DWORD rt = 1; rt < 4; ++rt)
                dev->SetRenderTarget(rt, nullptr);
            for (DWORD st = 0; st < 8; ++st)
                dev->SetTexture(st, nullptr);
            for (DWORD s = 0; s < 4; ++s)
                dev->SetStreamSource(s, nullptr, 0, 0);
            dev->SetIndices(nullptr);
            dev->SetVertexShader(nullptr);
            dev->SetPixelShader(nullptr);

            hr = dev->Reset(pp);
            LogAlways("[SampFixes] Reset retry2 (unbind targets/DSS) -> hr=0x%08X\n", static_cast<unsigned>(hr));
        }

        if (FAILED(hr))
        {
            pp->BackBufferFormat = D3DFMT_X8R8G8B8;
            pp->SwapEffect = D3DSWAPEFFECT_DISCARD;
            pp->MultiSampleType = D3DMULTISAMPLE_NONE;
            pp->MultiSampleQuality = 0;
            pp->PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
            hr = dev->Reset(pp);
            LogAlways("[SampFixes] Reset retry3 (X8R8G8B8/DISCARD) -> hr=0x%08X\n", static_cast<unsigned>(hr));
        }

        if (FAILED(hr))
            *pp = origPP;
    }

    return hr;
}

static bool PatchBytesChecked(uintptr_t addr, const uint8_t* expected, const uint8_t* replacement, size_t len);

static void InstallD3D9VideoAndResetFixes()
{
    if (InterlockedCompareExchange(&g_lD3D9VideoResetFixesState, 1, 0) != 0)
        return;

    PinCriticalProxyModules();
    EnforceNoMsaaForProperShaders();

    if (InstallJumpHook(reinterpret_cast<void*>(0x007F8580), &Hook_RwD3D9EngineSetRefreshRate, &g_origSetRefreshRate, 7))
        Log("[SampFixes] Hooked RwD3D9EngineSetRefreshRate at 0x007F8580.\n");

    if (InstallJumpHook(reinterpret_cast<void*>(0x007F8640), &Hook_RwD3D9ChangeVideoMode, &g_origRwD3D9ChangeVideoMode, 8))
        Log("[SampFixes] Hooked _rwD3D9ChangeVideoMode at 0x007F8640.\n");

    auto patchReset16 = [](uintptr_t site, bool useEcxVtable) -> bool
    {
        const uint8_t expected[16] = {
            0xA1, 0x28, 0x7C, 0xC9, 0x00,
            0x68, 0x40, 0xC0, 0xC9, 0x00,
            0x50,
            0x8B, static_cast<uint8_t>(useEcxVtable ? 0x08 : 0x10),
            0xFF, static_cast<uint8_t>(useEcxVtable ? 0x51 : 0x52), 0x40
        };
        uint8_t repl[16] = {
            0xE8, 0,0,0,0,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
        };
        int32_t disp = static_cast<int32_t>(
            reinterpret_cast<uint8_t*>(&SafeRwD3D9Reset) - (reinterpret_cast<uint8_t*>(site) + 5));
        *reinterpret_cast<int32_t*>(repl + 1) = disp;
        return PatchBytesChecked(site, expected, repl, 16);
    };

    auto patchReset11 = [](uintptr_t site, bool useEcxVtable) -> bool
    {
        const uint8_t expected[11] = {
            0x8B, static_cast<uint8_t>(useEcxVtable ? 0x08 : 0x10),
            0x68, 0x40, 0xC0, 0xC9, 0x00,
            0x50,
            0xFF, static_cast<uint8_t>(useEcxVtable ? 0x51 : 0x52), 0x40
        };
        uint8_t repl[11] = {
            0xE8, 0,0,0,0,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90
        };
        int32_t disp = static_cast<int32_t>(
            reinterpret_cast<uint8_t*>(&SafeRwD3D9Reset) - (reinterpret_cast<uint8_t*>(site) + 5));
        *reinterpret_cast<int32_t*>(repl + 1) = disp;
        return PatchBytesChecked(site, expected, repl, 11);
    };

    int resetPatched = 0;
    const uintptr_t reset16Edx[] = {
        0x007F798B, 0x007F8182, 0x007F81FA, 0x007F8322, 0x007F839A,
        0x007F970B, 0x007F9783, 0x007F9A11, 0x007F9B3E
    };
    for (uintptr_t s : reset16Edx)
        if (patchReset16(s, false)) ++resetPatched;
    if (patchReset16(0x007F9243, true)) ++resetPatched;
    if (patchReset11(0x007F86C2, true)) ++resetPatched;
    if (patchReset11(0x007F87C4, false)) ++resetPatched;
    if (patchReset11(0x007F8B79, true)) ++resetPatched;
    if (patchReset11(0x007F8C86, false)) ++resetPatched;

    Log("[SampFixes] Installed D3D9 SafeRwD3D9Reset guards (%d/14 sites).\n", resetPatched);
}

struct RwD3D9ModeRaw
{
    uint32_t  width;
    uint32_t  height;
    uint32_t  refreshRate;
    D3DFORMAT format;
    uint32_t  flags;
};

static D3DFORMAT GetRwRawVideoModeFormat(int modeIdx)
{
    __try
    {
        const int numModes = *reinterpret_cast<const int*>(0x00C97C40);
        const RwD3D9ModeRaw* modes = *reinterpret_cast<const RwD3D9ModeRaw* const*>(0x00C97C48);
        if (modes && modeIdx >= 0 && modeIdx < numModes)
            return modes[modeIdx].format;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return D3DFMT_UNKNOWN;
}

static bool IsVideoModeUnsafe(int modeIdx, RwVideoModeInfoPartial* outInfo, D3DFORMAT* outRawFmt)
{
    typedef int(__cdecl* GetNumModesFn)();
    typedef RwVideoModeInfoPartial* (__cdecl* GetModeInfoFn)(RwVideoModeInfoPartial*, int);
    GetNumModesFn pGetNum  = reinterpret_cast<GetNumModesFn>(0x007F2CC0);
    GetModeInfoFn pGetInfo = reinterpret_cast<GetModeInfoFn>(0x007F2CF0);

    const int numModes = pGetNum();
    if (modeIdx <= 0 || modeIdx >= numModes)
        return true;

    RwVideoModeInfoPartial info = {};
    if (!pGetInfo(&info, modeIdx))
        return true;

    const D3DFORMAT rawFmt = GetRwRawVideoModeFormat(modeIdx);
    if (outInfo)   *outInfo   = info;
    if (outRawFmt) *outRawFmt = rawFmt;

    // Avoid 16-bit modes and 10-bit A2R10G10B10 (fmt 35), which breaks
    // fullscreen D3D9 Reset / ProperShaders HDR targets on Windows 10/11.
    return info.depth < 32 || (info.flags & 1u) == 0 || rawFmt == D3DFMT_A2R10G10B10;
}

static int FindSafe32BitVideoMode(int wantedW, int wantedH, D3DFORMAT oldFmt, int oldDepth)
{
    typedef int(__cdecl* GetNumModesFn)();
    typedef RwVideoModeInfoPartial* (__cdecl* GetModeInfoFn)(RwVideoModeInfoPartial*, int);
    GetNumModesFn pGetNum  = reinterpret_cast<GetNumModesFn>(0x007F2CC0);
    GetModeInfoFn pGetInfo = reinterpret_cast<GetModeInfoFn>(0x007F2CF0);

    const int numModes = pGetNum();
    if (numModes <= 1)
        return -1;

    DEVMODEW dm = {};
    dm.dmSize = sizeof(dm);
    int deskW = 0, deskH = 0;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0)
    {
        deskW = static_cast<int>(dm.dmPelsWidth);
        deskH = static_cast<int>(dm.dmPelsHeight);
    }
    else
    {
        deskW = GetSystemMetrics(SM_CXSCREEN);
        deskH = GetSystemMetrics(SM_CYSCREEN);
    }

    int matchSameWH = -1;
    int matchDesk   = -1;
    int bestLargest = -1;
    long long bestArea = -1;

    for (int i = 1; i < numModes; ++i)
    {
        RwVideoModeInfoPartial info = {};
        if (!pGetInfo(&info, i))
            continue;
        if (info.depth != 32 || (info.flags & 1u) == 0)
            continue;
        if (GetRwRawVideoModeFormat(i) == D3DFMT_A2R10G10B10)
            continue;

        if (wantedW > 0 && wantedH > 0 && info.width == wantedW && info.height == wantedH)
            matchSameWH = i;
        if (info.width == deskW && info.height == deskH)
            matchDesk = i;

        const long long area = static_cast<long long>(info.width) * static_cast<long long>(info.height);
        if (area > bestArea)
        {
            bestArea = area;
            bestLargest = i;
        }
    }

    return (matchSameWH > 0) ? matchSameWH : ((matchDesk > 0) ? matchDesk : bestLargest);
}

static void EnsureNvidiaThreadedOptDisabled()
{
    static volatile LONG s_attempted = 0;
    if (InterlockedCompareExchange(&s_attempted, 1, 0) != 0)
        return;
    if (!g_bDisableNvidiaThreadedOpt)
        return;

    struct NvDrsAppV1 {
        uint32_t version;
        uint32_t isPredefined;
        wchar_t  appName[2048];
        wchar_t  userFriendlyName[2048];
        wchar_t  launcher[2048];
    };
    struct NvDrsBin {
        uint32_t valueLength;
        uint8_t  valueData[4096];
    };
    struct NvDrsSetV1 {
        uint32_t version;
        wchar_t  settingName[2048];
        uint32_t settingId;
        uint32_t settingType;
        uint32_t settingLocation;
        uint32_t isCurrentPredefined;
        uint32_t isPredefinedValid;
        union { NvDrsBin binPredef; uint32_t u32PredefinedValue; wchar_t wszPredef[2048]; };
        union { NvDrsBin binCur;    uint32_t u32CurrentValue;    wchar_t wszCur[2048]; };
    };

    HMODULE hNv = LoadLibraryA("nvapi.dll");
    if (!hNv)
        return;

    __try
    {
        using QiFn           = void*(__cdecl*)(uint32_t);
        using InitFn         = int(__cdecl*)();
        using CreateSessFn   = int(__cdecl*)(void**);
        using DestroySessFn  = int(__cdecl*)(void*);
        using LoadSetFn      = int(__cdecl*)(void*);
        using SaveSetFn      = int(__cdecl*)(void*);
        using FindAppFn      = int(__cdecl*)(void*, const wchar_t*, void**, NvDrsAppV1*);
        using GetSetFn       = int(__cdecl*)(void*, void*, uint32_t, NvDrsSetV1*);
        using SetSetFn       = int(__cdecl*)(void*, void*, NvDrsSetV1*);

        auto qi = reinterpret_cast<QiFn>(GetProcAddress(hNv, "nvapi_QueryInterface"));
        if (!qi) { FreeLibrary(hNv); return; }

        auto fnInit        = reinterpret_cast<InitFn>(qi(0x0150E828u));
        auto fnCreateSess  = reinterpret_cast<CreateSessFn>(qi(0x0694D52Eu));
        auto fnDestroySess = reinterpret_cast<DestroySessFn>(qi(0xDAD9CFF8u));
        auto fnLoad        = reinterpret_cast<LoadSetFn>(qi(0x375DBD6Bu));
        auto fnSave        = reinterpret_cast<SaveSetFn>(qi(0xFCBC7E14u));
        auto fnFindApp     = reinterpret_cast<FindAppFn>(qi(0xEEE566B2u));
        auto fnGetSet      = reinterpret_cast<GetSetFn>(qi(0x73BF8338u));
        auto fnSetSet      = reinterpret_cast<SetSetFn>(qi(0x577DD202u));

        if (!fnInit || !fnCreateSess || !fnDestroySess || !fnLoad || !fnSave || !fnFindApp || !fnGetSet || !fnSetSet)
        {
            FreeLibrary(hNv);
            return;
        }

        if (fnInit() == 0)
        {
            void* sess = nullptr;
            if (fnCreateSess(&sess) == 0 && sess)
            {
                if (fnLoad(sess) == 0)
                {
                    HANDLE heap = GetProcessHeap();
                    auto* pApp = static_cast<NvDrsAppV1*>(HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(NvDrsAppV1)));
                    auto* pSet = static_cast<NvDrsSetV1*>(HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(NvDrsSetV1)));
                    if (pApp && pSet)
                    {
                        pApp->version = (1u << 16) | static_cast<uint32_t>(sizeof(NvDrsAppV1));
                        void* prof = nullptr;
                        if (fnFindApp(sess, L"gta_sa.exe", &prof, pApp) == 0 && prof)
                        {
                            constexpr uint32_t kOglThreadControlId = 0x20C1221Eu; // NVIDIA Threaded optimization
                            constexpr uint32_t kThreadControlOff   = 2u;          // OGL_THREAD_CONTROL_DISABLE

                            pSet->version = (1u << 16) | static_cast<uint32_t>(sizeof(NvDrsSetV1));
                            const int gs = fnGetSet(sess, prof, kOglThreadControlId, pSet);
                            if (gs != 0 || pSet->settingLocation != 0 || pSet->u32CurrentValue != kThreadControlOff)
                            {
                                memset(pSet, 0, sizeof(NvDrsSetV1));
                                pSet->version         = (1u << 16) | static_cast<uint32_t>(sizeof(NvDrsSetV1));
                                pSet->settingId       = kOglThreadControlId;
                                pSet->settingType     = 0; // NVDRS_DWORD_TYPE
                                pSet->u32CurrentValue = kThreadControlOff;
                                if (fnSetSet(sess, prof, pSet) == 0 && fnSave(sess) == 0)
                                    Log("[SampFixes] Set NVIDIA Threaded optimization = Off on gta_sa.exe profile.\n");
                            }
                        }
                    }
                    if (pApp) HeapFree(heap, 0, pApp);
                    if (pSet) HeapFree(heap, 0, pSet);
                }
                fnDestroySess(sess);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    FreeLibrary(hNv);
}

static char** __cdecl Hook_psSelectDevice_GetVideoModeList()
{
    EnsureNvidiaThreadedOptDisabled();
    InstallD3D9VideoAndResetFixes();
    EnforceNoMsaaForProperShaders();

    typedef char** (__cdecl* GetListFn)();
    typedef int(__cdecl* GetNumModesFn)();
    typedef RwVideoModeInfoPartial* (__cdecl* GetModeInfoFn)(RwVideoModeInfoPartial*, int);

    GetListFn origGetList = reinterpret_cast<GetListFn>(
        g_origGetVideoModeList ? g_origGetVideoModeList : reinterpret_cast<void*>(0x00745AF0));
    char** list = origGetList();

    // Clear m_bPrefsFrameLimiter BEFORE CreateDevice so GTA SA creates the D3D9 device
    // with D3DPRESENT_INTERVAL_IMMEDIATE (0x80000000) instead of triggering a mid-game
    // IDirect3DDevice9::Reset() inside RwD3D9RasterShowRaster (0x007F99B0 -> 0x007F9A3C crash).
    if (g_bDisableFrameLimiter)
        *reinterpret_cast<uint8_t*>(0x00BA6794) = 0;

    if (!g_bFixVideoMode || !list)
        return list;

    __try
    {
        GetNumModesFn pGetNum  = reinterpret_cast<GetNumModesFn>(0x007F2CC0);
        GetModeInfoFn pGetInfo = reinterpret_cast<GetModeInfoFn>(0x007F2CF0);
        const int numModes = pGetNum();
        if (numModes <= 1)
            return list;

        int& prefsMode   = *reinterpret_cast<int*>(0x00BA6820);
        int& currentMode = *reinterpret_cast<int*>(0x00BA681C);
        int& rwCurMode   = *reinterpret_cast<int*>(0x008D6220);

        RwVideoModeInfoPartial curInfo = {};
        D3DFORMAT oldFormat = D3DFMT_UNKNOWN;
        bool needsFix = (prefsMode <= 0 || prefsMode >= numModes || list[prefsMode] == nullptr ||
                         IsVideoModeUnsafe(prefsMode, &curInfo, &oldFormat));

        if (needsFix)
        {
            const int chosen = FindSafe32BitVideoMode(curInfo.width, curInfo.height, oldFormat, curInfo.depth);
            if (chosen > 0 && list[chosen] != nullptr)
            {
                RwVideoModeInfoPartial chosenInfo = {};
                int bestW = 0, bestH = 0;
                if (pGetInfo(&chosenInfo, chosen))
                {
                    bestW = chosenInfo.width;
                    bestH = chosenInfo.height;
                }

                prefsMode   = chosen;
                currentMode = chosen;
                rwCurMode   = chosen;

                g_bVideoModeFixed = true;
                g_nFixedResW      = bestW;
                g_nFixedResH      = bestH;
                g_nOldResDepth    = curInfo.depth;
                Log("[SampFixes] Auto-fixed video mode -> idx=%d (%dx%dx32, oldDepth=%d)\n",
                    chosen, bestW, bestH, curInfo.depth);

                // If we already applied the same fix last session, suppress the
                // chat notification — the user saw it once, no need to spam.
                const int lastW = static_cast<int>(GetPrivateProfileIntA("VisualFix", "LastFixedVideoW", 0, g_iniPath));
                const int lastH = static_cast<int>(GetPrivateProfileIntA("VisualFix", "LastFixedVideoH", 0, g_iniPath));
                if (lastW == bestW && lastH == bestH)
                {
                    g_bVideoModeNotified = true; // already told user last time
                    Log("[SampFixes] Same fix as last session (%dx%d) — suppressing chat message.\n", bestW, bestH);
                }
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    return list;
}

static bool AddSampChatMessage(const char* message, DWORD color)
{
    if (!message || !message[0])
        return false;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return false;

    __try
    {
        const uint8_t* base = reinterpret_cast<const uint8_t*>(hSamp);
        const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        uintptr_t chatPtrOff = 0, addMsgOff = 0;
        switch (nt->OptionalHeader.AddressOfEntryPoint)
        {
        case 0x31DF13: chatPtrOff = 0x21A0E4; addMsgOff = 0x645A0; break; // R1
        case 0x3195DD: chatPtrOff = 0x21A0EC; addMsgOff = 0x64670; break; // R2
        case 0xCC490:
        case 0xCC4D0:  chatPtrOff = 0x26E8C8; addMsgOff = 0x679F0; break; // R3 / R3-1
        case 0xCBCB0:
        case 0xCBCD0:  chatPtrOff = 0x26EA08; addMsgOff = 0x68130; break; // R4 / R4-2
        case 0xCBC90:  chatPtrOff = 0x26EB80; addMsgOff = 0x68170; break; // R5
        case 0xFDB60:  chatPtrOff = 0x2ACA10; addMsgOff = 0x67B50; break; // 0.3.DL-R1
        default: return false;
        }

        void** ppChat = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + chatPtrOff);
        if (!ppChat || !*ppChat)
            return false;

        typedef void(__thiscall* tAddMessage)(void*, DWORD, const char*);
        reinterpret_cast<tAddMessage>(reinterpret_cast<uintptr_t>(hSamp) + addMsgOff)(*ppChat, color, message);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static void __fastcall Hook_CObject_Render(void* self, void* /*edx*/)
{
    static bool s_bFrameLimiterCleared = false;
    if (g_bDisableFrameLimiter && !s_bFrameLimiterCleared)
    {
        s_bFrameLimiterCleared = true;
        // FrontEndMenuManager.m_bPrefsFrameLimiter (0x00BA6794): turn OFF once after gta_sa.set loads.
        // Also sync PresentParameters.PresentationInterval (0x00C9C074) from D3DPRESENT_INTERVAL_ONE (1)
        // to D3DPRESENT_INTERVAL_IMMEDIATE (0x80000000) so RwD3D9RasterShowRaster (0x007F99B0) NEVER
        // triggers a surprise mid-game IDirect3DDevice9::Reset() (which crashes at 0x007F9A3C under
        // ProperShaders / Borderless if gta_sa.set originally had Frame Limiter ON).
        *reinterpret_cast<uint8_t*>(0x00BA6794) = 0;
        uint32_t* pPresentInterval = reinterpret_cast<uint32_t*>(0x00C9C074);
        const uint32_t prevInterval = *pPresentInterval;
        if (prevInterval == 1u)
            *pPresentInterval = 0x80000000u;
        Log("[SampFixes] FrameLimiter disabled cleanly (prevInterval=0x%08X -> 0x%08X)\n",
            prevInterval, *pPresentInterval);
    }

    if (g_bVideoModeFixed && !g_bVideoModeNotified)
    {
        const DWORD now = GetTickCount();
        if (g_dwVideoFixNotifyTick == 0)
            g_dwVideoFixNotifyTick = now;
        else if (now - g_dwVideoFixNotifyTick >= 1500)
        {
            char msg[160];
            if (g_nOldResDepth == 16)
                snprintf(msg, sizeof(msg), "[SampFixes] Resolution auto-fixed to %dx%dx32 (16-bit is unsupported on Windows 10/11).", g_nFixedResW, g_nFixedResH);
            else
                snprintf(msg, sizeof(msg), "[SampFixes] Resolution auto-set to monitor native %dx%dx32.", g_nFixedResW, g_nFixedResH);
            if (AddSampChatMessage(msg, 0xFFA78BFA))
            {
                g_bVideoModeNotified = true;
                // Remember the fix in SampFixes.ini so we suppress the message
                // on subsequent launches (gta_sa.set is owned by SA-MP and can't
                // be patched reliably from here).
                char buf[32];
                snprintf(buf, sizeof(buf), "%d", g_nFixedResW);
                WritePrivateProfileStringA("VisualFix", "LastFixedVideoW", buf, g_iniPath);
                snprintf(buf, sizeof(buf), "%d", g_nFixedResH);
                WritePrivateProfileStringA("VisualFix", "LastFixedVideoH", buf, g_iniPath);
                Log("[SampFixes] Persisted video fix to SampFixes.ini (%dx%d)\n",
                    g_nFixedResW, g_nFixedResH);
            }
            else
                g_dwVideoFixNotifyTick = now; // retry once chat initializes
        }
    }

    typedef void(__thiscall* CObjectRenderFn)(void*);
    CObjectRenderFn origFn = reinterpret_cast<CObjectRenderFn>(g_origCObjectRender);

    SavedRasterSlot saved[16] = {};
    int             savedCount = 0;

    bool isSampObj = false;
    __try {
        isSampObj = (g_pbIsRenderingSampObject != nullptr &&
                     g_ppCurrentRenderingSampObject != nullptr &&
                     *g_pbIsRenderingSampObject != 0 &&
                     *g_ppCurrentRenderingSampObject != nullptr);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        isSampObj = false;
    }

    if (isSampObj)
    {
        ++g_sampObjRenderDepth;
        if (g_sampObjRenderDepth == 1)
            g_activeTextCount = 0;

        if (g_bFixMaterialText)
        {
            __try {
                uint8_t* sampObj = *g_ppCurrentRenderingSampObject;
                if (IsLikelyUserPtr(sampObj))
                {
                    RwTexturePartial** matTexArr = reinterpret_cast<RwTexturePartial**>(sampObj + g_offMatTex);
                    IDirect3DTexture9** dummyArr = reinterpret_cast<IDirect3DTexture9**>(sampObj + g_offDummyD3D);
                    IDirect3DTexture9** realArr  = reinterpret_cast<IDirect3DTexture9**>(sampObj + g_offRealD3D);

                    for (int slot = 0; slot < 16; ++slot)
                    {
                        RwTexturePartial* rwTex = matTexArr[slot];
                        IDirect3DTexture9* dummyD3D = dummyArr[slot];
                        IDirect3DTexture9* realD3D  = realArr[slot];

                        if (!rwTex || !dummyD3D || !realD3D)
                            continue;
                        if (!IsLikelyUserPtr(rwTex))
                            continue;

                        RwRasterPartial* raster = rwTex->raster;
                        if (!raster || !IsLikelyUserPtr(raster))
                            continue;
                        if (raster->pD3DTex != dummyD3D)
                            continue;

                        D3DSURFACE_DESC desc = {};
                        if (FAILED(realD3D->GetLevelDesc(0, &desc)))
                            continue;

                        SavedRasterSlot& s = saved[savedCount++];
                        s.raster     = raster;
                        s.origD3D    = raster->pD3DTex;
                        s.origWidth  = raster->width;
                        s.origHeight = raster->height;
                        s.origFormat = raster->cFormat;

                        bool isAlpha = (desc.Format == D3DFMT_A8R8G8B8 || desc.Format == D3DFMT_A4R4G4B4);
                        raster->pD3DTex = realD3D;
                        raster->width   = static_cast<int32_t>(desc.Width);
                        raster->height  = static_cast<int32_t>(desc.Height);
                        raster->cFormat = static_cast<uint8_t>(
                            (s.origFormat & 0xF0u) | (isAlpha ? RW_RASTERFORMAT_8888 : RW_RASTERFORMAT_888));

                        if (g_activeTextCount < 16)
                        {
                            g_activeTextSlots[g_activeTextCount].rwTex = rwTex;
                            g_activeTextSlots[g_activeTextCount].isTransparent = isAlpha;
                            ++g_activeTextCount;
                        }

                        static int s_loggedSwaps = 0;
                        if (s_loggedSwaps < 5)
                        {
                            ++s_loggedSwaps;
                            Log("[SampFixes] Swapped slot %d: dummy=%p -> real=%p (%ux%u, fmt=0x%X, alpha=%d)\n",
                                slot, dummyD3D, realD3D, desc.Width, desc.Height, desc.Format, isAlpha ? 1 : 0);
                        }
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }

    origFn(self);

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

    if (isSampObj)
    {
        if (g_sampObjRenderDepth > 0)
            --g_sampObjRenderDepth;
        if (g_sampObjRenderDepth == 0)
        {
            g_activeTextCount = 0;
            g_bCurMeshUseCutoutAlphaRef = false;
        }
    }
}

// ----------------------------------------------------------------------------
// Proper Shaders Compatibility Wrappers
// ----------------------------------------------------------------------------
static int __cdecl Hook_RwRenderStateSet(int state, uint32_t value)
{
    if (g_bCurMeshUseCutoutAlphaRef &&
        state == RW_RENDERSTATE_ALPHATESTFUNCTIONREF &&
        value == 200u)
    {
        value = static_cast<uint32_t>(g_nCutoutAlphaRef);
    }
    return g_origRwRenderStateSet(state, value);
}

static uint8_t __stdcall PS_AlphaCheck_Handler(
    RpMaterialPartial* mat,
    uint32_t a0,
    uint32_t a1,
    RwTexturePartial* a2,
    uint8_t* pOut4,
    uint8_t* pOut5,
    uint8_t* pOut6)
{
    g_bCurMeshUseCutoutAlphaRef = false;

    if (g_bHideBlankTex && mat && IsLikelyUserPtr(mat))
    {
        __try {
            RwTexturePartial* tex = mat->texture;
            if (tex && IsBlankTexture(tex))
            {
                static int s_loggedBlanks = 0;
                if (s_loggedBlanks < 5)
                {
                    ++s_loggedBlanks;
                    Log("[SampFixes] Blocked blanktex on material %p (pass=%d)\n",
                        mat, g_pPSRenderPass ? *g_pPSRenderPass : -1);
                }
                if (pOut4) *pOut4 = 0;
                if (pOut5) *pOut5 = 0;
                if (pOut6) *pOut6 = 0;
                return 0;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    uint8_t retVal = 0;
    void* orig = g_origPSAlphaCheck;
    __asm {
        push pOut6
        push pOut5
        push pOut4
        push a2
        push a1
        push a0
        mov edx, mat
        call orig
        add esp, 18h
        mov retVal, al
    }

    if (retVal != 0 &&
        g_bCutoutTransparent &&
        g_sampObjRenderDepth > 0 &&
        g_pPSRenderPass != nullptr &&
        (g_pbPSDeferredEnabled == nullptr || *g_pbPSDeferredEnabled != 0) &&
        mat && IsLikelyUserPtr(mat) &&
        mat->colorA == 0xFF)
    {
        __try {
            RwTexturePartial* tex = mat->texture;
            if (tex && IsActiveTransparentMaterialText(tex))
            {
                int32_t pass = *g_pPSRenderPass;
                if (pass == 0)
                {
                    static int s_loggedSkip0 = 0;
                    if (s_loggedSkip0 < 5)
                    {
                        ++s_loggedSkip0;
                        Log("[SampFixes] Skipped Forward pass 0 for transparent MaterialText %p\n", tex);
                    }
                    return 0;
                }
                if (pass == 1)
                {
                    static int s_loggedPass1 = 0;
                    if (s_loggedPass1 < 5)
                    {
                        ++s_loggedPass1;
                        Log("[SampFixes] Enabled cutout alpha ref (%d) for MaterialText %p in G-buffer pass 1\n",
                            g_nCutoutAlphaRef, tex);
                    }
                    g_bCurMeshUseCutoutAlphaRef = true;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    return retVal;
}

__declspec(naked) static void Hook_PS_AlphaCheck_Stub()
{
    __asm {
        push dword ptr [esp + 18h]
        push dword ptr [esp + 18h]
        push dword ptr [esp + 18h]
        push dword ptr [esp + 18h]
        push dword ptr [esp + 18h]
        push dword ptr [esp + 18h]
        push edx
        call PS_AlphaCheck_Handler
        ret
    }
}

static void __stdcall PS_DrawPrim_Handler(
    uint32_t ecxArg,
    void* edxArg,
    void* arg0,
    void* arg1,
    void* arg2)
{
    bool swappedRenderState = false;
    RwRenderStateSetFn* fpSlot = nullptr;
    DWORD oldProt = 0;

    if (g_bCurMeshUseCutoutAlphaRef)
    {
        uint8_t* pGlobals = *reinterpret_cast<uint8_t**>(0x00C97B24);
        if (pGlobals && IsLikelyUserPtr(pGlobals))
        {
            fpSlot = reinterpret_cast<RwRenderStateSetFn*>(pGlobals + 0x20);
            if (VirtualProtect(fpSlot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt))
            {
                g_origRwRenderStateSet = *fpSlot;
                if (g_origRwRenderStateSet)
                {
                    *fpSlot = &Hook_RwRenderStateSet;
                    swappedRenderState = true;
                }
                else
                {
                    VirtualProtect(fpSlot, sizeof(void*), oldProt, &oldProt);
                }
            }
        }
    }

    void* orig = g_origPSDrawPrim;
    __asm {
        push arg2
        push arg1
        push arg0
        mov edx, edxArg
        mov ecx, ecxArg
        call orig
        add esp, 0Ch
    }

    if (swappedRenderState && fpSlot && g_origRwRenderStateSet)
    {
        *fpSlot = g_origRwRenderStateSet;
        VirtualProtect(fpSlot, sizeof(void*), oldProt, &oldProt);
    }

    g_bCurMeshUseCutoutAlphaRef = false;
}

__declspec(naked) static void Hook_PS_DrawPrim_Stub()
{
    __asm {
        push dword ptr [esp + 0Ch]
        push dword ptr [esp + 0Ch]
        push dword ptr [esp + 0Ch]
        push edx
        push ecx
        call PS_DrawPrim_Handler
        ret
    }
}

static bool InstallProperShadersHooks(HMODULE hPS)
{
    const uint8_t* textStart = nullptr;
    size_t textSize = 0;
    if (!GetModuleTextSection(hPS, textStart, textSize))
        return false;

    static const uint8_t kAlphaCheckPat11[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x53, 0x56,
        0xC7, 0x45, 0xF8, 0x00, 0x00, 0x00, 0x00
    };
    static const uint8_t kAlphaCheckPat12[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24, 0x53, 0x56,
        0x89, 0x55, 0xF4, 0x8D, 0x4D, 0xF0, 0xC7, 0x45,
        0xF0, 0x00, 0x00, 0x00, 0x00
    };
    bool isAlpha12 = false;
    const uint8_t* pAlphaCheck = FindPattern(textStart, textSize, kAlphaCheckPat11, "xxxxxxxxxxxxxxx");
    if (!pAlphaCheck)
    {
        pAlphaCheck = FindPattern(textStart, textSize, kAlphaCheckPat12, "xxxxxxxxxxxxxxxxxxxxx");
        isAlpha12 = (pAlphaCheck != nullptr);
    }

    bool okAlpha = false;
    bool okDraw = false;
    const uint8_t* pDrawPrim = nullptr;
    if (pAlphaCheck)
    {
        if (!isAlpha12)
        {
            static const uint8_t kPassTailPat[] = {
                0x8B, 0x15, 0,0,0,0, 0x83, 0xFA, 0x01, 0x75, 0x0A, 0x8A, 0x45, 0x0B
            };
            const uint8_t* tailHit = FindPattern(pAlphaCheck, 0x300, kPassTailPat, "xx????xxxxxxxx");
            if (tailHit)
            {
                g_pPSRenderPass = *reinterpret_cast<int32_t* const*>(tailHit + 2);
                if (tailHit - 13 >= pAlphaCheck &&
                    tailHit[-13] == 0x80 && tailHit[-12] == 0x3D &&
                    tailHit[-7] == 0x00 && tailHit[-6] == 0x0F && tailHit[-5] == 0x84)
                {
                    g_pbPSDeferredEnabled = *reinterpret_cast<const uint8_t* const*>(tailHit - 11);
                }
            }
        }
        else
        {
            static const uint8_t kPassTailPat12[] = {
                0x80, 0x3D, 0,0,0,0, 0x00, 0x74, 0, 0x83, 0x3D, 0,0,0,0, 0x01
            };
            const uint8_t* tailHit12 = FindPattern(pAlphaCheck, 0x400, kPassTailPat12, "xx????xx?xx????x");
            if (tailHit12)
            {
                g_pbPSDeferredEnabled = *reinterpret_cast<const uint8_t* const*>(tailHit12 + 2);
                g_pPSRenderPass = *reinterpret_cast<int32_t* const*>(tailHit12 + 11);
            }
        }

        static const uint8_t kDrawPrimPat[] = {
            0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x8D, 0x45,
            0xF0, 0x53, 0x56, 0x57, 0x50, 0x6A, 0x1B
        };
        pDrawPrim = FindPattern(textStart, textSize, kDrawPrimPat, "xxxxxxxxxxxxxxx");

        okAlpha = InstallJumpHook(
            const_cast<uint8_t*>(pAlphaCheck),
            &Hook_PS_AlphaCheck_Stub,
            &g_origPSAlphaCheck,
            6);

        if (pDrawPrim)
        {
            okDraw = InstallJumpHook(
                const_cast<uint8_t*>(pDrawPrim),
                &Hook_PS_DrawPrim_Stub,
                &g_origPSDrawPrim,
                6);
        }
    }
    else
    {
        Log("[SampFixes] ProperShaders.asi found, alpha_check pattern did not match; continuing with remaining hooks.\n");
    }

    // 3. Locate and enforce SA-MP mode inside Proper Shaders (fixes reversed depth buffer and preview models)
    static const uint8_t kSampDetectPat[] = {
        0x85, 0xC0, 0x0F, 0x95, 0x05
    };
    const uint8_t* pSampDet = FindPattern(textStart, textSize, kSampDetectPat, "xxxxx");
    if (pSampDet)
    {
        uint8_t* pIsSamp = *reinterpret_cast<uint8_t* const*>(pSampDet + 5);
        if (pIsSamp && IsLikelyUserPtr(pIsSamp))
        {
            g_pbPSSampDetected = pIsSamp;
            DWORD oldProt = 0;
            if (VirtualProtect(pIsSamp, 1, PAGE_EXECUTE_READWRITE, &oldProt))
            {
                *pIsSamp = 1; // Mark SA-MP as detected!
                VirtualProtect(pIsSamp, 1, oldProt, &oldProt);
                Log("[SampFixes] Enforced g_bIsSamp = 1 at 0x%p in ProperShaders.asi\n", pIsSamp);
            }
        }
    }

    const uint8_t* revStr = FindBytesInModule(hPS, reinterpret_cast<const uint8_t*>("SAMP: reversedDepthBuffer"), 25);
    if (revStr)
    {
        uint32_t strVA = reinterpret_cast<uint32_t>(revStr);
        uint8_t pushPat[5] = { 0x68, 0,0,0,0 };
        *reinterpret_cast<uint32_t*>(pushPat + 1) = strVA;
        const uint8_t* refHit = FindPattern(textStart, textSize, pushPat, "xxxxx");
        if (refHit && refHit[5] == 0xC6 && refHit[6] == 0x05)
        {
            uint8_t* pRevDepth = *reinterpret_cast<uint8_t* const*>(refHit + 7);
            if (pRevDepth && IsLikelyUserPtr(pRevDepth))
            {
                g_pbPSReversedDepth = pRevDepth;
                DWORD oldProt = 0;
                if (VirtualProtect(pRevDepth, 1, PAGE_EXECUTE_READWRITE, &oldProt))
                {
                    *pRevDepth = 0; // Force reversed depth buffer OFF in SA-MP!
                    VirtualProtect(pRevDepth, 1, oldProt, &oldProt);
                    Log("[SampFixes] Enforced g_bReversedDepthBuffer = 0 at 0x%p in ProperShaders.asi\n", pRevDepth);
                }

                // Extract pipeline configuration pointers from Proper Shaders config struct:
                // +0: ReversedDepthBuffer, +7: Map pipeline, +11: Vehicles pipeline, +15: Skins pipeline
                g_pPSMapPipeline      = reinterpret_cast<int32_t*>(pRevDepth + 7);
                g_pPSVehiclesPipeline = reinterpret_cast<int32_t*>(pRevDepth + 11);
                g_pPSSkinsPipeline    = reinterpret_cast<int32_t*>(pRevDepth + 15);
                Log("[SampFixes] ProperShaders pipelines: Map=0x%p (val=%d), Veh=0x%p (val=%d), Skins=0x%p (val=%d)\n",
                    g_pPSMapPipeline, g_pPSMapPipeline ? *g_pPSMapPipeline : -1,
                    g_pPSVehiclesPipeline, g_pPSVehiclesPipeline ? *g_pPSVehiclesPipeline : -1,
                    g_pPSSkinsPipeline, g_pPSSkinsPipeline ? *g_pPSSkinsPipeline : -1);
            }
        }
    }

    // 4. Locate and resolve BatchDraws variables in Proper Shaders (Map, Veh, Ped)
    static const uint8_t kSetePat[] = { 0x0F, 0x94, 0x05 };
    const uint8_t* pCur = textStart;
    size_t rem = textSize;
    while (rem > 32)
    {
        const uint8_t* hit1 = FindPattern(pCur, rem, kSetePat, "xxx");
        if (!hit1) break;
        uint8_t* addr1 = *reinterpret_cast<uint8_t* const*>(hit1 + 3);
        if (IsLikelyUserPtr(addr1))
        {
            const uint8_t* hit2 = FindPattern(hit1 + 7, 120, kSetePat, "xxx");
            if (hit2)
            {
                uint8_t* addr2 = *reinterpret_cast<uint8_t* const*>(hit2 + 3);
                if (addr2 == addr1 + 1)
                {
                    const uint8_t* hit3 = FindPattern(hit2 + 7, 120, kSetePat, "xxx");
                    if (hit3)
                    {
                        uint8_t* addr3 = *reinterpret_cast<uint8_t* const*>(hit3 + 3);
                        if (addr3 == addr1 + 2)
                        {
                            g_pbPSBatchMap = addr1;
                            g_pbPSBatchVeh = addr2;
                            g_pbPSBatchPed = addr3;
                            Log("[SampFixes] Resolved ProperShaders batching: Map=0x%p, Veh=0x%p, Ped=0x%p\n",
                                g_pbPSBatchMap, g_pbPSBatchVeh, g_pbPSBatchPed);
                            break;
                        }
                    }
                }
            }
        }
        size_t adv = static_cast<size_t>((hit1 - pCur) + 1);
        pCur += adv;
        rem -= adv;
    }

    // 5. Hook Proper Shaders' Map/Vehicle/Skin RenderCBs & RwCameraBegin/EndUpdate
    //    for SA-MP 2D TextDraw preview snapshots (/showid, /skins, /pass, etc.)
    if (g_bFixPreviewModels)
    {
        // 5a. Resolve Proper Shaders' reflection camera pointer (0x102d5138)
        static const uint8_t kReflCamPat[] = {
            0xB8, 0xF0, 0xE4, 0x7E, 0x00, 0xFF, 0xD0, 0xBB, 0x10, 0x04, 0x7F, 0x00, 0xA3
        };
        const uint8_t* pReflCamHit = FindPattern(textStart, textSize, kReflCamPat, "xxxxxxxxxxxxx");
        if (pReflCamHit)
        {
            void* const* ppCam = *reinterpret_cast<void* const* const*>(pReflCamHit + 13);
            if (ppCam && IsLikelyUserPtr(ppCam))
                g_ppPSReflCamera = ppCam;
        }

        // 5b. Locate & hook MapRenderCB (0x10081A40) + extract WaterRefl / ShadowPass / EnvMapPass flags
        static const uint8_t kMapCBPat[] = {
            0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8,
            0x80, 0x3D, 0,0,0,0, 0x00,
            0xFF, 0x75, 0x14, 0x8B, 0x55, 0x0C, 0x8B, 0x4D, 0x08, 0xFF, 0x75, 0x10
        };
        const uint8_t* pMapCB = FindPattern(textStart, textSize, kMapCBPat, "xxxxxxxx????xxxxxxxxxxxxx");
        if (!pMapCB)
        {
            const uint8_t* pTail = FindPattern(textStart, textSize, kMapCBPat + 6, "xx????xxxxxxxxxxxxx");
            if (pTail && pTail >= textStart + 6 && pTail[-6] == 0xE9)
                pMapCB = pTail - 6;
        }
        bool okMapCB = false;
        if (pMapCB)
        {
            const uint8_t* pWaterFlag = *reinterpret_cast<const uint8_t* const*>(pMapCB + 8);
            if (pWaterFlag && IsLikelyUserPtr(pWaterFlag))
                g_pbPSInWaterRefl = pWaterFlag;

            // Follow call rel32 at pMapCB + 0x2C into MapRenderCB_Inner (0x100805D0) to extract shadow & envmap flags
            if (pMapCB[0x2C] == 0xE8)
            {
                int32_t rel = *reinterpret_cast<const int32_t*>(pMapCB + 0x2D);
                const uint8_t* pInner = pMapCB + 0x2C + 5 + rel;
                if (pInner >= textStart && pInner + 0xA0 <= textStart + textSize)
                {
                    int foundFlags = 0;
                    for (size_t k = 0; k < 0xA0 && foundFlags < 2; ++k)
                    {
                        if (pInner[k] == 0x80 && pInner[k + 1] == 0x3D && pInner[k + 6] == 0x00)
                        {
                            const uint8_t* flagPtr = *reinterpret_cast<const uint8_t* const*>(pInner + k + 2);
                            if (flagPtr && IsLikelyUserPtr(flagPtr))
                            {
                                if (foundFlags == 0) g_pbPSInShadowPass = flagPtr;
                                else                 g_pbPSInEnvMapPass = flagPtr;
                                ++foundFlags;
                            }
                        }
                    }
                }
            }

            okMapCB = InstallJumpHook(const_cast<uint8_t*>(pMapCB), &Hook_PS_MapRenderCB, &g_origPSMapRenderCB, 6);
        }

        // 5c. Locate & hook VehRenderCB (0x1012F580)
        static const uint8_t kVehCBPat[] = {
            0x55, 0x8B, 0xEC, 0xFF, 0x75, 0x14, 0x8B, 0x55, 0x0C, 0xFF, 0x75, 0x10, 0x8B, 0x4D, 0x08,
            0xE8, 0,0,0,0, 0x83, 0xC4, 0x08, 0x5D, 0xE9
        };
        const uint8_t* pVehCB = FindPattern(textStart, textSize, kVehCBPat, "xxxxxxxxxxxxxxxx????xxxxx");
        bool okVehCB = false;
        if (pVehCB)
            okVehCB = InstallJumpHook(const_cast<uint8_t*>(pVehCB), &Hook_PS_VehRenderCB, &g_origPSVehRenderCB, 6);

        // 5d. Locate & hook SkinRenderCB (11-26 or 12-26)
        static const uint8_t kSkinBodyPat[] = {
            0x8B, 0x75, 0x0C, 0x8B, 0x7D, 0x08, 0x6A, 0x24, 0x56
        };
        static const uint8_t kSkinBodyPat12[] = {
            0x8B, 0x45, 0x0C, 0x8B, 0x75, 0x08, 0x89, 0xB5, 0,0,0,0, 0x89, 0x85
        };
        const uint8_t* pSkinCB = nullptr;
        const uint8_t* pSkinBody = FindPattern(textStart, textSize, kSkinBodyPat, "xxxxxxxxx");
        if (!pSkinBody)
            pSkinBody = FindPattern(textStart, textSize, kSkinBodyPat12, "xxxxxxxx????xx");
        if (pSkinBody && pSkinBody >= textStart + 0x2D &&
            pSkinBody[-0x2D] == 0x55 && pSkinBody[-0x2C] == 0x8B && pSkinBody[-0x2B] == 0xEC &&
            pSkinBody[-0x2A] == 0x6A && pSkinBody[-0x29] == 0xFF)
        {
            pSkinCB = pSkinBody - 0x2D;
        }
        else
        {
            // Fallback: read the patched SkinRenderCB immediate written by Proper Shaders at 0x007CB276
            const uint8_t* pPatched = *reinterpret_cast<const uint8_t* const*>(0x007CB276);
            if (pPatched >= textStart && pPatched + 16 < textStart + textSize &&
                pPatched[0] == 0x55 && pPatched[1] == 0x8B && pPatched[2] == 0xEC &&
                pPatched[3] == 0x6A && pPatched[4] == 0xFF)
            {
                pSkinCB = pPatched;
            }
        }
        bool okSkinCB = false;
        if (pSkinCB)
            okSkinCB = InstallJumpHook(const_cast<uint8_t*>(pSkinCB), &Hook_PS_SkinRenderCB, &g_origPSSkinRenderCB, 5);

        // 5e. Hook GTA SA's RwCameraBeginUpdate (0x007EE190) & RwCameraEndUpdate (0x007EE180)
        bool okCamBegin = InstallJumpHook(
            reinterpret_cast<void*>(0x007EE190), &Hook_RwCameraBeginUpdate, &g_origRwCameraBeginUpdate, 8);
        bool okCamEnd = InstallJumpHook(
            reinterpret_cast<void*>(0x007EE180), &Hook_RwCameraEndUpdate, &g_origRwCameraEndUpdate, 8);

        Log("[SampFixes] Preview snapshot hooks: MapCB=%p(ok=%d), VehCB=%p(ok=%d), SkinCB=%p(ok=%d), CamBegin(ok=%d), CamEnd(ok=%d)\n",
            pMapCB, okMapCB ? 1 : 0, pVehCB, okVehCB ? 1 : 0, pSkinCB, okSkinCB ? 1 : 0,
            okCamBegin ? 1 : 0, okCamEnd ? 1 : 0);
        Log("[SampFixes] ProperShaders pass flags: waterRefl=%p, shadow=%p, envMap=%p, reflCam=%p\n",
            g_pbPSInWaterRefl, g_pbPSInShadowPass, g_pbPSInEnvMapPass, g_ppPSReflCamera);
    }

    Log("[SampFixes] ProperShaders.asi hooks: alpha_check=%p (ok=%d), drawprim=%p (ok=%d), deferred=%p, renderPass=%p\n",
        pAlphaCheck, okAlpha ? 1 : 0, pDrawPrim, okDraw ? 1 : 0, g_pbPSDeferredEnabled, g_pPSRenderPass);

    return okAlpha || (g_origPSMapRenderCB != nullptr) || (g_origPSVehRenderCB != nullptr) || (g_origPSSkinRenderCB != nullptr);
}

// ----------------------------------------------------------------------------
// Help Box & Singleplayer Hunger Fixes (CHud / CPlayerInfo)
//
// NOTE: CFont::PrintString / GetTextRect are strictly NEVER hooked globally,
// ensuring 100% native server dimensions and alignment for all SA-MP TextDraws
// (such as /pass, /showid, inventory, and speedometers).
// ----------------------------------------------------------------------------
typedef void(__cdecl* CHudDrawHelpTextFn)();
static void __cdecl Hook_CHud_DrawHelpText()
{
    if (g_bFixVerticalMouseSens)
    {
        // Fix GTA SA vertical mouse sensitivity bug (ESC slider only updates horizontal 0xB6EC1C,
        // leaving vertical 0xB6EC18 stuck at 0.0015f). Match Wesser's exact 0.6x vertical ratio
        // (0.0015 / 0.0025 = 0.6) so Y-axis scales proportionally with the ESC sensitivity slider.
        float* pMouseHoriz = reinterpret_cast<float*>(0x00B6EC1C);
        float* pMouseVert  = reinterpret_cast<float*>(0x00B6EC18);
        if (*pMouseHoriz > 0.0f)
        {
            const float targetVert = (*pMouseHoriz) * 0.6f;
            if (fabsf(*pMouseVert - targetVert) > 1e-6f)
                *pMouseVert = targetVert;
        }
    }

    if (g_bFixHelpBoxWidth)
    {
        // Suppress corrupted singleplayer tutorial help message boxes in SA-MP multiplayer.
        // Prevents dark translucent overlay boxes from obscuring the screen.
        char* pHelpPrint = reinterpret_cast<char*>(0x00BAA480); // CHud::m_pHelpMessageToPrint
        char* pHelpMsg   = reinterpret_cast<char*>(0x00BAA7A0); // CHud::m_pHelpMessage
        uint32_t* pHelpState = reinterpret_cast<uint32_t*>(0x00BAA474);
        if (pHelpPrint) pHelpPrint[0] = '\0';
        if (pHelpMsg)   pHelpMsg[0]   = '\0';
        if (pHelpState) *pHelpState   = 0;
        return;
    }
    reinterpret_cast<CHudDrawHelpTextFn>(g_origCHudDrawHelpText)();
}

typedef void(__thiscall* StartRadioFn)(void* self, int stationId, uint8_t bassSet, float bassGain, uint8_t arg4);
static void* g_origVehicleStartRadio = nullptr;

static void __fastcall Hook_VehicleStartRadio(void* self, void* /*edx*/, int stationId, uint8_t bassSet, float bassGain, uint8_t arg4)
{
    if (g_bDefaultRadioOff)
    {
        // RADIO_NONE (13 = Radio Off): vehicle starts silent on enter; user can still retune manually (R / wheel)
        stationId = 13;
    }
    StartRadioFn origFn = reinterpret_cast<StartRadioFn>(g_origVehicleStartRadio ? g_origVehicleStartRadio : reinterpret_cast<void*>(0x004EB3C0));
    origFn(self, stationId, bassSet, bassGain, arg4);
}

// ----------------------------------------------------------------------------
// Extended Native Bullet Traces (CBulletTraces::AddTrace 0x00723750)
// Keeps original GTA SA bullet traces visible longer (default 5000ms) with
// zero per-frame loop cost, recycles the oldest slot if all 16 slots are full,
// and bypasses GTA's 5/10-trace lifetime halving/quartering.
// ----------------------------------------------------------------------------
typedef void(__cdecl* AddBulletTraceFn)(void* start, void* end, float radius, uint32_t timeMs, uint8_t transparency);
static void* g_origAddBulletTrace = nullptr;

static void __cdecl Hook_CBulletTraces_AddTrace(void* start, void* end, float radius, uint32_t timeMs, uint8_t transparency)
{
    AddBulletTraceFn origFn = reinterpret_cast<AddBulletTraceFn>(g_origAddBulletTrace);
    if (!origFn)
        return;

    if (g_nBulletTraceLifetimeMs <= 0)
    {
        origFn(start, end, radius, timeMs, transparency);
        return;
    }

    constexpr uintptr_t kTracesBase = 0x00C7C748; // CBulletTraces::aTraces[16]
    constexpr size_t    kTraceSize  = 0x2C;       // sizeof(CBulletTrace)
    constexpr int       kMaxTraces  = 16;

    uint8_t prevExists[kMaxTraces];
    int oldestIdx = -1;
    uint32_t oldestTime = 0xFFFFFFFFu;
    int freeSlot = -1;

    for (int i = 0; i < kMaxTraces; ++i)
    {
        uint8_t* slot = reinterpret_cast<uint8_t*>(kTracesBase + static_cast<uintptr_t>(i) * kTraceSize);
        prevExists[i] = slot[0x18]; // m_bExists
        if (prevExists[i] == 0)
        {
            if (freeSlot < 0) freeSlot = i;
        }
        else
        {
            uint32_t created = *reinterpret_cast<uint32_t*>(slot + 0x1C); // m_nCreationTime
            if (oldestIdx < 0 || created < oldestTime)
            {
                oldestTime = created;
                oldestIdx = i;
            }
        }
    }

    // If all 16 slots are busy, recycle the oldest trace so new shots are never dropped
    if (freeSlot < 0 && oldestIdx >= 0)
    {
        uint8_t* oldestSlot = reinterpret_cast<uint8_t*>(kTracesBase + static_cast<uintptr_t>(oldestIdx) * kTraceSize);
        oldestSlot[0x18] = 0;
        prevExists[oldestIdx] = 0;
    }

    const uint32_t targetLife = static_cast<uint32_t>(g_nBulletTraceLifetimeMs);
    origFn(start, end, radius, (timeMs < targetLife) ? targetLife : timeMs, transparency);

    // Restore full lifetime on the newly created slot (overrides GTA's 0.5x / 0.25x throttling)
    for (int i = 0; i < kMaxTraces; ++i)
    {
        uint8_t* slot = reinterpret_cast<uint8_t*>(kTracesBase + static_cast<uintptr_t>(i) * kTraceSize);
        if (prevExists[i] == 0 && slot[0x18] != 0)
        {
            uint32_t* pLife = reinterpret_cast<uint32_t*>(slot + 0x20); // m_nLifeTime
            if (*pLife < targetLife)
                *pLife = targetLife;
            break;
        }
    }
}

// ----------------------------------------------------------------------------
// Standalone Fallback Bullet Holes (auto-yields when Proper Shaders decals active)
// Hooks CWeapon::DoBulletImpact (0x0073B550) to record static world impacts and
// CBulletTraces::Render (0x00723C10) to batch-draw up to 128 decals in 1 D3D9 call
// using a procedural 2x2 managed bullet-hole atlas (zero external texture files).
// ----------------------------------------------------------------------------
struct BulletHoleEntry
{
    float    px, py, pz;
    float    tx, ty, tz; // scaled tangent
    float    bx, by, bz; // scaled bitangent
    uint32_t createdTick;
    uint8_t  variant;
    bool     active;
};

struct BulletHoleVertex
{
    float    x, y, z;
    D3DCOLOR color;
    float    u, v;
};

static constexpr int   kMaxBulletHoles = 128;
static BulletHoleEntry g_bulletHoles[kMaxBulletHoles] = {};
static int             g_bulletHoleCursor = 0;
static int             g_bulletHoleActiveCount = 0;
static uint32_t        g_bulletHoleRng = 0x51A7F3B9u;
static IDirect3DTexture9* g_pBulletHoleTex = nullptr;
static IDirect3DDevice9*  g_pBulletHoleTexDev = nullptr;

static void* g_origDoBulletImpact = nullptr;
static void* g_origBulletTracesRender = nullptr;

static bool IsProperShadersBulletHolesActive()
{
    return g_bPSBulletHolesConfigured && g_pbPSDeferredEnabled && (*g_pbPSDeferredEnabled != 0);
}

static void DetectProperShadersBulletHolesConfig(HMODULE hPS)
{
    g_bPSBulletHolesConfigured = false;
    if (!hPS) return;

    char psPath[MAX_PATH] = {};
    if (!GetModuleFileNameA(hPS, psPath, MAX_PATH))
        return;

    char* slash = strrchr(psPath, '\\');
    if (!slash) return;
    *(slash + 1) = '\0';

    char decalsIni[MAX_PATH] = {};
    snprintf(decalsIni, sizeof(decalsIni), "%ssettings\\ProperShaders - Decals.ini", psPath);
    if (GetFileAttributesA(decalsIni) == INVALID_FILE_ATTRIBUTES)
        return;

    const bool projOn  = GetPrivateProfileIntA("DecalProjectors", "Enabled", 0, decalsIni) != 0;
    const bool holesOn = GetPrivateProfileIntA("BulletHoles", "Enabled", 0, decalsIni) != 0;
    g_bPSBulletHolesConfigured = projOn && holesOn;
    Log("[SampFixes] ProperShaders Decals check (%s): DecalProjectors=%d, BulletHoles=%d -> yield=%d\n",
        decalsIni, projOn ? 1 : 0, holesOn ? 1 : 0, g_bPSBulletHolesConfigured ? 1 : 0);
}

static uint32_t NextHoleRand()
{
    g_bulletHoleRng = g_bulletHoleRng * 1664525u + 1013904223u;
    return g_bulletHoleRng;
}

static float Hash2D(int x, int y, uint32_t seed)
{
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

static float ValueNoise2D(float x, float y, uint32_t seed)
{
    const int ix = static_cast<int>(floorf(x));
    const int iy = static_cast<int>(floorf(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float a = Hash2D(ix,     iy,     seed);
    const float b = Hash2D(ix + 1, iy,     seed);
    const float c = Hash2D(ix,     iy + 1, seed);
    const float d = Hash2D(ix + 1, iy + 1, seed);
    return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
}

static float Fbm2D(float x, float y, uint32_t seed)
{
    float v = 0.0f;
    float amp = 0.55f;
    float freq = 1.0f;
    for (int i = 0; i < 4; ++i)
    {
        v += amp * ValueNoise2D(x * freq, y * freq, seed + static_cast<uint32_t>(i) * 97u);
        freq *= 2.05f;
        amp *= 0.48f;
    }
    return v;
}

static void EnsureBulletHoleTexture(IDirect3DDevice9* pDev)
{
    if (g_pBulletHoleTex && g_pBulletHoleTexDev == pDev)
        return;

    if (g_pBulletHoleTex)
    {
        g_pBulletHoleTex->Release();
        g_pBulletHoleTex = nullptr;
    }
    g_pBulletHoleTexDev = pDev;

    // 128x128 2x2 atlas (4 distinct organic 3D-shaded chipped bullet craters)
    IDirect3DTexture9* pTex = nullptr;
    if (FAILED(pDev->CreateTexture(128, 128, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pTex, nullptr)) || !pTex)
        return;

    D3DLOCKED_RECT lr = {};
    if (SUCCEEDED(pTex->LockRect(0, &lr, nullptr, 0)))
    {
        for (int tile = 0; tile < 4; ++tile)
        {
            const int tx0 = (tile & 1) * 64;
            const int ty0 = (tile >> 1) * 64;
            const uint32_t seed = 1009u + static_cast<uint32_t>(tile) * 7919u;
            const float aspX = (tile == 1) ? 1.14f : (tile == 2 ? 0.90f : 1.0f);
            const float aspY = (tile == 3) ? 1.14f : 1.0f;

            float heightMap[64 * 64];
            float noiseA[64 * 64];
            float noiseB[64 * 64];
            float distMap[64 * 64];

            for (int y = 0; y < 64; ++y)
            {
                for (int x = 0; x < 64; ++x)
                {
                    const int idx = y * 64 + x;
                    const float dx = ((static_cast<float>(x) - 31.5f) / 31.5f) * aspX;
                    const float dy = ((static_cast<float>(y) - 31.5f) / 31.5f) * aspY;
                    const float r  = sqrtf(dx * dx + dy * dy);
                    const float n1 = Fbm2D(dx * 3.4f + 5.0f, dy * 3.4f + 5.0f, seed);
                    const float n2 = Fbm2D(dx * 9.0f + 11.0f, dy * 9.0f + 11.0f, seed + 313u);
                    noiseA[idx] = n1;
                    noiseB[idx] = n2;

                    const float er = r + (n1 - 0.5f) * 0.28f + (n2 - 0.5f) * 0.10f;
                    distMap[idx] = er;

                    float h = 0.0f;
                    if (er < 0.28f)
                        h = -1.0f + (er / 0.28f) * 0.75f;
                    else if (er < 0.78f)
                        h = sinf(((er - 0.28f) / 0.50f) * 3.14159f) * (0.55f + 0.45f * n2) - 0.15f;
                    heightMap[idx] = h;
                }
            }

            const float coreR = 0.19f + 0.03f * static_cast<float>(tile & 1);
            const float chipR = 0.66f + 0.07f * static_cast<float>(tile >> 1);
            const float outerR = 0.90f;

            for (int y = 0; y < 64; ++y)
            {
                uint32_t* row = reinterpret_cast<uint32_t*>(
                    reinterpret_cast<uint8_t*>(lr.pBits) + (ty0 + y) * lr.Pitch) + tx0;
                for (int x = 0; x < 64; ++x)
                {
                    const int idx = y * 64 + x;
                    const float n  = noiseA[idx];
                    const float n2 = noiseB[idx];
                    const float er = distMap[idx];

                    const int xm = (x > 0) ? x - 1 : 0;
                    const int xp = (x < 63) ? x + 1 : 63;
                    const int ym = (y > 0) ? y - 1 : 0;
                    const int yp = (y < 63) ? y + 1 : 63;
                    const float gx = (heightMap[y * 64 + xp] - heightMap[y * 64 + xm]) * 3.8f;
                    const float gy = (heightMap[yp * 64 + x] - heightMap[ym * 64 + x]) * 3.8f;
                    const float invLen = 1.0f / sqrtf(gx * gx + gy * gy + 1.0f);
                    const float ndotl = std::clamp((-gx * invLen) * (-0.58f) + (-gy * invLen) * (-0.64f) + invLen * 0.50f, 0.0f, 1.0f);

                    float alpha = 0.0f;
                    float cr = 0.1f, cg = 0.1f, cb = 0.1f;

                    if (er < coreR)
                    {
                        const float t = er / coreR;
                        alpha = 0.95f;
                        const float s = 0.03f + 0.10f * t * t + (n2 - 0.5f) * 0.04f;
                        cr = s; cg = s * 0.98f; cb = s * 0.94f;
                    }
                    else if (er < chipR)
                    {
                        const float t = (er - coreR) / (chipR - coreR);
                        const float coreBlend = std::clamp(t * 2.8f, 0.0f, 1.0f);
                        const float edgeFade = 1.0f - std::clamp((t - 0.68f) / 0.32f, 0.0f, 1.0f);
                        alpha = std::clamp((0.86f * edgeFade + 0.18f * n2) * (0.70f + 0.35f * n), 0.0f, 0.94f);

                        const float lit = 0.32f + 0.56f * ndotl + (n2 - 0.5f) * 0.18f;
                        const float s = 0.09f + (lit - 0.09f) * coreBlend;
                        cr = std::clamp(s * 1.04f, 0.0f, 0.95f);
                        cg = std::clamp(s * 0.99f, 0.0f, 0.92f);
                        cb = std::clamp(s * 0.91f, 0.0f, 0.86f);
                    }
                    else if (er < outerR)
                    {
                        const float t = (er - chipR) / (outerR - chipR);
                        alpha = (1.0f - t) * (1.0f - t) * 0.34f * std::clamp(n * 1.35f, 0.0f, 1.0f);
                        const float s = 0.22f + 0.25f * ndotl;
                        cr = s * 1.02f; cg = s * 0.98f; cb = s * 0.92f;
                    }

                    const uint8_t a = static_cast<uint8_t>(std::clamp(alpha * 255.0f, 0.0f, 255.0f));
                    const uint8_t r8 = static_cast<uint8_t>(std::clamp(cr * 255.0f, 0.0f, 255.0f));
                    const uint8_t g8 = static_cast<uint8_t>(std::clamp(cg * 255.0f, 0.0f, 255.0f));
                    const uint8_t b8 = static_cast<uint8_t>(std::clamp(cb * 255.0f, 0.0f, 255.0f));
                    row[x] = D3DCOLOR_ARGB(a, r8, g8, b8);
                }
            }
        }
        pTex->UnlockRect(0);
    }

    g_pBulletHoleTex = pTex;
}

typedef void(__thiscall* DoBulletImpactFn)(void* weapon, void* owner, void* victim, void* startPt, void* endPt, void* colPoint, int incrementalHit);
static void __fastcall Hook_CWeapon_DoBulletImpact(void* weapon, void* /*edx*/, void* owner, void* victim, void* startPt, void* endPt, void* colPoint, int incrementalHit)
{
    if (g_origDoBulletImpact)
        reinterpret_cast<DoBulletImpactFn>(g_origDoBulletImpact)(weapon, owner, victim, startPt, endPt, colPoint, incrementalHit);

    if (!g_bBulletHoles || IsProperShadersBulletHolesActive() || !colPoint || !IsLikelyUserPtr(colPoint))
        return;

    // Only place persistent static decals on buildings (1) and static objects (4)
    if (victim && IsLikelyUserPtr(victim))
    {
        const uint8_t entType = (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(victim) + 0x36)) & 0x07u;
        if (entType != 1 && entType != 4)
            return;
    }

    const uint8_t* cp = reinterpret_cast<const uint8_t*>(colPoint);
    const float px = *reinterpret_cast<const float*>(cp + 0x00);
    const float py = *reinterpret_cast<const float*>(cp + 0x04);
    const float pz = *reinterpret_cast<const float*>(cp + 0x08);
    float nx = *reinterpret_cast<const float*>(cp + 0x10);
    float ny = *reinterpret_cast<const float*>(cp + 0x14);
    float nz = *reinterpret_cast<const float*>(cp + 0x18);
    const uint8_t surfB = cp[0x24];

    // Skip water / invalid normals
    if (surfB == 38 || surfB == 39)
        return;
    const float nLen = sqrtf(nx * nx + ny * ny + nz * nz);
    if (nLen < 0.5f)
        return;
    nx /= nLen; ny /= nLen; nz /= nLen;

    // Compact, realistic weapon-based half-size (meters)
    float halfSize = 0.075f;
    if (weapon && IsLikelyUserPtr(weapon))
    {
        const uint32_t weapType = *reinterpret_cast<const uint32_t*>(weapon);
        if (weapType == 25 || weapType == 26 || weapType == 27) halfSize = 0.055f;     // Shotguns
        else if (weapType == 33 || weapType == 34 || weapType == 38) halfSize = 0.095f; // Rifle/Sniper/Minigun
        else if (weapType == 22 || weapType == 23 || weapType == 28 || weapType == 29 || weapType == 32) halfSize = 0.068f;
    }

    // Build orthonormal tangent basis perpendicular to surface normal
    float upx = 0.0f, upy = 0.0f, upz = 1.0f;
    if (fabsf(nz) > 0.92f) { upx = 1.0f; upy = 0.0f; upz = 0.0f; }

    float tx = upy * nz - upz * ny;
    float ty = upz * nx - upx * nz;
    float tz = upx * ny - upy * nx;
    const float tLen = sqrtf(tx * tx + ty * ty + tz * tz);
    if (tLen < 1e-4f) return;
    tx /= tLen; ty /= tLen; tz /= tLen;

    const float bx = ny * tz - nz * ty;
    const float by = nz * tx - nx * tz;
    const float bz = nx * ty - ny * tx;

    // Random rotation & slight natural scale variation (0.85x..1.18x)
    const uint32_t rnd = NextHoleRand();
    const float scaleJitter = 0.85f + static_cast<float>((rnd >> 24) & 0xFFu) * (0.33f / 255.0f);
    const float finalHalf = halfSize * scaleJitter;
    const float angle = static_cast<float>(rnd & 0xFFFFu) * (6.2831853f / 65536.0f);
    const float ca = cosf(angle) * finalHalf;
    const float sa = sinf(angle) * finalHalf;

    BulletHoleEntry& e = g_bulletHoles[g_bulletHoleCursor];
    if (!e.active) ++g_bulletHoleActiveCount;
    g_bulletHoleCursor = (g_bulletHoleCursor + 1) % kMaxBulletHoles;

    // Small normal offset avoids Z-fighting without relying on GPU depth-bias quirks
    constexpr float kNormalBias = 0.015f;
    e.px = px + nx * kNormalBias;
    e.py = py + ny * kNormalBias;
    e.pz = pz + nz * kNormalBias;
    e.tx = tx * ca + bx * sa;
    e.ty = ty * ca + by * sa;
    e.tz = tz * ca + bz * sa;
    e.bx = bx * ca - tx * sa;
    e.by = by * ca - ty * sa;
    e.bz = bz * ca - tz * sa;
    e.createdTick = GetTickCount();
    e.variant = static_cast<uint8_t>((rnd >> 16) & 3u);
    e.active = true;
}

struct BikeVec3 { float x, y, z; };

struct BikeLightSpec
{
    uint16_t modelId;
    const char* name;
    float fx, fy, fz, fSize;
    float rx, ry, rz, rSize;
};

static const BikeLightSpec g_bikeLightSpecs[3] = {
    // modelId, name,          fx,    fy,    fz,   fSize,  rx,     ry,    rz,   rSize
    { 481, "BMX",          -0.02f, 0.43f, 0.29f, 0.07f, 0.00f, -0.28f, 0.09f, 0.11f },
    { 509, "Bike",          0.01f, 0.45f, 0.31f, 0.07f, 0.00f, -0.76f, 0.27f, 0.11f },
    { 510, "Mountain Bike", 0.00f, 0.45f, 0.36f, 0.07f, 0.01f, -0.31f, 0.21f, 0.11f },
};

static const BikeLightSpec* FindBikeLightSpec(uint16_t modelId)
{
    for (const auto& s : g_bikeLightSpecs)
    {
        if (s.modelId == modelId)
            return &s;
    }
    return nullptr;
}

static void* g_origPreRenderBikeLights = nullptr;

struct BikeLampDrawItem
{
    float px, py, pz;   // front lamp lens center (world)
    float rx, ry, rz;   // chassis right axis
    float fx, fy, fz;   // chassis forward axis
    float ux, uy, uz;   // chassis up axis
};

static constexpr int kMaxBikeLampDraws = 32;
static BikeLampDrawItem g_bikeLampDraws[kMaxBikeLampDraws] = {};
static int              g_bikeLampDrawCount = 0;

static inline bool IsValidGamePtr(const void* ptr)
{
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= 0x10000u && addr <= 0xFFFE0000u;
}

static void EmitSingleBicycleLight(uint8_t* veh, const BikeLightSpec* spec, bool emitPointLights)
{
    if (!veh || !spec)
        return;

    // Use the rendered chassis node's live RenderWare LTM (CBike::m_aBikeNodes[BIKE_CHASSIS] at veh + 0x5A4)
    // so both lights move 1:1 with the actual rendered 3D bicycle frame through lean, suspension squat,
    // acceleration/braking pitch, and wheelies with zero drift. Fall back to m_mLeanMatrix -> m_matrix.
    const float* baseMat = *reinterpret_cast<const float* const*>(veh + 0x14); // CMatrix*
    if (!baseMat || !IsValidGamePtr(baseMat))
        return;

    const float* mat = baseMat;
    using RwFrameGetLtmFn = const float* (__cdecl*)(void*);
    void* chassisFrame = *reinterpret_cast<void* const*>(veh + 0x5A4); // m_aBikeNodes[BIKE_CHASSIS]
    bool gotChassisLtm = false;
    if (chassisFrame && IsValidGamePtr(chassisFrame))
    {
        const float* ltm = reinterpret_cast<RwFrameGetLtmFn>(0x007F0990)(chassisFrame);
        if (ltm && IsValidGamePtr(ltm))
        {
            const float fLenSq = ltm[4] * ltm[4] + ltm[5] * ltm[5] + ltm[6] * ltm[6];
            const float uLenSq = ltm[8] * ltm[8] + ltm[9] * ltm[9] + ltm[10] * ltm[10];
            if (fLenSq > 0.5f && fLenSq < 1.5f && uLenSq > 0.5f && uLenSq < 1.5f)
            {
                mat = ltm;
                gotChassisLtm = true;
            }
        }
    }
    if (!gotChassisLtm && veh[0x5C8] != 0)
    {
        const float* leanMat = reinterpret_cast<const float*>(veh + 0x5CC); // CBike::m_mLeanMatrix
        const float fLenSq = leanMat[4] * leanMat[4] + leanMat[5] * leanMat[5] + leanMat[6] * leanMat[6];
        const float uLenSq = leanMat[8] * leanMat[8] + leanMat[9] * leanMat[9] + leanMat[10] * leanMat[10];
        if (fLenSq > 0.5f && fLenSq < 1.5f && uLenSq > 0.5f && uLenSq < 1.5f)
            mat = leanMat;
    }

    using RegisterCoronaFn = void(__cdecl*)(
        uint32_t id, void* attachTo,
        uint8_t r, uint8_t g, uint8_t b, uint8_t a,
        const BikeVec3& posn, float radius, float farClip,
        int coronaType, int flareType,
        bool enableReflection, bool checkObstacles,
        int paramNotUsed, float angle, bool longDistance,
        float nearClip, uint8_t fadeState, float fadeSpeed,
        bool onlyFromBelow, bool reflectionDelay);
    using AddLightFn = void(__cdecl*)(
        uint8_t lightType, BikeVec3 point, BikeVec3 direction,
        float radius, float r, float g, float b,
        uint8_t fogType, bool generateExtraShadows, void* entityAffected);
    using StoreCarLightShadowFn = void(__cdecl*)(
        void* vehicle, int id, void* texture, BikeVec3* posn,
        float frontX, float frontY, float sideX, float sideY,
        uint8_t r, uint8_t g, uint8_t b, float maxViewAngle);

    auto fnRegisterCorona = reinterpret_cast<RegisterCoronaFn>(0x006FC580);
    auto fnAddLight       = reinterpret_cast<AddLightFn>(0x007000E0);
    auto fnStoreShadow    = reinterpret_cast<StoreCarLightShadowFn>(0x0070C500);
    void* pHeadlightTex   = *reinterpret_cast<void**>(0x00C403F8); // gpShadowHeadLightsTex

    const float rx = mat[0],  ry = mat[1],  rz = mat[2];   // right (leaned)
    const float fx = mat[4],  fy = mat[5],  fz = mat[6];   // forward (leaned)
    const float ux = mat[8],  uy = mat[9],  uz = mat[10];  // up (leaned)
    const float px = mat[12], py = mat[13], pz = mat[14];  // pos (leaned)

    // Flat/upright forward & right from veh->m_matrix for ground shadow projection
    const float brx = baseMat[0], bry = baseMat[1];
    const float bfx = baseMat[4], bfy = baseMat[5], bfz = baseMat[6];
    const float bpx = baseMat[12], bpy = baseMat[13], bpz = baseMat[14];

    const float breakPedal = *reinterpret_cast<const float*>(veh + 0x4A0); // CVehicle::m_fBreakPedal
    const bool braking = (breakPedal > 0.1f);

    // Transform local offsets using m_mLeanMatrix into world space so coronas tilt with the bike
    const BikeVec3 frontWorld = {
        px + rx * spec->fx + fx * spec->fy + ux * spec->fz,
        py + ry * spec->fx + fy * spec->fy + uy * spec->fz,
        pz + rz * spec->fx + fz * spec->fy + uz * spec->fz
    };
    const BikeVec3 rearWorld = {
        px + rx * spec->rx + fx * spec->ry + ux * spec->rz,
        py + ry * spec->rx + fy * spec->ry + uy * spec->rz,
        pz + rz * spec->rx + fz * spec->ry + uz * spec->rz
    };

    const uint32_t baseId = reinterpret_cast<uint32_t>(veh) ^ 0xB1C00000u;
    const bool psDeferred = (g_pbPSDeferredEnabled != nullptr && *g_pbPSDeferredEnabled != 0);

    // Record for 3D procedural headlamp housing render pass (sleek black LED flashlight on stem)
    if (g_bikeLampDrawCount < kMaxBikeLampDraws)
    {
        BikeLampDrawItem& item = g_bikeLampDraws[g_bikeLampDrawCount++];
        item.px = frontWorld.x; item.py = frontWorld.y; item.pz = frontWorld.z;
        item.rx = rx; item.ry = ry; item.rz = rz;
        item.fx = fx; item.fy = fy; item.fz = fz;
        item.ux = ux; item.uy = uy; item.uz = uz;
    }

    // Directional camera visibility so front white glow never bleeds through the back of the lamp housing
    float frontDot = 1.0f;
    float rearDot  = 1.0f;
    {
        const float* camPos = reinterpret_cast<const float*>(0x00B6F9CC); // TheCamera.m_mCameraMatrix.pos
        const float dxf = camPos[0] - frontWorld.x;
        const float dyf = camPos[1] - frontWorld.y;
        const float dzf = camPos[2] - frontWorld.z;
        const float lenF = sqrtf(dxf * dxf + dyf * dyf + dzf * dzf);
        if (lenF > 0.01f)
            frontDot = (dxf * fx + dyf * fy + dzf * fz) / lenF;

        const float dxr = camPos[0] - rearWorld.x;
        const float dyr = camPos[1] - rearWorld.y;
        const float dzr = camPos[2] - rearWorld.z;
        const float lenR = sqrtf(dxr * dxr + dyr * dyr + dzr * dzr);
        if (lenR > 0.01f)
            rearDot = -(dxr * fx + dyr * fy + dzr * fz) / lenR;
    }

    const float frontVis = std::clamp((frontDot + 0.20f) / 0.45f, 0.0f, 1.0f);
    const float rearVis  = std::clamp((rearDot  + 0.35f) / 0.55f, 0.0f, 1.0f);

    // 1. Front warm-white headlight corona + rear red taillight / brake corona
    //    Pass attachTo = nullptr with chassis-LTM world coordinates so coronas track the rendered frame 1:1.
    __try
    {
        const BikeVec3 frontCoronaPos = {
            frontWorld.x + fx * 0.014f,
            frontWorld.y + fy * 0.014f,
            frontWorld.z + fz * 0.014f
        };
        const uint8_t frontAlpha = static_cast<uint8_t>(225.0f * frontVis + 0.5f);
        const float   frontRad   = spec->fSize * (0.65f + 0.35f * frontVis);
        fnRegisterCorona(
            baseId + 1u, nullptr, 255, 246, 218, frontAlpha,
            frontCoronaPos, frontRad, 85.0f,
            0, 0, true, false,
            0, 0.0f, false, 0.0f, 0, 120.0f, false, false);

        const uint8_t rearBaseAlpha = braking ? 255 : 205;
        const uint8_t rearAlpha = static_cast<uint8_t>(static_cast<float>(rearBaseAlpha) * rearVis + 0.5f);
        fnRegisterCorona(
            baseId + 2u, nullptr, 255, 22, 18, rearAlpha,
            rearWorld, braking ? (spec->rSize * 1.45f) : spec->rSize, 65.0f,
            0, 0, true, false,
            0, 0.0f, false, 0.0f, 0, 120.0f, false, false);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        static bool s_logged = false;
        if (!s_logged) { s_logged = true; Log("[SampFixes] BikeLights corona exception 0x%08X\n", GetExceptionCode()); }
    }

    // 2. Native directional headlight (CPointLights::AddLight type 1 = LIGHT_DIRECTIONAL, same as GTA SA cars/bikes)
    //    Shifted slightly ahead of the front tire so the road beam starts naturally in front of the bike.
    if (emitPointLights)
    {
        __try
        {
            const BikeVec3 headLightOrigin = {
                frontWorld.x + fx * 0.85f - ux * 0.04f,
                frontWorld.y + fy * 0.85f - uy * 0.04f,
                frontWorld.z + fz * 0.85f - uz * 0.04f
            };
            const BikeVec3 headDir = { fx, fy, fz - 0.16f };
            if (psDeferred)
            {
                // Proper Shaders deferred lighting (single clean beam, no harsh white ground decal)
                fnAddLight(1, headLightOrigin, headDir, 11.5f, 0.56f, 0.53f, 0.44f, 0, false, nullptr);
            }
            else
            {
                // Vanilla GTA SA dynamic directional light
                fnAddLight(1, headLightOrigin, headDir, 9.5f, 0.50f, 0.48f, 0.40f, 0, false, nullptr);
            }

            // Subtle rear red tail/stop glow behind the bike
            const BikeVec3 rearGlowPos = {
                rearWorld.x - fx * 0.22f,
                rearWorld.y - fy * 0.22f,
                rearWorld.z - fz * 0.22f
            };
            const BikeVec3 zeroDir = { 0.0f, 0.0f, 0.0f };
            fnAddLight(0, rearGlowPos, zeroDir,
                       braking ? 2.6f : 1.4f,
                       braking ? 0.72f : 0.34f, 0.03f, 0.02f,
                       0, false, nullptr);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            static bool s_logged = false;
            if (!s_logged) { s_logged = true; Log("[SampFixes] BikeLights addLight exception 0x%08X\n", GetExceptionCode()); }
        }
    }

    // 3. Vanilla GTA SA ground headlight cone ONLY when Proper Shaders DeferredLights is OFF
    //    (prevents double-lighting / blown-out white ground decal under Proper Shaders)
    if (!psDeferred && emitPointLights)
    {
        __try
        {
            if (pHeadlightTex && IsValidGamePtr(pHeadlightTex))
            {
                BikeVec3 beamPos = {
                    bpx + bfx * 3.8f,
                    bpy + bfy * 3.8f,
                    bpz + bfz * 3.8f
                };
                fnStoreShadow(
                    veh, static_cast<int>(baseId + 3u), pHeadlightTex, &beamPos,
                    bfx * 3.6f, bfy * 3.6f, brx * 1.10f, bry * 1.10f,
                    155, 150, 138, 10.0f);
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            static bool s_logged = false;
            if (!s_logged) { s_logged = true; Log("[SampFixes] BikeLights storeShadow exception 0x%08X\n", GetExceptionCode()); }
        }
    }
}

static void UpdateBicycleLights()
{
    g_bikeLampDrawCount = 0;
    if (!g_bBicycleLights || g_bShuttingDown)
        return;

    static bool s_loggedRun = false;
    static bool s_loggedEmit = false;

    __try
    {
        uint8_t* pPool = *reinterpret_cast<uint8_t**>(0x00B74494); // CPools::ms_pVehiclePool
        uint8_t* pObjects = (pPool && IsValidGamePtr(pPool)) ? *reinterpret_cast<uint8_t**>(pPool + 0x00) : nullptr;
        uint8_t* pByteMap = (pPool && IsValidGamePtr(pPool)) ? *reinterpret_cast<uint8_t**>(pPool + 0x04) : nullptr;
        int32_t  nSize    = (pPool && IsValidGamePtr(pPool)) ? *reinterpret_cast<int32_t*>(pPool + 0x08) : 0;

        if (!s_loggedRun)
        {
            s_loggedRun = true;
            Log("[SampFixes] BikeLights first tick: pPool=%p pObjects=%p pByteMap=%p nSize=%d\n",
                pPool, pObjects, pByteMap, nSize);
        }

        uint8_t* emittedPlayerVeh = nullptr;
        const float* camPos = reinterpret_cast<const float*>(0x00B6F9CC); // TheCamera.m_mCameraMatrix.pos

        if (pObjects && pByteMap && IsValidGamePtr(pObjects) && IsValidGamePtr(pByteMap) && nSize > 0 && nSize <= 8192)
        {
            constexpr size_t kVehStride = 0xA18; // sizeof(CHeli)
            for (int32_t i = 0; i < nSize; ++i)
            {
                if (pByteMap[i] & 0x80)
                    continue;

                uint8_t* veh = pObjects + static_cast<size_t>(i) * kVehStride;
                const uint16_t modelId = *reinterpret_cast<const uint16_t*>(veh + 0x22);
                const BikeLightSpec* spec = FindBikeLightSpec(modelId);
                if (!spec)
                    continue;

                // Must have a valid rendered clump/matrix (skip unstreamed/destroyed bikes)
                void* rwObj = *reinterpret_cast<void* const*>(veh + 0x18); // CEntity::m_pRwObject
                const float* baseMat = *reinterpret_cast<const float* const*>(veh + 0x14);
                if (!rwObj || !baseMat || !IsValidGamePtr(baseMat))
                    continue;

                const float dx = baseMat[12] - camPos[0];
                const float dy = baseMat[13] - camPos[1];
                const float dz = baseMat[14] - camPos[2];
                const float distSq = dx * dx + dy * dy + dz * dz;
                if (distSq > 85.0f * 85.0f)
                    continue;

                void* driver = *reinterpret_cast<void* const*>(veh + 0x460); // CVehicle::m_pDriver
                const bool emitPointLights = (driver != nullptr) ? (distSq <= 55.0f * 55.0f) : (distSq <= 35.0f * 35.0f);

                if (!s_loggedEmit)
                {
                    s_loggedEmit = true;
                    Log("[SampFixes] BikeLights emitting (pool) for %s (%u) veh=%p driver=%p mat=%p\n",
                        spec->name, modelId, veh, driver, baseMat);
                }
                EmitSingleBicycleLight(veh, spec, emitPointLights);
                emittedPlayerVeh = veh;
            }
        }

        // Fallback: always ensure local player's bicycle gets lights even if pool layout differs
        using FindPlayerVehFn = uint8_t* (__cdecl*)(int, bool);
        uint8_t* pPlayerVeh = reinterpret_cast<FindPlayerVehFn>(0x0056E0D0)(-1, false);
        if (pPlayerVeh && pPlayerVeh != emittedPlayerVeh && IsValidGamePtr(pPlayerVeh))
        {
            const uint16_t modelId = *reinterpret_cast<const uint16_t*>(pPlayerVeh + 0x22);
            const BikeLightSpec* spec = FindBikeLightSpec(modelId);
            if (spec)
            {
                if (!s_loggedEmit)
                {
                    s_loggedEmit = true;
                    Log("[SampFixes] BikeLights emitting (player fallback) for %s (%u) veh=%p mat=%p\n",
                        spec->name, modelId, pPlayerVeh, *reinterpret_cast<void* const*>(pPlayerVeh + 0x14));
                }
                EmitSingleBicycleLight(pPlayerVeh, spec, true);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        static bool s_loggedExc = false;
        if (!s_loggedExc)
        {
            s_loggedExc = true;
            Log("[SampFixes] BikeLights outer exception 0x%08X\n", GetExceptionCode());
        }
    }
}

static void __cdecl Hook_PreRender_BikeLights()
{
    if (g_origPreRenderBikeLights)
        reinterpret_cast<void(__cdecl*)()>(g_origPreRenderBikeLights)();

    UpdateBicycleLights();
}

static void RenderBicycleHeadlampMeshes()
{
    if (!g_bBicycleLights || g_bikeLampDrawCount <= 0 || g_bShuttingDown)
        return;

    __try
    {
        IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        if (!pDev || !IsValidGamePtr(pDev))
            return;

        struct LampVtx { float x, y, z; D3DCOLOR col; };
        constexpr int kSegs = 12;
        constexpr int kMaxVertsPerLamp = (kSegs * 6) * 2 + (kSegs * 3) * 2 + 36; // barrel + bezel + rear cap + lens + mount
        static LampVtx s_verts[kMaxBikeLampDraws * kMaxVertsPerLamp];
        int vc = 0;

        auto pushTri = [&](const LampVtx& a, const LampVtx& b, const LampVtx& c) {
            if (vc + 3 <= kMaxBikeLampDraws * kMaxVertsPerLamp)
            {
                s_verts[vc++] = a;
                s_verts[vc++] = b;
                s_verts[vc++] = c;
            }
        };

        constexpr float kTwoPi = 6.2831853f;
        const float rBody  = 0.021f;
        const float rBezel = 0.023f;
        const float rLens  = 0.019f;
        const float yBack  = -0.078f;
        const float yNeck  = -0.010f;
        const float yFront =  0.000f;

        for (int b = 0; b < g_bikeLampDrawCount; ++b)
        {
            const BikeLampDrawItem& L = g_bikeLampDraws[b];
            auto toWorld = [&](float lx, float ly, float lz, D3DCOLOR col) -> LampVtx {
                return {
                    L.px + L.rx * lx + L.fx * ly + L.ux * lz,
                    L.py + L.ry * lx + L.fy * ly + L.uy * lz,
                    L.pz + L.rz * lx + L.fz * ly + L.uz * lz,
                    col
                };
            };

            const LampVtx backCenter  = toWorld(0.0f, yBack, 0.0f, 0xFF14161Cu);
            const LampVtx frontCenter = toWorld(0.0f, yFront + 0.001f, 0.0f, 0xFFFFFEF4u);

            for (int i = 0; i < kSegs; ++i)
            {
                const float a0 = (static_cast<float>(i)     / static_cast<float>(kSegs)) * kTwoPi;
                const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kSegs)) * kTwoPi;
                const float c0 = cosf(a0), s0 = sinf(a0);
                const float c1 = cosf(a1), s1 = sinf(a1);

                // Simple top-lit metallic shading on the dark anodized aluminum cylinder
                const float shade0 = 0.5f + 0.5f * s0;
                const float shade1 = 0.5f + 0.5f * s1;
                const uint8_t b0 = static_cast<uint8_t>(20.0f + 38.0f * shade0);
                const uint8_t b1 = static_cast<uint8_t>(20.0f + 38.0f * shade1);
                const D3DCOLOR bodyCol0 = D3DCOLOR_ARGB(255, b0, static_cast<uint8_t>(b0 + 2), static_cast<uint8_t>(b0 + 7));
                const D3DCOLOR bodyCol1 = D3DCOLOR_ARGB(255, b1, static_cast<uint8_t>(b1 + 2), static_cast<uint8_t>(b1 + 7));

                const uint8_t m0 = static_cast<uint8_t>(110.0f + 85.0f * shade0);
                const uint8_t m1 = static_cast<uint8_t>(110.0f + 85.0f * shade1);
                const D3DCOLOR bezCol0 = D3DCOLOR_ARGB(255, m0, m0, static_cast<uint8_t>(m0 + 10));
                const D3DCOLOR bezCol1 = D3DCOLOR_ARGB(255, m1, m1, static_cast<uint8_t>(m1 + 10));

                // Main black cylinder barrel
                const LampVtx pB0 = toWorld(c0 * rBody, yBack, s0 * rBody, bodyCol0);
                const LampVtx pB1 = toWorld(c1 * rBody, yBack, s1 * rBody, bodyCol1);
                const LampVtx pN0 = toWorld(c0 * rBody, yNeck, s0 * rBody, bodyCol0);
                const LampVtx pN1 = toWorld(c1 * rBody, yNeck, s1 * rBody, bodyCol1);
                pushTri(pB0, pN0, pN1);
                pushTri(pB0, pN1, pB1);

                // Brushed silver front bezel collar
                const LampVtx zN0 = toWorld(c0 * rBezel, yNeck,  s0 * rBezel, bezCol0);
                const LampVtx zN1 = toWorld(c1 * rBezel, yNeck,  s1 * rBezel, bezCol1);
                const LampVtx zF0 = toWorld(c0 * rBezel, yFront, s0 * rBezel, bezCol0);
                const LampVtx zF1 = toWorld(c1 * rBezel, yFront, s1 * rBezel, bezCol1);
                pushTri(zN0, zF0, zF1);
                pushTri(zN0, zF1, zN1);

                // Rear end cap
                pushTri(backCenter, pB1, pB0);

                // Glowing warm-white front LED lens face
                const LampVtx l0 = toWorld(c0 * rLens, yFront + 0.001f, s0 * rLens, 0xFFFFEAC0u);
                const LampVtx l1 = toWorld(c1 * rLens, yFront + 0.001f, s1 * rLens, 0xFFFFEAC0u);
                pushTri(frontCenter, l0, l1);
            }

            // Small matte black mounting bracket underneath connecting lamp to handlebar stem
            const float mw = 0.008f;
            const float my0 = -0.056f, my1 = -0.026f;
            const float mzTop = -0.016f, mzBot = -0.042f;
            const D3DCOLOR mCol = 0xFF181A22u;
            const LampVtx mTL0 = toWorld(-mw, my0, mzTop, mCol);
            const LampVtx mTR0 = toWorld( mw, my0, mzTop, mCol);
            const LampVtx mBL0 = toWorld(-mw, my0, mzBot, mCol);
            const LampVtx mBR0 = toWorld( mw, my0, mzBot, mCol);
            const LampVtx mTL1 = toWorld(-mw, my1, mzTop, mCol);
            const LampVtx mTR1 = toWorld( mw, my1, mzTop, mCol);
            const LampVtx mBL1 = toWorld(-mw, my1, mzBot, mCol);
            const LampVtx mBR1 = toWorld( mw, my1, mzBot, mCol);
            // Left, right, front, back faces of clamp
            pushTri(mTL0, mBL0, mBL1); pushTri(mTL0, mBL1, mTL1);
            pushTri(mTR0, mBR1, mBR0); pushTri(mTR0, mTR1, mBR1);
            pushTri(mTL1, mBL1, mBR1); pushTri(mTL1, mBR1, mTR1);
            pushTri(mTL0, mBR0, mBL0); pushTri(mTL0, mTR0, mBR0);
        }

        if (vc == 0)
            return;

        IDirect3DStateBlock9* pSB = nullptr;
        if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &pSB)) || !pSB)
            return;
        pSB->Capture();

        static const D3DMATRIX kIdentity = { { {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1
        } } };
        pDev->SetTransform(D3DTS_WORLD, &kIdentity);
        pDev->SetVertexShader(nullptr);
        pDev->SetPixelShader(nullptr);
        pDev->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
        pDev->SetTexture(0, nullptr);
        pDev->SetTexture(1, nullptr);
        pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
        pDev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
        pDev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        pDev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        pDev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

        pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vc / 3), s_verts, sizeof(LampVtx));

        pSB->Apply();
        pSB->Release();
        InvalidateRwD3D9ShaderCache();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

typedef void(__cdecl* BulletTracesRenderFn)();
static void __cdecl Hook_CBulletTraces_Render()
{
    if (g_origBulletTracesRender)
        reinterpret_cast<BulletTracesRenderFn>(g_origBulletTracesRender)();

    RenderBicycleHeadlampMeshes();

    if (!g_bBulletHoles || g_bulletHoleActiveCount <= 0 || IsProperShadersBulletHolesActive())
        return;

    __try
    {
        IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        if (!pDev || !IsLikelyUserPtr(pDev))
            return;

        EnsureBulletHoleTexture(pDev);
        if (!g_pBulletHoleTex)
            return;

        const uint32_t now = GetTickCount();
        const uint32_t maxLife = static_cast<uint32_t>(g_nBulletHoleLifetimeMs);
        BulletHoleVertex verts[kMaxBulletHoles * 6];
        int vertCount = 0;

        for (int i = 0; i < kMaxBulletHoles; ++i)
        {
            BulletHoleEntry& e = g_bulletHoles[i];
            if (!e.active) continue;

            const uint32_t age = now - e.createdTick;
            if (age >= maxLife)
            {
                e.active = false;
                if (g_bulletHoleActiveCount > 0) --g_bulletHoleActiveCount;
                continue;
            }

            float fade = 1.0f;
            if (maxLife > 3000u && age > maxLife - 3000u)
                fade = static_cast<float>(maxLife - age) / 3000.0f;
            const uint8_t a = static_cast<uint8_t>(std::clamp(fade * 255.0f, 0.0f, 255.0f));
            const D3DCOLOR col = D3DCOLOR_ARGB(a, 255, 255, 255);

            const float u0 = (e.variant & 1) ? 0.5f : 0.0f;
            const float v0 = (e.variant & 2) ? 0.5f : 0.0f;
            const float u1 = u0 + 0.5f;
            const float v1 = v0 + 0.5f;

            const BulletHoleVertex p0 = { e.px - e.tx - e.bx, e.py - e.ty - e.by, e.pz - e.tz - e.bz, col, u0, v0 };
            const BulletHoleVertex p1 = { e.px + e.tx - e.bx, e.py + e.ty - e.by, e.pz + e.tz - e.bz, col, u1, v0 };
            const BulletHoleVertex p2 = { e.px + e.tx + e.bx, e.py + e.ty + e.by, e.pz + e.tz + e.bz, col, u1, v1 };
            const BulletHoleVertex p3 = { e.px - e.tx + e.bx, e.py - e.ty + e.by, e.pz - e.tz + e.bz, col, u0, v1 };

            verts[vertCount++] = p0; verts[vertCount++] = p1; verts[vertCount++] = p2;
            verts[vertCount++] = p0; verts[vertCount++] = p2; verts[vertCount++] = p3;
        }

        if (vertCount == 0)
            return;

        IDirect3DStateBlock9* pSB = nullptr;
        if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &pSB)) || !pSB)
            return;
        pSB->Capture();

        static const D3DMATRIX kIdentity = { { {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1
        } } };
        pDev->SetTransform(D3DTS_WORLD, &kIdentity);
        pDev->SetVertexShader(nullptr);
        pDev->SetPixelShader(nullptr);
        pDev->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        pDev->SetTexture(0, g_pBulletHoleTex);
        pDev->SetTexture(1, nullptr);
        pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
        pDev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
        pDev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        pDev->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
        pDev->SetRenderState(D3DRS_ALPHAREF, 8);
        pDev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        pDev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        pDev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        pDev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        pDev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        pDev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        pDev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        pDev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

        pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertCount / 3), verts, sizeof(BulletHoleVertex));

        pSB->Apply();
        pSB->Release();
        InvalidateRwD3D9ShaderCache();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static bool PatchRel32Call(void* callSite, void* newTarget, void** outOrigTarget)
{
    ScopedHookMutex lock;
    uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
    if (p[0] != 0xE8)
        return false;

    DWORD oldProt = 0;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        return false;

    int32_t oldDisp = *reinterpret_cast<int32_t*>(p + 1);
    if (outOrigTarget)
        *outOrigTarget = p + 5 + oldDisp;

    int32_t newDisp = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
    *reinterpret_cast<int32_t*>(p + 1) = newDisp;
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    VirtualProtect(p, 5, oldProt, &oldProt);
    return true;
}

static bool PatchBytesChecked(uintptr_t addr, const uint8_t* expected, const uint8_t* replacement, size_t len)
{
    ScopedHookMutex lock;
    uint8_t* p = reinterpret_cast<uint8_t*>(addr);
    if (expected && memcmp(p, expected, len) != 0)
        return false;

    DWORD oldProt = 0;
    if (!VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &oldProt))
        return false;

    memcpy(p, replacement, len);
    FlushInstructionCache(GetCurrentProcess(), p, len);
    VirtualProtect(p, len, oldProt, &oldProt);
    return true;
}

// ----------------------------------------------------------------------------
// Live Transparent ESC Menu & Work-in-Background (Anti-AFK)
// ----------------------------------------------------------------------------
// Mirrors SA-MP Addon's non-pausing transparent ESC + background sync:
//   - Keeps CTimer::m_UserPause = 0 so CWorld / SA-MP CNetGame::Process keep
//     running while ESC is open (no AFK hourglass, live moving 3D world).
//   - Keeps WinMain calling Idle() when Alt-Tabbed / minimized without touching
//     0x748054 (preserving Borderless.asi's signature check), throttling to
//     ~35 FPS when unfocused so GPU usage stays near zero.
//   - Draws a sleek translucent backdrop over the live 3D scene instead of the
//     opaque black screen + static artwork (except on MENUPAGE_MAP = 5).
//   - Hides native GTA HUD while ESC is open, locks pad/camera input while in
//     ESC or unfocused, and cleanly mutes GTA + SA-MP BASS audio when inactive.
// ----------------------------------------------------------------------------
static void* g_origFrontEndProcess   = nullptr;
static void* g_origCTextGet          = nullptr;
static void* g_origProcessMenuOption = nullptr;

// Custom ESC Pause Menu ("Settings moduri.ro", removes useless Brief/Stats/Start New Game)
#pragma pack(push, 1)
struct GtaMenuEntry
{
    uint8_t  action;
    char     gxtKey[8];
    uint8_t  saveSlot;
    int8_t   targetMenu;
    uint8_t  pad;
    uint16_t x;
    uint16_t y;
    uint8_t  align;
    uint8_t  padEnd;
};
static_assert(sizeof(GtaMenuEntry) == 18, "GtaMenuEntry size mismatch");

struct GtaMenuScreen
{
    char         screenName[8];
    int8_t       previousPage;
    int8_t       parentEntry;
    GtaMenuEntry entries[12];
};
static_assert(sizeof(GtaMenuScreen) == 0xE2, "GtaMenuScreen size mismatch");
#pragma pack(pop)

static constexpr uint8_t kMenuActionModuriSettings = 99;
static bool  g_bCustomEscApplied      = false;
static bool  g_bPendingOpenModuriMenu = false;
static DWORD g_pendingOpenModuriTick  = 0;

struct ModuriOpenEntry
{
    const char* dllName;
    const char* procName;
};

static const ModuriOpenEntry kModuriOpenOrder[] = {
    { "ModManager.asi",        "Moduri_OpenModManagerSettings" },
    { "CardHUD.asi",           "Moduri_OpenHudSettings" },
    { "DefinitiveMinimap.asi", "Moduri_OpenMinimapSettings" },
    { "Speedometer.asi",       "Moduri_OpenSpeedoSettings" },
    { "MapaPeM.asi",           "Moduri_OpenMapSettings" },
    { "Dialogs.asi",           "Moduri_OpenDialogsSettings" },
    { "EnhancedGrass.asi",     "Moduri_OpenGrassSettings" },
    { "PoliceLights.asi",      "Moduri_OpenPoliceLightsSettings" },
    { "Neon.asi",              "Moduri_OpenNeonSettings" },
    { "Borderless.asi",        "Moduri_OpenBorderlessSettings" },
};

static bool HasAnyModuriSettingsHub()
{
    for (const auto& entry : kModuriOpenOrder)
    {
        HMODULE h = GetModuleHandleA(entry.dllName);
        if (h && GetProcAddress(h, entry.procName))
            return true;
    }
    return false;
}

static bool OpenModuriSettingsHub()
{
    using OpenFn = void(__cdecl*)(float, float);
    for (const auto& entry : kModuriOpenOrder)
    {
        HMODULE h = GetModuleHandleA(entry.dllName);
        if (!h) continue;
        OpenFn fn = nullptr;
        if (_stricmp(entry.dllName, "ModManager.asi") == 0)
            fn = reinterpret_cast<OpenFn>(GetProcAddress(h, "Moduri_ResumeSettings"));
        if (!fn)
            fn = reinterpret_cast<OpenFn>(GetProcAddress(h, entry.procName));
        if (fn)
        {
            fn(-1.0f, -1.0f);
            return true;
        }
    }
    return false;
}

static GtaMenuScreen* GetActiveMenuScreens()
{
    // Read live aScreens base pointer from CMenuManager::DrawStandardMenu
    // (0x00579566: 8A 91 <disp32> = mov dl, [ecx + aScreens]).
    // ModLoader relocates aScreens to a heap copy and patches this disp32!
    const uint8_t* insn = reinterpret_cast<const uint8_t*>(0x00579566);
    if (insn[0] == 0x8A && insn[1] == 0x91)
    {
        uintptr_t ptr = *reinterpret_cast<const uintptr_t*>(0x00579568);
        if (IsLikelyUserPtr(reinterpret_cast<const void*>(ptr)))
            return reinterpret_cast<GtaMenuScreen*>(ptr);
    }
    return reinterpret_cast<GtaMenuScreen*>(0x008CE008);
}

static const char* __fastcall Hook_CText_Get(void* thisPtr, void* /*edx*/, const char* key);
static void __fastcall Hook_ProcessMenuOptions(void* thisPtr, void* /*edx*/, char input, char* exit, char enter);

static void ApplyCustomEscPauseMenuOnce()
{
    if (!g_bCustomEscMenu || g_bCustomEscApplied)
        return;

    // Wait until game is loaded (guarantees samp.dll & ModLoader startup patches are finished)
    if (*reinterpret_cast<uint8_t*>(0x00BA6831) != 0)
        return;

    GtaMenuScreen* screens = GetActiveMenuScreens();
    GtaMenuScreen& pause   = screens[41]; // MENUPAGE_PAUSE_MENU

    DWORD oldProt = 0;
    if (!VirtualProtect(screens, sizeof(GtaMenuScreen) * 42, PAGE_READWRITE, &oldProt))
        return;

    memset(pause.entries, 0, sizeof(pause.entries));

    auto setEntry = [&](int idx, uint8_t action, const char* gxt, int8_t target, uint16_t x, uint16_t y)
    {
        GtaMenuEntry& e = pause.entries[idx];
        e.action     = action;
        strncpy(e.gxtKey, gxt, 7);
        e.gxtKey[7]  = '\0';
        e.saveSlot   = 11; // MENUENTRY_BUTTON
        e.targetMenu = target;
        e.pad        = 0;
        e.x          = x;
        e.y          = y;
        e.align      = 3; // center
        e.padEnd     = 0;
    };

    const bool hasHub = HasAnyModuriSettingsHub();
    int idx = 0;
    setEntry(idx++, 54, "FEP_RES",  0, 320, 155); // Resume
    setEntry(idx++,  5, "FEH_MAP",  5,   0,   0); // Map
    setEntry(idx++,  5, "FEP_OPT", 33,   0,   0); // Options
    if (hasHub)
        setEntry(idx++, kMenuActionModuriSettings, "MOD_SET", 0, 0, 0); // Settings moduri.ro
    const int quitIdx = idx;
    setEntry(idx++,  5, "FEP_QUI", 35,   0,   0); // Quit Game

    // Update parentEntry indices on sub-pages so pressing Back highlights the right row
    screens[5].parentEntry  = 1;                      // MENUPAGE_MAP -> Map
    screens[33].parentEntry = 2;                      // MENUPAGE_OPTIONS -> Options
    screens[35].parentEntry = static_cast<int8_t>(quitIdx); // MENUPAGE_EXIT -> Quit Game

    VirtualProtect(screens, sizeof(GtaMenuScreen) * 42, oldProt, &oldProt);

    // Hook DrawStandardMenu's CText::Get call site (0x00579D73) AND ProcessMenuOptions (0x0057B66F)
    // AFTER ModLoader has finished loading so we chain cleanly on top of std.text.dll / modloader!
    if (!g_origCTextGet)
    {
        if (PatchRel32Call(reinterpret_cast<void*>(0x00579D73), &Hook_CText_Get, &g_origCTextGet))
            Log("[SampFixes] CustomEscMenu: hooked DrawStandardMenu CText::Get at 0x00579D73 (orig=%p).\n", g_origCTextGet);
    }
    if (!g_origProcessMenuOption)
    {
        if (PatchRel32Call(reinterpret_cast<void*>(0x0057B66F), &Hook_ProcessMenuOptions, &g_origProcessMenuOption))
            Log("[SampFixes] CustomEscMenu: hooked ProcessMenuOptions at 0x0057B66F (orig=%p).\n", g_origProcessMenuOption);
    }

    // Force GetNumberOfMenuOptions() cache refresh
    *reinterpret_cast<int32_t*>(0x008CDFF0) = -1;
    g_bCustomEscApplied = true;
    Log("[SampFixes] CustomEscMenu applied @ %p (%d entries, moduriHub=%d).\n",
        screens, idx, hasHub ? 1 : 0);
}

static void* g_origDrawFrontEnd = nullptr;
static DWORD g_aaToastUntilTick = 0;
static bool  g_aaWasOnAA        = false;

static void RenderAaLockedToast(IDirect3DDevice9* pDev)
{
    if (!pDev) return;

    struct ToastColorVtx { float x, y, z, rhw; D3DCOLOR color; };
    struct ToastTexVtx   { float x, y, z, rhw; D3DCOLOR color; float u, v; };

    static IDirect3DDevice9*  s_cachedDev  = nullptr;
    static IDirect3DTexture9* s_pToastTex  = nullptr;
    static int                s_texW       = 0;
    static int                s_texH       = 0;
    static int                s_builtScale = 0;

    D3DVIEWPORT9 vp = {};
    if (FAILED(pDev->GetViewport(&vp)) || vp.Width == 0 || vp.Height == 0)
        return;

    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float uiScale = std::clamp(screenH / 1080.0f, 0.70f, 2.50f);
    const int   fontPx  = (std::max)(12, static_cast<int>(16.0f * uiScale + 0.5f));

    if (s_cachedDev != pDev)
    {
        if (s_pToastTex) { s_pToastTex->Release(); s_pToastTex = nullptr; }
        s_cachedDev = pDev;
        s_builtScale = 0;
    }

    if (!s_pToastTex || s_builtScale != fontPx)
    {
        if (s_pToastTex) { s_pToastTex->Release(); s_pToastTex = nullptr; }
        s_texW = 0; s_texH = 0;

        static const char* kMsg = "Anti-Aliasing stays OFF with Proper Shaders (SMAA is used instead)";
        HDC hdc = CreateCompatibleDC(nullptr);
        if (!hdc) return;
        HFONT hFont = CreateFontA(
            -fontPx, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
        if (!hFont) { DeleteDC(hdc); return; }

        HGDIOBJ oldFont = SelectObject(hdc, hFont);
        RECT rcMeas = { 0, 0, 0, 0 };
        DrawTextA(hdc, kMsg, -1, &rcMeas, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        const int pad = 4;
        const int tw = (std::max)(1L, rcMeas.right - rcMeas.left) + pad * 2;
        const int th = (std::max)(1L, rcMeas.bottom - rcMeas.top) + pad * 2;

        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = tw;
        bmi.bmiHeader.biHeight = -th;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* pBits = nullptr;
        HBITMAP hBmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
        if (hBmp && pBits)
        {
            HGDIOBJ oldBmp = SelectObject(hdc, hBmp);
            memset(pBits, 0, static_cast<size_t>(tw) * static_cast<size_t>(th) * 4);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(255, 255, 255));
            RECT rcDraw = { pad, pad, tw, th };
            DrawTextA(hdc, kMsg, -1, &rcDraw, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
            GdiFlush();

            IDirect3DTexture9* pNewTex = nullptr;
            if (SUCCEEDED(pDev->CreateTexture(static_cast<UINT>(tw), static_cast<UINT>(th), 1, 0,
                                              D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pNewTex, nullptr)) && pNewTex)
            {
                D3DLOCKED_RECT lr = {};
                if (SUCCEEDED(pNewTex->LockRect(0, &lr, nullptr, 0)))
                {
                    const BYTE* src = static_cast<const BYTE*>(pBits);
                    BYTE* dstBase = static_cast<BYTE*>(lr.pBits);
                    for (int y = 0; y < th; ++y)
                    {
                        DWORD* dstRow = reinterpret_cast<DWORD*>(dstBase + y * lr.Pitch);
                        for (int x = 0; x < tw; ++x)
                        {
                            const DWORD a = src[(y * tw + x) * 4 + 1];
                            dstRow[x] = (a << 24) | 0x00E8E8F0u;
                        }
                    }
                    pNewTex->UnlockRect(0);
                    s_pToastTex  = pNewTex;
                    s_texW       = tw;
                    s_texH       = th;
                    s_builtScale = fontPx;
                }
                else
                {
                    pNewTex->Release();
                }
            }
            SelectObject(hdc, oldBmp);
        }
        if (hBmp) DeleteObject(hBmp);
        SelectObject(hdc, oldFont);
        DeleteObject(hFont);
        DeleteDC(hdc);
    }

    if (!s_pToastTex || s_texW <= 0 || s_texH <= 0)
        return;

    IDirect3DStateBlock9* pSB = nullptr;
    if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &pSB)) || !pSB)
        return;
    pSB->Capture();

    pDev->SetVertexShader(nullptr);
    pDev->SetPixelShader(nullptr);
    pDev->SetTexture(0, nullptr);
    pDev->SetTexture(1, nullptr);
    pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ZENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0Fu);

    const float padX   = 18.0f * uiScale;
    const float toastW = (std::max)(120.0f * uiScale, static_cast<float>(s_texW) + padX * 2.0f);
    const float toastH = (std::max)(34.0f * uiScale, static_cast<float>(s_texH) + 10.0f * uiScale);
    const float toastX = (screenW - toastW) * 0.5f;
    const float toastY = screenH - 60.0f * uiScale;

    const D3DCOLOR colBg     = D3DCOLOR_ARGB(242, 21, 21, 31);   // COL_BTN_HOV (#15151F)
    const D3DCOLOR colBorder = D3DCOLOR_ARGB(255, 139, 92, 246); // COL_PURPLE (#8B5CF6)

    // 1px purple border box + inner dark fill
    const ToastColorVtx borderQuad[4] = {
        { toastX - 0.5f,          toastY - 0.5f,          0.0f, 1.0f, colBorder },
        { toastX + toastW - 0.5f, toastY - 0.5f,          0.0f, 1.0f, colBorder },
        { toastX - 0.5f,          toastY + toastH - 0.5f, 0.0f, 1.0f, colBorder },
        { toastX + toastW - 0.5f, toastY + toastH - 0.5f, 0.0f, 1.0f, colBorder }
    };
    const ToastColorVtx fillQuad[4] = {
        { toastX + 1.0f - 0.5f,          toastY + 1.0f - 0.5f,          0.0f, 1.0f, colBg },
        { toastX + toastW - 1.0f - 0.5f, toastY + 1.0f - 0.5f,          0.0f, 1.0f, colBg },
        { toastX + 1.0f - 0.5f,          toastY + toastH - 1.0f - 0.5f, 0.0f, 1.0f, colBg },
        { toastX + toastW - 1.0f - 0.5f, toastY + toastH - 1.0f - 0.5f, 0.0f, 1.0f, colBg }
    };

    pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, borderQuad, sizeof(ToastColorVtx));
    pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, fillQuad, sizeof(ToastColorVtx));

    const float tx = toastX + (toastW - static_cast<float>(s_texW)) * 0.5f - 0.5f;
    const float ty = toastY + (toastH - static_cast<float>(s_texH)) * 0.5f - 0.5f;
    const ToastTexVtx texQuad[4] = {
        { tx,                           ty,                           0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f },
        { tx + static_cast<float>(s_texW), ty,                           0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 0.0f },
        { tx,                           ty + static_cast<float>(s_texH), 0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 1.0f },
        { tx + static_cast<float>(s_texW), ty + static_cast<float>(s_texH), 0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 1.0f }
    };
    pDev->SetTexture(0, s_pToastTex);
    pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    pDev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    pDev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    pDev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    pDev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, texQuad, sizeof(ToastTexVtx));

    pSB->Apply();
    pSB->Release();
    InvalidateRwD3D9ShaderCache();
}

static void __fastcall Hook_DrawFrontEnd(void* thisPtr, void* /*edx*/)
{
    if (g_origDrawFrontEnd)
        reinterpret_cast<void(__thiscall*)(void*)>(g_origDrawFrontEnd)(thisPtr);

    __try
    {
        if (!thisPtr || !IsProperShadersDepthBufferActive())
            return;

        const uint8_t* menu = reinterpret_cast<const uint8_t*>(thisPtr);
        const int8_t  page     = *reinterpret_cast<const int8_t*>(menu + 0x15D);
        const int32_t entryIdx = *reinterpret_cast<const int32_t*>(menu + 0x54);

        bool onAA = false;
        if (page >= 0 && page < 42 && entryIdx >= 0 && entryIdx < 12)
        {
            const GtaMenuScreen* screens = GetActiveMenuScreens();
            // Action 44 (FED_AAS on Page 27 FEH_DIS) = Display Setup -> Anti-Aliasing
            onAA = (screens[page].entries[entryIdx].action == 44);
        }

        const DWORD now = GetTickCount();
        static bool s_prevActionDown = false;
        const bool actionDown = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RETURN) |
                                  GetAsyncKeyState(VK_LEFT) | GetAsyncKeyState(VK_RIGHT)) & 0x8000) != 0;
        const bool actionPressed = actionDown && !s_prevActionDown;
        s_prevActionDown = actionDown;

        if (onAA && (!g_aaWasOnAA || actionPressed))
            g_aaToastUntilTick = now + 3500u;
        g_aaWasOnAA = onAA;

        if (g_aaToastUntilTick != 0)
        {
            if (static_cast<int32_t>(g_aaToastUntilTick - now) > 0)
            {
                IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
                if (pDev && IsLikelyUserPtr(pDev))
                    RenderAaLockedToast(pDev);
            }
            else
            {
                g_aaToastUntilTick = 0;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static const char* __fastcall Hook_CText_Get(void* thisPtr, void* /*edx*/, const char* key)
{
    if (key && key[0] == 'M' && strcmp(key, "MOD_SET") == 0)
        return "Mod Settings";

    using TextGetFn = const char* (__thiscall*)(void*, const char*);
    return reinterpret_cast<TextGetFn>(g_origCTextGet)(thisPtr, key);
}

static void __fastcall Hook_ProcessMenuOptions(void* thisPtr, void* /*edx*/, char input, char* exit, char enter)
{
    if (g_bCustomEscMenu && enter != 0 && thisPtr)
    {
        const int8_t  page     = *reinterpret_cast<int8_t*>(reinterpret_cast<uint8_t*>(thisPtr) + 0x15D);
        const int32_t entryIdx = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(thisPtr) + 0x54);
        if (page == 41 && entryIdx >= 0 && entryIdx < 12)
        {
            const GtaMenuScreen* screens = GetActiveMenuScreens();
            if (screens[41].entries[entryIdx].action == kMenuActionModuriSettings)
            {
                // Request clean ESC shutdown, then open MODURI.RO settings hub on next tick
                *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(thisPtr) + 0x32) = 1;
                g_bPendingOpenModuriMenu = true;
                g_pendingOpenModuriTick  = GetTickCount();
                return;
            }
        }
    }

    if (g_origProcessMenuOption)
    {
        using ProcOptFn = void(__thiscall*)(void*, char, char*, char);
        reinterpret_cast<ProcOptFn>(g_origProcessMenuOption)(thisPtr, input, exit, enter);
    }
}

// Camera Zoom Persistence (TheCamera.m_nPedZoom 0x00B6F0F0, m_nCarZoom 0x00B6F0DC)
static bool     g_bCameraZoomApplied    = false;
static DWORD    g_cameraPedReadyTick    = 0;
static DWORD    g_lastCameraPollTick    = 0;
static uint32_t g_lastObservedPedZoom   = 0xFFFFFFFFu;
static uint32_t g_lastObservedCarZoom   = 0xFFFFFFFFu;

static void UpdateRememberCameraZoom()
{
    if (!g_bRememberCameraZoom)
        return;

    using FindPlayerPedFn = void* (__cdecl*)(int);
    const bool gameLoaded = (*reinterpret_cast<uint8_t*>(0x00BA6831) == 0);
    void* ped = gameLoaded ? reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0) : nullptr;
    if (!ped)
    {
        // Disconnected or loading: arm re-apply on next spawn
        if (g_bCameraZoomApplied)
        {
            if (g_lastObservedPedZoom <= 3u) g_nSavedPedZoom = static_cast<int>(g_lastObservedPedZoom);
            if (g_lastObservedCarZoom <= 5u) g_nSavedCarZoom = static_cast<int>(g_lastObservedCarZoom);
        }
        g_bCameraZoomApplied = false;
        g_cameraPedReadyTick = 0;
        return;
    }

    const DWORD now = GetTickCount();
    uint32_t* pCarZoom = reinterpret_cast<uint32_t*>(0x00B6F0DC);
    uint32_t* pPedZoom = reinterpret_cast<uint32_t*>(0x00B6F0F0);

    if (!g_bCameraZoomApplied)
    {
        if (g_cameraPedReadyTick == 0)
        {
            g_cameraPedReadyTick = now;
            return;
        }
        // Wait briefly for SA-MP spawn/camera init so our restored zoom sticks
        if (now - g_cameraPedReadyTick < 800)
            return;

        if (g_nSavedPedZoom >= 0 && g_nSavedPedZoom <= 3)
            *pPedZoom = static_cast<uint32_t>(g_nSavedPedZoom);
        if (g_nSavedCarZoom >= 0 && g_nSavedCarZoom <= 5)
            *pCarZoom = static_cast<uint32_t>(g_nSavedCarZoom);

        g_lastObservedPedZoom = *pPedZoom;
        g_lastObservedCarZoom = *pCarZoom;
        g_bCameraZoomApplied  = true;
        g_lastCameraPollTick  = now;
        Log("[SampFixes] CameraZoom restored: Ped=%u Car=%u\n", g_lastObservedPedZoom, g_lastObservedCarZoom);
        return;
    }

    if (now - g_lastCameraPollTick < 400)
        return;
    g_lastCameraPollTick = now;

    const uint32_t curPed = *pPedZoom;
    const uint32_t curCar = *pCarZoom;
    char valBuf[16];

    if (curPed <= 3u && curPed != g_lastObservedPedZoom)
    {
        g_lastObservedPedZoom = curPed;
        g_nSavedPedZoom       = static_cast<int>(curPed);
        snprintf(valBuf, sizeof(valBuf), "%u", curPed);
        WritePrivateProfileStringA("CameraFix", "PedCameraZoom", valBuf, g_iniPath);
        Log("[SampFixes] CameraZoom saved: Ped=%u\n", curPed);
    }
    if (curCar <= 5u && curCar != g_lastObservedCarZoom)
    {
        g_lastObservedCarZoom = curCar;
        g_nSavedCarZoom       = static_cast<int>(curCar);
        snprintf(valBuf, sizeof(valBuf), "%u", curCar);
        WritePrivateProfileStringA("CameraFix", "CarCameraZoom", valBuf, g_iniPath);
        Log("[SampFixes] CameraZoom saved: Car=%u\n", curCar);
    }
}

// ----------------------------------------------------------------------------
// Built-in /recon [seconds] & Smart Disconnect Helper (SA-MP 0.3.7-R1)
// Inspired by Shad0w's samp-recon; adds:
//   - /recon [0..120] instant reconnect without closing the game (default 3s)
//   - 1-time safe auto-retry (6s) on "CONNECTION REJECTED: Unacceptable NickName"
//     (handles ghost session after fast reconnect/crash; never loops)
//   - Throttled chat tip on "The server didn't respond" / "Server closed" / "Lost connection"
// ----------------------------------------------------------------------------
static uint8_t*       g_pSampBaseRecon       = nullptr;
static void*          g_origChatAddEntry     = nullptr;
static volatile LONG  g_reconRejoinAt        = 0;
static int            g_reconAutoRetryCount  = 0;
static DWORD          g_reconLastHintTick    = 0;
static bool           g_bInChatAddEntryHook  = false;
static bool           g_bReconInstalled      = false;

static void ReconPrintChat(const char* text)
{
    if (!g_pSampBaseRecon || !text)
        return;
    __try {
        void* chat = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0E4);
        if (!chat) return;
        typedef void(__thiscall* AddEntryFn)(void*, int, const char*, const char*, DWORD, DWORD);
        AddEntryFn fn = reinterpret_cast<AddEntryFn>(
            g_origChatAddEntry ? g_origChatAddEntry : (g_pSampBaseRecon + 0x64010));
        fn(chat, 8, text, nullptr, 0xFFE8E8F0, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void TriggerReconWithDelay(DWORD delayMs, const char* customMsg)
{
    if (!g_pSampBaseRecon)
        return;
    __try {
        void* ng = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0F8); // CNetGame*
        if (!ng || !IsLikelyUserPtr(ng))
            return;

        typedef void(__thiscall* RestartGameFn)(void*);
        typedef void(__thiscall* RakDisconnectFn)(void*, unsigned int, unsigned char);

        reinterpret_cast<RestartGameFn>(g_pSampBaseRecon + 0xA060)(ng); // CNetGame::ShutdownForRestart
        void** rak = *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ng) + 0x3C9);
        if (rak && IsLikelyUserPtr(rak))
        {
            void** vtbl = *reinterpret_cast<void***>(rak);
            if (vtbl && IsLikelyUserPtr(vtbl))
                reinterpret_cast<RakDisconnectFn>(vtbl[2])(rak, 500, 0);
        }

        if (customMsg && customMsg[0])
        {
            ReconPrintChat(customMsg);
        }
        else
        {
            char msg[96];
            unsigned sec = static_cast<unsigned>(delayMs / 1000u);
            snprintf(msg, sizeof(msg), "{A78BFA}[moduri.ro]{E8E8F0} Reconnecting in %u second%s...",
                sec, (sec == 1u) ? "" : "s");
            ReconPrintChat(msg);
        }

        DWORD at = GetTickCount() + delayMs;
        if (at == 0) at = 1;
        InterlockedExchange(&g_reconRejoinAt, static_cast<LONG>(at));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void __cdecl Cmd_Recon(const char* params)
{
    DWORD delayMs = 3000;
    if (params)
    {
        DWORD n = 0;
        int digits = 0;
        while (*params == ' ') ++params;
        while (*params >= '0' && *params <= '9' && digits < 4)
        {
            n = n * 10u + static_cast<DWORD>(*params++ - '0');
            ++digits;
        }
        if (digits > 0)
        {
            if (n > 120u) n = 120u;
            delayMs = n * 1000u;
        }
    }
    g_reconAutoRetryCount = 0;
    TriggerReconWithDelay(delayMs, nullptr);
}

static void __fastcall Hook_CChat_AddEntry(
    void* self, void* /*edx*/, int type, const char* text, const char* prefix, DWORD color, DWORD prefixColor)
{
    typedef void(__thiscall* AddEntryFn)(void*, int, const char*, const char*, DWORD, DWORD);
    if (g_origChatAddEntry)
        reinterpret_cast<AddEntryFn>(g_origChatAddEntry)(self, type, text, prefix, color, prefixColor);

    if (!g_bEnableRecon || g_bInChatAddEntryHook || !text || !text[0])
        return;

    g_bInChatAddEntryHook = true;
    __try {
        if (strstr(text, "Connected to ") != nullptr)
        {
            // Successfully joined server — re-arm single auto-retry for future ghost sessions
            g_reconAutoRetryCount = 0;
        }
        else if (strstr(text, "CONNECTION REJECTED: Unacceptable NickName") != nullptr)
        {
            if (g_reconAutoRetryCount < 1 && g_reconRejoinAt == 0)
            {
                ++g_reconAutoRetryCount;
                DWORD at = GetTickCount() + 6000u;
                if (at == 0) at = 1;
                InterlockedExchange(&g_reconRejoinAt, static_cast<LONG>(at));
                ReconPrintChat("{A78BFA}[moduri.ro]{E8E8F0} Ghost session detected - auto-reconnecting in 6s... (use {A78BFA}/recon{E8E8F0} anytime)");
            }
        }
        else if (strstr(text, "The server didn't respond.") != nullptr ||
                 strstr(text, "Server closed the connection.") != nullptr ||
                 strstr(text, "Lost connection to the server.") != nullptr)
        {
            const DWORD now = GetTickCount();
            if (g_reconLastHintTick == 0 || (now - g_reconLastHintTick) >= 30000u)
            {
                g_reconLastHintTick = now;
                ReconPrintChat("{A78BFA}[moduri.ro]{E8E8F0} Tip: use {A78BFA}/recon{E8E8F0} to reconnect faster without restarting the game.");
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_bInChatAddEntryHook = false;
}

static void UpdateReconTimer()
{
    if (!g_bReconInstalled || !g_pSampBaseRecon)
        return;

    LONG at = g_reconRejoinAt;
    if (at != 0 && static_cast<LONG>(GetTickCount() - static_cast<DWORD>(at)) >= 0)
    {
        InterlockedExchange(&g_reconRejoinAt, 0);
        __try {
            void* ng = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0F8);
            if (ng && IsLikelyUserPtr(ng))
                *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ng) + 0x3BD) = 9; // GAMESTATE_WAIT_CONNECT
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

static void InstallReconFeature(HMODULE hSamp)
{
    if (!g_bEnableRecon || !hSamp || g_bReconInstalled)
        return;

    const uint8_t* base = reinterpret_cast<const uint8_t*>(hSamp);
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    if (nt->OptionalHeader.AddressOfEntryPoint != 0x31DF13u)
        return; // 0.3.7-R1 only

    g_pSampBaseRecon = reinterpret_cast<uint8_t*>(hSamp);

    // Wait briefly until SA-MP initializes CNetGame & CInput
    void* input = nullptr;
    for (int i = 0; i < 120 && !g_bShuttingDown; ++i)
    {
        void* ng = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0F8);
        input    = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0E8);
        if (ng && input)
            break;
        Sleep(100);
    }
    if (!input || g_bShuttingDown)
        return;

    typedef void(__cdecl* CmdProc)(const char*);
    typedef void(__thiscall* AddCommandFn)(void*, const char*, CmdProc);
    reinterpret_cast<AddCommandFn>(g_pSampBaseRecon + 0x65AD0)(input, "recon", &Cmd_Recon);

    InstallJumpHook(g_pSampBaseRecon + 0x64010, &Hook_CChat_AddEntry, &g_origChatAddEntry, 5);
    g_bReconInstalled = true;
    Log("[SampFixes] Built-in /recon + smart disconnect helper installed (SA-MP 0.3.7-R1).\n");
}

static int __fastcall Hook_FrontEndProcess(void* thisPtr, void* /*edx*/)
{
    bool suppressEsc = false;
    if (HMODULE hMM = GetModuleHandleA("ModManager.asi"))
    {
        using SuppressFn = bool(__cdecl*)();
        if (auto fn = reinterpret_cast<SuppressFn>(GetProcAddress(hMM, "Moduri_ShouldSuppressEscPause")))
            suppressEsc = fn();
    }
    const bool wasMenuInactive = (*reinterpret_cast<const uint8_t*>(0x00BA67A4) == 0);
    if (suppressEsc && wasMenuInactive)
    {
        *reinterpret_cast<int16_t*>(0x00B72CA0) = 0;        // CPad ESC key
        *reinterpret_cast<uint8_t*>(0x00BA6748 + 0x33) = 0; // m_bActivateMenuNextFrame
    }

    int ret = 0;
    if (g_origFrontEndProcess)
    {
        using ProcessFn = int(__thiscall*)(void*);
        ret = reinterpret_cast<ProcessFn>(g_origFrontEndProcess)(thisPtr);
    }

    if (suppressEsc && wasMenuInactive && *reinterpret_cast<uint8_t*>(0x00BA67A4) != 0)
    {
        *reinterpret_cast<uint8_t*>(0x00BA67A4) = 0;
        *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;
    }

    ApplyCustomEscPauseMenuOnce();

    if (*reinterpret_cast<uint8_t*>(0x00BA67A4) == 0)
    {
        g_aaToastUntilTick = 0;
        g_aaWasOnAA = false;
    }

    if (g_bPendingOpenModuriMenu && *reinterpret_cast<uint8_t*>(0x00BA67A4) == 0)
    {
        const DWORD now = GetTickCount();
        const bool lmbStillDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (now - g_pendingOpenModuriTick >= 60 && !lmbStillDown)
        {
            g_bPendingOpenModuriMenu = false;
            OpenModuriSettingsHub();
        }
    }

    UpdateRememberCameraZoom();
    UpdateReconTimer();

    // Car Speed FPS Fix (Junior_Djjr): scales gHandlingDataMgr wheel drag (+4) by CTimer::ms_fTimeStep / 1.66666f
    // so vehicles don't decelerate overly fast at >30 FPS (zero water/swimming side-effects).
    if (g_bCarSpeedFpsFix)
    {
        __try {
            uintptr_t handlingBase = *reinterpret_cast<const uintptr_t*>(0x005B7273);
            if (handlingBase >= 0x10000u && handlingBase <= 0x7FFF0000u)
            {
                const float timeStep = *reinterpret_cast<const float*>(0x00B7CB5C); // CTimer::ms_fTimeStep
                const float ratio = std::clamp(timeStep / 1.66666f, 0.15f, 1.5f);
                *reinterpret_cast<float*>(handlingBase + 4u) = 0.9f * ratio;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // Native Infinite Run (CWorld::Players[0].m_bDoesNotGetTired @ 0x00B7CEE4):
    // disables sprint stamina drain without changing run speed at all.
    if (g_bInfiniteRun)
    {
        *reinterpret_cast<uint8_t*>(0x00B7CEE4) = 1;
    }

    return ret;
}

static WNDPROC g_origMapZoomWndProc = nullptr;
static HWND    g_mapZoomHwnd        = nullptr;

static LRESULT CALLBACK Hook_MapZoomWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (g_bMapZoomFix && msg == WM_MOUSEWHEEL)
    {
        __try {
            // FrontEndMenuManager: m_bMenuActive @ 0x00BA67A4, m_nCurrentMenuPage @ 0x00BA68A5 (5 = MAP), m_fMapZoom @ 0x00BA67AC
            if (*reinterpret_cast<const uint8_t*>(0x00BA67A4) != 0 &&
                *reinterpret_cast<const int8_t*>(0x00BA68A5) == 5)
            {
                const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                if (delta != 0)
                {
                    float& zoom = *reinterpret_cast<float*>(0x00BA67AC);
                    const float steps = static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA);
                    zoom = std::clamp(zoom + steps * 65.0f, 300.0f, 1100.0f);
                    return 0;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (g_origMapZoomWndProc)
        return CallWindowProcA(g_origMapZoomWndProc, hWnd, msg, wParam, lParam);
    return DefWindowProcA(hWnd, msg, wParam, lParam);
}

static void EnsureMapZoomWndProcHook()
{
    if (!g_bMapZoomFix || g_origMapZoomWndProc)
        return;
    HWND hWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if (!hWnd || !IsWindow(hWnd))
        return;
    WNDPROC cur = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(hWnd, GWLP_WNDPROC));
    if (cur && cur != Hook_MapZoomWndProc)
    {
        g_origMapZoomWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Hook_MapZoomWndProc)));
        g_mapZoomHwnd = hWnd;
        Log("[SampFixes] Installed ESC Map zoom WndProc hook (hwnd=%p).\n", hWnd);
    }
}

static void InstallPauseAndAntiAfkFixes()
{
    // Show a clean bottom toast popup in the ESC menu when hovering/clicking Anti-Aliasing
    // while Proper Shaders' depth buffer locks MSAA OFF.
    if (!g_origDrawFrontEnd &&
        PatchRel32Call(reinterpret_cast<void*>(0x0053EB8C), &Hook_DrawFrontEnd, &g_origDrawFrontEnd))
    {
        Log("[SampFixes] Hooked CMenuManager::DrawFrontEnd at 0x0053EB8C (orig=%p).\n", g_origDrawFrontEnd);
    }

    if (!g_bRememberCameraZoom && !g_bCustomEscMenu && !g_bEnableRecon && !g_bCarSpeedFpsFix && !g_bInfiniteRun)
        return;

    // Hook FrontEndMenuManager.Process() call inside CGame::Process (0x0053BF44)
    // (chains cleanly with FakeESC.asi when both are installed)
    if (PatchRel32Call(reinterpret_cast<void*>(0x0053BF44), &Hook_FrontEndProcess, &g_origFrontEndProcess))
        Log("[SampFixes] Hooked FrontEndMenuManager::Process at 0x0053BF44 (orig=%p).\n", g_origFrontEndProcess);
}

// ----------------------------------------------------------------------------
// Initialization Thread
// ----------------------------------------------------------------------------
static LPTOP_LEVEL_EXCEPTION_FILTER g_prevCrashFilter = nullptr;

static void FormatAddrModule(void* addr, char* outBuf, size_t outSize)
{
    char modName[MAX_PATH] = "unknown";
    uintptr_t rva = reinterpret_cast<uintptr_t>(addr);
    HMODULE hMod = nullptr;
    if (addr && GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(addr), &hMod) && hMod)
    {
        char full[MAX_PATH] = {};
        if (GetModuleFileNameA(hMod, full, MAX_PATH))
        {
            const char* base = strrchr(full, '\\');
            strncpy_s(modName, base ? (base + 1) : full, _TRUNCATE);
        }
        rva = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(hMod);
    }
    snprintf(outBuf, outSize, "%p (%s+0x%X)", addr, modName, static_cast<unsigned>(rva));
}

static LONG WINAPI SampFixesCrashLogger(EXCEPTION_POINTERS* ep)
{
    static volatile LONG s_inCrashLogger = 0;
    const bool isFirstCrash = (InterlockedCompareExchange(&s_inCrashLogger, 1, 0) == 0);
    if (isFirstCrash && ep && ep->ExceptionRecord)
    {
        // Also mirror to SampFixes.log if EnableLog=1
        LogExceptionContext("UNHANDLED_CRASH", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);

        // Always write a single compact crash report (overwritten each crash, ~2 KB max) to <GTA_Root>\moduri_crash.log
        char crashPath[MAX_PATH] = {};
        BuildGtaRootFilePath("moduri_crash.log", crashPath, sizeof(crashPath));

        FILE* f = fopen(crashPath, "w");
        if (f)
        {
            SYSTEMTIME st = {};
            GetLocalTime(&st);
            fprintf(f, "=== MODURI.RO Crash Report ===\n");
            fprintf(f, "Time: %04u-%02u-%02u %02u:%02u:%02u\n",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            HMODULE hSamp = GetModuleHandleA("samp.dll");
            fprintf(f, "SA-MP: %s\n", hSamp ? GetSampVersionName(hSamp) : "Not loaded");

            char addrStr[160] = {};
            FormatAddrModule(ep->ExceptionRecord->ExceptionAddress, addrStr, sizeof(addrStr));
            fprintf(f, "Exception: 0x%08X at %s\n", ep->ExceptionRecord->ExceptionCode, addrStr);

            if (ep->ContextRecord)
            {
                const CONTEXT* c = ep->ContextRecord;
                fprintf(f, "Regs: EAX=%08X EBX=%08X ECX=%08X EDX=%08X ESI=%08X EDI=%08X ESP=%08X EBP=%08X EIP=%08X\n",
                    c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Esp, c->Ebp, c->Eip);

                fprintf(f, "\nStack trace (code return addresses):\n");
                __try {
                    const uintptr_t* sp = reinterpret_cast<const uintptr_t*>(c->Esp);
                    int shown = 0;
                    for (int i = 0; i < 64 && shown < 12; ++i)
                    {
                        uintptr_t val = sp[i];
                        if (val < 0x10000u || val > 0x7FFF0000u)
                            continue;
                        HMODULE hm = nullptr;
                        if (GetModuleHandleExA(
                            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(val), &hm) && hm)
                        {
                            char frameStr[160] = {};
                            FormatAddrModule(reinterpret_cast<void*>(val), frameStr, sizeof(frameStr));
                            fprintf(f, "  [ESP+%02X] %s\n", i * 4, frameStr);
                            ++shown;
                        }
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER) {}
            }

            fprintf(f, "\nLoaded .asi modules:\n");
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
            if (snap != INVALID_HANDLE_VALUE)
            {
                MODULEENTRY32 me = {};
                me.dwSize = sizeof(me);
                if (Module32First(snap, &me))
                {
                    do {
                        const char* ext = strrchr(me.szModule, '.');
                        if (ext && _stricmp(ext, ".asi") == 0)
                            fprintf(f, "  %s (base=%p, size=0x%X)\n", me.szModule, me.modBaseAddr, me.modBaseSize);
                    } while (Module32Next(snap, &me));
                }
                CloseHandle(snap);
            }
            fclose(f);
        }
    }
    return (isFirstCrash && g_prevCrashFilter) ? g_prevCrashFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static void __cdecl SafeReleaseRwRenderTarget()
{
    __try {
        IUnknown* p = *reinterpret_cast<IUnknown**>(0x00C97C30);
        if (p && IsLikelyUserPtr(p))
            p->Release();
        else
            Log("[SampFixes] Guarded NULL g_pRenderTarget->Release() after failed D3D9 Reset\n");
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void __cdecl SafeReleaseRwDepthStencil()
{
    __try {
        IUnknown* p = *reinterpret_cast<IUnknown**>(0x00C97C2C);
        if (p && IsLikelyUserPtr(p))
            p->Release();
        else
            Log("[SampFixes] Guarded NULL g_pDepthStencil->Release() after failed D3D9 Reset\n");
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void* g_origBlendAnimation = nullptr;

// Code cave for the inline NULL-clump guard at 0x004D4636.
// Written as raw x86 machine code, allocated with VirtualAlloc(PAGE_EXECUTE_READWRITE).
static uint8_t* g_blendAnimCave = nullptr;

static bool InstallBlendAnimInlineGuard()
{
    // We patch 6 bytes starting at 0x004D4636:
    //   004D4636: A1 78 F8 B5 00     mov eax, [00B5F878h]   ; CAnimManager::ms_aAnimAssocGroups
    //   004D463B: 57                 push edi
    // Replaced with: JMP code_cave + NOP (6 bytes)
    // The crash is at 004D463C: mov edi, [eax+ecx] where ecx=clump=NULL.
    //
    // Code cave logic:
    //   test ecx, ecx
    //   jz   .return_null
    //   mov  eax, [00B5F878h]       ; replaced instruction 1
    //   push edi                     ; replaced instruction 2
    //   jmp  004D463C               ; continue original flow
    // .return_null:
    //   xor  eax, eax               ; return nullptr
    //   pop  esi                    ; match push esi at 004D4623
    //   pop  ebp                    ; match push ebp at 004D461E
    //   pop  ebx                    ; match push ebx at 004D461D
    //   add  esp, 14h               ; match sub esp,14h at 004D4610
    //   ret

    g_blendAnimCave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!g_blendAnimCave)
        return false;

    uint8_t* p = g_blendAnimCave;

    // test ecx, ecx
    *p++ = 0x85; *p++ = 0xC9;
    // jz .return_null (short jump, offset filled below)
    *p++ = 0x74;
    uint8_t* jzOffset = p; // patch target
    *p++ = 0x00; // placeholder

    // --- normal path: ecx != 0 ---
    // mov eax, [00B5F878h]
    *p++ = 0xA1;
    *reinterpret_cast<uint32_t*>(p) = 0x00B5F878u; p += 4;
    // push edi
    *p++ = 0x57;
    // jmp 004D463C (rel32)
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>(0x004D463C - (reinterpret_cast<uintptr_t>(p) + 4));
    p += 4;

    // --- .return_null ---
    *jzOffset = static_cast<uint8_t>(p - (jzOffset + 1)); // patch short jz
    // xor eax, eax
    *p++ = 0x33; *p++ = 0xC0;
    // pop esi
    *p++ = 0x5E;
    // pop ebp
    *p++ = 0x5D;
    // pop ebx
    *p++ = 0x5B;
    // add esp, 14h
    *p++ = 0x83; *p++ = 0xC4; *p++ = 0x14;
    // ret
    *p++ = 0xC3;

    FlushInstructionCache(GetCurrentProcess(), g_blendAnimCave, static_cast<SIZE_T>(p - g_blendAnimCave));

    // Patch 004D4636: 6 bytes (5-byte JMP + 1-byte NOP)
    uint8_t* site = reinterpret_cast<uint8_t*>(0x004D4636);
    DWORD oldProt = 0;
    if (!VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &oldProt))
        return false;

    site[0] = 0xE9; // JMP rel32
    *reinterpret_cast<int32_t*>(site + 1) =
        static_cast<int32_t>(reinterpret_cast<uint8_t*>(g_blendAnimCave) - (site + 5));
    site[5] = 0x90; // NOP (was: push edi)

    FlushInstructionCache(GetCurrentProcess(), site, 6);
    VirtualProtect(site, 6, oldProt, &oldProt);
    return true;
}

static void InstallD3D9ResetNullGuards()
{
    // Both RwD3D9RasterShowRaster (0x007F9A36/54) and _rwD3D9TestState (0x007F9B63/81)
    // blindly call g_pRenderTarget->Release() / g_pDepthStencil->Release() without checking
    // for NULL after a failed IDirect3DDevice9::Reset(), causing the notorious 0x007F9A3C crash.
    static const uint8_t kOrigRT[11] = { 0xA1, 0x30, 0x7C, 0xC9, 0x00, 0x50, 0x8B, 0x10, 0xFF, 0x52, 0x08 };
    static const uint8_t kOrigDS[11] = { 0xA1, 0x2C, 0x7C, 0xC9, 0x00, 0x50, 0x8B, 0x10, 0xFF, 0x52, 0x08 };

    auto patchCall11 = [](uintptr_t site, const uint8_t expected[11], void* targetFn) -> bool
    {
        uint8_t* p = reinterpret_cast<uint8_t*>(site);
        if (memcmp(p, expected, 11) != 0)
            return false;
        uint8_t repl[11] = { 0xE8, 0,0,0,0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
        int32_t disp = static_cast<int32_t>(reinterpret_cast<uint8_t*>(targetFn) - (p + 5));
        *reinterpret_cast<int32_t*>(repl + 1) = disp;
        return PatchBytesChecked(site, expected, repl, 11);
    };

    int patched = 0;
    if (patchCall11(0x007F9A36, kOrigRT, reinterpret_cast<void*>(&SafeReleaseRwRenderTarget))) ++patched;
    if (patchCall11(0x007F9A54, kOrigDS, reinterpret_cast<void*>(&SafeReleaseRwDepthStencil))) ++patched;
    if (patchCall11(0x007F9B63, kOrigRT, reinterpret_cast<void*>(&SafeReleaseRwRenderTarget))) ++patched;
    if (patchCall11(0x007F9B81, kOrigDS, reinterpret_cast<void*>(&SafeReleaseRwDepthStencil))) ++patched;
    if (patched > 0)
        Log("[SampFixes] Installed D3D9 Reset NULL-Release guards (%d/4 sites).\n", patched);

    // Guard CAnimManager::BlendAnimation crash at 0x004D463C (mov edi,[eax+ecx] with ecx=0)
    // Uses an inline code cave at 0x004D4636 that tests ECX (clump) before the dereference.
    // This is NOT an entry-point hook, so it works regardless of how many mods hook 0x004D4610.
    if (g_blendAnimCave)
        Log("[SampFixes] BlendAnimation inline NULL-guard active (cave=%p).\n", g_blendAnimCave);
    else
        Log("[SampFixes] WARNING: BlendAnimation inline guard was NOT installed!\n");
}

static void* g_origCPedRender = nullptr;

// ----------------------------------------------------------------------------
// Native Holstered Weapons on Back ("Arme pe spate")
// Renders the player's holstered primary rifle/shotgun/heavy/melee across the
// back (BONE_SPINE1) and holstered pistol/SMG at the hip directly via
// RenderWare RpClumpRender inside CPed::Render (0x005E7680).
//   - Zero CObject spawns, zero task overrides, zero SA-MP desync/anticheat risk.
//   - Works with custom weapon models & Proper Shaders lighting/shadows.
// ----------------------------------------------------------------------------
struct RwVec3Raw { float x, y, z; };
struct RwMatrixRaw
{
    RwVec3Raw right; uint32_t flags;
    RwVec3Raw up;    uint32_t pad1;
    RwVec3Raw at;    uint32_t pad2;
    RwVec3Raw pos;   uint32_t pad3;
};
static_assert(sizeof(RwMatrixRaw) == 0x40, "RwMatrixRaw size mismatch");

struct RpHAnimHierarchyRaw
{
    int32_t      flags;
    int32_t      numNodes;
    RwMatrixRaw* pMatrixArray;
};

static inline void MultiplyRwMatrix(const RwMatrixRaw& a, const RwMatrixRaw& b, RwMatrixRaw& out)
{
    // out = a * b (local a transformed by bone/world b)
    auto xformVec = [&](const RwVec3Raw& v) -> RwVec3Raw {
        return {
            v.x * b.right.x + v.y * b.up.x + v.z * b.at.x,
            v.x * b.right.y + v.y * b.up.y + v.z * b.at.y,
            v.x * b.right.z + v.y * b.up.z + v.z * b.at.z
        };
    };
    out.right = xformVec(a.right);
    out.up    = xformVec(a.up);
    out.at    = xformVec(a.at);
    RwVec3Raw p = xformVec(a.pos);
    out.pos   = { p.x + b.pos.x, p.y + b.pos.y, p.z + b.pos.z };
    out.flags = b.flags;
    out.pad1  = 0;
    out.pad2  = 0;
    out.pad3  = 0;
}

static bool IsPrimaryBackWeapon(uint32_t weapId)
{
    switch (weapId)
    {
    case 2: case 5: case 6: case 7: case 8:          // Golf, Bat, Shovel, Pool Cue, Katana
    case 25: case 27:                                 // Shotgun, Combat Shotgun
    case 30: case 31: case 33: case 34:               // AK-47, M4, Rifle, Sniper
    case 35: case 36: case 37: case 38:               // RPG, HS Rocket, Flamethrower, Minigun
        return true;
    default:
        return false;
    }
}

static bool IsSidearmHipWeapon(uint32_t weapId)
{
    switch (weapId)
    {
    case 22: case 23: case 24:                        // Colt 45, Silenced, Desert Eagle
    case 26: case 28: case 29: case 32:               // Sawn-Off, UZI, MP5, Tec-9
        return true;
    default:
        return false;
    }
}

static int PrimaryWeaponPriority(uint32_t weapId)
{
    if (weapId == 30 || weapId == 31) return 100;     // AK-47 / M4
    if (weapId == 34 || weapId == 33) return 90;      // Sniper / Country Rifle
    if (weapId == 27 || weapId == 25) return 80;      // Combat / Pump Shotgun
    if (weapId >= 35 && weapId <= 38) return 70;      // Heavy
    if (weapId == 8) return 50;                       // Katana
    return 30;                                        // Bat / Golf / Shovel / Cue
}

struct HolsterPlacement
{
    int32_t boneId;
    float   px, py, pz;
    float   rxDeg, ryDeg, rzDeg;
};

struct OutfitEntry
{
    int32_t          conflictSlot; // -1 = none; if ped has weapon in this slot (and not holding it), use secondary
    HolsterPlacement primary;
    HolsterPlacement secondary;
};

static bool GetOutfitEntry(uint32_t weapId, OutfitEntry& out)
{
    // Exact Ryosuke839 outfit.dat table (primary + secondary non-overlapping placements for all weapons)
    const HolsterPlacement kZero = {};
    switch (weapId)
    {
    case 2:  out = { -1, {  3,  0.45f, -0.10f,  0.15f,  180.0f,   75.0f,    7.5f }, kZero }; return true; // Golf Club
    case 3:  out = { -1, { 41,  0.15f,  0.20f,  0.10f,    7.5f,   97.5f,  -45.0f }, kZero }; return true; // Nightstick
    case 4:  out = { -1, { 41,  0.15f,  0.15f,  0.05f,    7.5f,   97.5f,  -45.0f }, kZero }; return true; // Knife
    case 5:  out = { -1, {  3,  0.35f, -0.10f,  0.15f,  180.0f,   75.0f,    7.5f }, kZero }; return true; // Baseball Bat
    case 6:  out = { -1, {  3,  0.25f, -0.05f,  0.05f,  180.0f,   75.0f,   97.5f }, kZero }; return true; // Shovel
    case 7:  out = { -1, {  3,  0.35f, -0.10f,  0.15f,  180.0f,   75.0f,    7.5f }, kZero }; return true; // Pool Cue
    case 8:  out = { -1, {  3,  0.35f, -0.10f,  0.15f,  180.0f,   75.0f,    7.5f }, kZero }; return true; // Katana
    case 9:  out = { -1, {  1,  0.05f,  0.15f,  0.20f,  -90.0f,  165.0f,   15.0f }, kZero }; return true; // Chainsaw
    case 14: out = { -1, { 51,  0.05f,  0.05f,  0.05f,  -15.0f,   75.0f,   45.0f }, kZero }; return true; // Flowers
    case 15: out = { -1, { 51,  0.10f,  0.15f,  0.00f,    0.0f,   90.0f, -135.0f }, kZero }; return true; // Cane
    case 16: out = { -1, {  3,  0.20f,  0.15f, -0.05f,   30.0f,  135.0f,  -15.0f }, kZero }; return true; // Grenade
    case 17: out = { -1, {  3,  0.10f,  0.15f, -0.10f,   30.0f,  150.0f,   90.0f }, kZero }; return true; // Teargas
    case 18: out = { -1, {  3,  0.10f,  0.05f, -0.20f,   30.0f,  150.0f,   90.0f }, kZero }; return true; // Molotov
    case 22: out = { -1, { 51, -0.05f, -0.05f,  0.10f,  -97.5f,    0.0f,   -7.5f }, kZero }; return true; // Colt 45
    case 23: out = { -1, { 51, -0.05f, -0.05f,  0.10f,  -97.5f,    0.0f,   -7.5f }, kZero }; return true; // Silenced 9mm
    case 24: out = { -1, { 51, -0.05f, -0.05f,  0.10f,  -97.5f,    0.0f,   -7.5f }, kZero }; return true; // Desert Eagle
    case 25: out = {  6, {  3,  0.25f, -0.15f, -0.10f,  -15.0f,  187.5f,    0.0f },
                         {  1,  0.05f, -0.05f, -0.15f,   22.5f,   15.0f, -167.5f } }; return true; // Pump Shotgun
    case 26: out = { -1, {  1,  0.10f,  0.00f, -0.15f,   37.5f,   15.0f, -167.5f }, kZero }; return true; // Sawn-Off
    case 27: out = {  6, {  3,  0.35f, -0.20f, -0.05f,  -15.0f,  187.5f,    0.0f },
                         {  1,  0.15f,  0.00f, -0.20f,   22.5f,   15.0f, -167.5f } }; return true; // SPAS-12
    case 28: out = {  2, { 51,  0.10f, -0.10f,  0.10f,  -97.5f,    0.0f,   -7.5f },
                         { 41,  0.10f, -0.10f, -0.05f,  -82.5f,    0.0f,    0.0f } }; return true; // Micro UZI
    case 29: out = {  5, {  3,  0.30f, -0.15f,  0.00f,  187.5f,  165.0f,    0.0f },
                         { 41,  0.10f, -0.15f, -0.10f,  -75.0f,   30.0f,  -22.5f } }; return true; // MP5
    case 30: out = {  7, {  3,  0.25f, -0.15f, -0.10f,  187.5f, -165.0f,    0.0f },
                         {  3,  0.25f, -0.10f,  0.05f,  187.5f,  180.0f,    0.0f } }; return true; // AK-47
    case 31: out = {  7, {  3,  0.25f, -0.15f, -0.10f,  187.5f, -165.0f,    0.0f },
                         {  3,  0.25f, -0.10f,  0.05f,  187.5f,  180.0f,    0.0f } }; return true; // M4
    case 32: out = {  2, { 51,  0.10f, -0.10f,  0.10f,  -97.5f,    0.0f,   -7.5f },
                         { 41,  0.10f, -0.10f, -0.05f,  -82.5f,    0.0f,    0.0f } }; return true; // Tec-9
    case 33: out = { -1, {  3,  0.25f, -0.15f, -0.10f,  -15.0f,  187.5f,    0.0f }, kZero }; return true; // Country Rifle
    case 34: out = { -1, {  3,  0.25f, -0.15f, -0.10f,  -15.0f,  187.5f,    0.0f }, kZero }; return true; // Sniper Rifle
    case 35: out = { -1, {  3,  0.20f, -0.20f, -0.10f,    0.0f,   15.0f,    0.0f }, kZero }; return true; // RPG
    case 36: out = { -1, {  3,  0.10f, -0.20f, -0.10f,    0.0f,   15.0f,    0.0f }, kZero }; return true; // HS Rocket
    case 37: out = { -1, {  3,  0.55f, -0.10f,  0.00f,    0.0f,  -15.0f,  180.0f }, kZero }; return true; // Flamethrower
    case 38: out = { -1, {  3,  0.40f, -0.35f, -0.10f,   60.0f,  -90.0f,   75.0f }, kZero }; return true; // Minigun
    case 41: out = { -1, {  2,  0.20f,  0.15f,  0.15f,    0.0f,   90.0f,    0.0f }, kZero }; return true; // Spraycan
    case 42: out = { -1, {  2,  0.35f,  0.20f,  0.20f,    0.0f,  135.0f,    0.0f }, kZero }; return true; // Fire Extinguisher
    case 43: out = { -1, {  1,  0.10f,  0.20f,  0.05f, -135.0f, -165.0f,    0.0f }, kZero }; return true; // Camera
    case 46: out = { -1, {  3,  0.10f, -0.15f,  0.00f,    0.0f,   90.0f,    0.0f }, kZero }; return true; // Parachute
    default: return false;
    }
}

static void BuildOutfitLocalMatrix(const HolsterPlacement& hp, RwMatrixRaw& out)
{
    constexpr float kDegToRad = 3.1415926535f / 180.0f;
    const float ax = hp.rxDeg * kDegToRad;
    const float ay = hp.ryDeg * kDegToRad;
    const float az = hp.rzDeg * kDegToRad;
    const float cx = cosf(ax), sx = sinf(ax);
    const float cy = cosf(ay), sy = sinf(ay);
    const float cz = cosf(az), sz = sinf(az);

    // D3DX left-handed row-vector order: Rx * Ry * Rz * Translation
    RwMatrixRaw rx = {};
    rx.right = { 1.0f, 0.0f, 0.0f };
    rx.up    = { 0.0f,   cx,   sx };
    rx.at    = { 0.0f,  -sx,   cx };

    RwMatrixRaw ry = {};
    ry.right = {   cy, 0.0f,  -sy };
    ry.up    = { 0.0f, 1.0f, 0.0f };
    ry.at    = {   sy, 0.0f,   cy };

    RwMatrixRaw rz = {};
    rz.right = {   cz,   sz, 0.0f };
    rz.up    = {  -sz,   cz, 0.0f };
    rz.at    = { 0.0f, 0.0f, 1.0f };

    RwMatrixRaw rxy = {};
    MultiplyRwMatrix(rx, ry, rxy);
    MultiplyRwMatrix(rxy, rz, out);
    out.pos   = { hp.px, hp.py, hp.pz };
    out.flags = 0x20003u; // rwMATRIXTYPEORTHONORMAL
}

static void RenderHolsteredWeaponModel(uint32_t weapId, RpHAnimHierarchyRaw* hier, const HolsterPlacement& hp)
{
    using GetWeaponInfoFn = uint8_t* (__cdecl*)(uint32_t, uint8_t);
    using RequestModelFn  = void (__cdecl*)(int, int);
    using FrameUpdateFn   = void* (__cdecl*)(void*);
    using ClumpRenderFn   = void* (__cdecl*)(void*);
    using IdGetIdxFn      = int32_t (__cdecl*)(RpHAnimHierarchyRaw*, int32_t);

    const int32_t boneIdx = reinterpret_cast<IdGetIdxFn>(0x007C51A0)(hier, hp.boneId);
    if (boneIdx < 0 || boneIdx >= hier->numNodes)
        return;

    uint8_t* wInfo = reinterpret_cast<GetWeaponInfoFn>(0x00743C60)(weapId, 1);
    if (!wInfo || !IsLikelyUserPtr(wInfo))
        return;

    const int32_t modelId = *reinterpret_cast<const int32_t*>(wInfo + 0x0C); // m_nModelId
    if (modelId <= 0)
        return;

    uint8_t** modelPtrs = *reinterpret_cast<uint8_t***>(0x0040CD67); // CModelInfo::ms_modelInfoPtrs
    const int modelCount = *reinterpret_cast<const int*>(0x0040CD58);
    if (!modelPtrs || !IsLikelyUserPtr(modelPtrs) || modelId >= modelCount)
        return;

    uint8_t* mi = modelPtrs[modelId];
    if (!mi || !IsLikelyUserPtr(mi))
        return;

    uint8_t* rwObj = *reinterpret_cast<uint8_t**>(mi + 0x1C); // CBaseModelInfo::m_pRwObject
    if (!rwObj || !IsLikelyUserPtr(rwObj))
    {
        // Stream weapon model asynchronously so it appears cleanly on the next frame
        reinterpret_cast<RequestModelFn>(0x004087E0)(modelId, 0);
        return;
    }

    // Weapon models in GTA SA are RpClump (type == 2) with root RwFrame* at +0x04
    if (rwObj[0] != 2)
        return;

    uint8_t* frame = *reinterpret_cast<uint8_t**>(rwObj + 0x04);
    if (!frame || !IsLikelyUserPtr(frame))
        return;

    RwMatrixRaw localMat = {};
    BuildOutfitLocalMatrix(hp, localMat);

    RwMatrixRaw worldMat = {};
    MultiplyRwMatrix(localMat, hier->pMatrixArray[boneIdx], worldMat);
    worldMat.flags = 0x20003u;

    RwMatrixRaw* pMod = reinterpret_cast<RwMatrixRaw*>(frame + 0x10);
    RwMatrixRaw* pLtm = reinterpret_cast<RwMatrixRaw*>(frame + 0x50);
    const RwMatrixRaw savedMod = *pMod;
    const RwMatrixRaw savedLtm = *pLtm;

    *pMod = worldMat;
    *pLtm = worldMat;
    reinterpret_cast<FrameUpdateFn>(0x007F0910)(frame);
    reinterpret_cast<ClumpRenderFn>(0x00749B20)(rwObj);

    static bool s_loggedWeaponRender = false;
    if (!s_loggedWeaponRender)
    {
        s_loggedWeaponRender = true;
        Log("[SampFixes] WeaponsOnBack rendered weapId=%u modelId=%d boneIdx=%d pos=(%.2f, %.2f, %.2f)\n",
            weapId, modelId, boneIdx, worldMat.pos.x, worldMat.pos.y, worldMat.pos.z);
    }

    *pMod = savedMod;
    *pLtm = savedLtm;
    reinterpret_cast<FrameUpdateFn>(0x007F0910)(frame);
}

static void RenderWeaponsOnBackForPed(void* ped)
{
    if (!g_bWeaponsOnBack || !ped || !IsLikelyUserPtr(ped) || IsSampSnapshotActive())
        return;

    __try
    {
        using FindPlayerPedFn = void* (__cdecl*)(int);
        void* localPed = reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0);
        if (ped != localPed)
            return;

        uint8_t* p = reinterpret_cast<uint8_t*>(ped);

        // Skip if dead or inside a vehicle (CPed::m_fHealth @ 0x540, bInVehicle @ 0x46C bit 8)
        if (*reinterpret_cast<const float*>(p + 0x540) <= 0.0f)
            return;
        if ((*reinterpret_cast<const uint32_t*>(p + 0x46C) & 0x100u) != 0)
            return;

        // Skip in first-person / sniper scope camera modes so nothing clips the view
        const uint8_t activeCam = *reinterpret_cast<const uint8_t*>(0x00B6F028 + 0x59);
        const uint16_t camMode  = *reinterpret_cast<const uint16_t*>(0x00B6F028 + 0x174 + static_cast<size_t>(activeCam) * 0x238 + 0x0C);
        if (camMode == 7 || camMode == 8 || camMode == 51)
            return;

        void* pedClump = *reinterpret_cast<void**>(p + 0x18); // CEntity::m_pRwClump
        if (!pedClump || !IsLikelyUserPtr(pedClump))
            return;

        const uint8_t activeSlot = p[0x718]; // CPed::m_nSelectedWepSlot
        uint32_t slotWeap[13] = {};
        bool anyHolstered = false;

        for (int slot = 1; slot < 13; ++slot)
        {
            if (static_cast<uint8_t>(slot) == activeSlot)
                continue;
            const uint8_t* weap = p + 0x5A0 + static_cast<size_t>(slot) * 0x1C;
            const uint32_t wType = *reinterpret_cast<const uint32_t*>(weap + 0x00);
            const uint32_t ammo  = *reinterpret_cast<const uint32_t*>(weap + 0x0C);
            if (wType == 0 || (slot > 1 && ammo == 0))
                continue;
            slotWeap[slot] = wType;
            anyHolstered = true;
        }

        if (!anyHolstered)
            return;

        using GetHierFn = RpHAnimHierarchyRaw* (__cdecl*)(void*);
        RpHAnimHierarchyRaw* hier = reinterpret_cast<GetHierFn>(0x00734A40)(pedClump);
        if (!hier || !IsLikelyUserPtr(hier) || !hier->pMatrixArray || !IsLikelyUserPtr(hier->pMatrixArray))
            return;

        for (int slot = 1; slot < 13; ++slot)
        {
            const uint32_t wType = slotWeap[slot];
            if (wType == 0)
                continue;

            OutfitEntry entry = {};
            if (!GetOutfitEntry(wType, entry))
                continue;

            const bool useSecondary =
                (entry.conflictSlot >= 1 && entry.conflictSlot < 13 &&
                 slotWeap[entry.conflictSlot] != 0 &&
                 entry.secondary.boneId != 0);

            RenderHolsteredWeaponModel(wType, hier, useSecondary ? entry.secondary : entry.primary);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static void __fastcall Hook_CPed_Render(void* self, void* /*edx*/)
{
    if (g_origCPedRender)
        reinterpret_cast<void(__thiscall*)(void*)>(g_origCPedRender)(self);
    RenderWeaponsOnBackForPed(self);
}

// ----------------------------------------------------------------------------
// SA-MP 100+ FPS Unlock (removes samp.dll's 10ms / ~96 FPS Sleep cap & Sleep(1))
// ----------------------------------------------------------------------------
static uintptr_t g_pSampSleep10Jmp = 0; // byte at +3 inside "cmp esi, 0B; jge +0E; mov edx, 0A; sub edx, esi" (0x7D <-> 0xEB)
static uintptr_t g_pSampSleep1Arg  = 0; // byte at +1 inside "push 1; call [Sleep]; mov edx, 561A80h; jmp edx" (0x01 <-> 0x00)
static bool      g_bWePatchedGtaIdleDelay = false;

static void ApplySampFpsUnlock(bool enable)
{
    if (g_pSampSleep10Jmp)
    {
        const uint8_t cur  = enable ? 0x7Du : 0xEBu;
        const uint8_t next = enable ? 0xEBu : 0x7Du;
        PatchBytesChecked(g_pSampSleep10Jmp, &cur, &next, 1);
    }
    if (g_pSampSleep1Arg)
    {
        const uint8_t cur  = enable ? 0x01u : 0x00u;
        const uint8_t next = enable ? 0x00u : 0x01u;
        PatchBytesChecked(g_pSampSleep1Arg, &cur, &next, 1);
    }

    // Standalone fallback: remove GTA SA's 0x0053E923 Idle() frame delay if Borderless didn't already apply it
    if (enable)
    {
        static const uint8_t kOrigCall[2] = { 0xE8, 0x58 };
        static const uint8_t kJmpSkip[2]  = { 0xEB, 0x43 };
        static const uint8_t kOrig14[1]   = { 0x14 };
        static const uint8_t kNew10[1]    = { 0x10 };
        static const uint8_t kOrig5E[1]   = { 0x5E };
        static const uint8_t kNop1[1]     = { 0x90 };
        if (PatchBytesChecked(0x0053E923, kOrigCall, kJmpSkip, 2))
        {
            PatchBytesChecked(0x0053E99F, kOrig14, kNew10, 1);
            PatchBytesChecked(0x0053E9A5, kOrig5E, kNop1, 1);
            g_bWePatchedGtaIdleDelay = true;
        }
    }
    else if (g_bWePatchedGtaIdleDelay)
    {
        static const uint8_t kJmpSkip[2]  = { 0xEB, 0x43 };
        static const uint8_t kOrigCall[2] = { 0xE8, 0x58 };
        static const uint8_t kNew10[1]    = { 0x10 };
        static const uint8_t kOrig14[1]   = { 0x14 };
        static const uint8_t kNop1[1]     = { 0x90 };
        static const uint8_t kOrig5E[1]   = { 0x5E };
        if (PatchBytesChecked(0x0053E923, kJmpSkip, kOrigCall, 2))
        {
            PatchBytesChecked(0x0053E99F, kNew10, kOrig14, 1);
            PatchBytesChecked(0x0053E9A5, kNop1, kOrig5E, 1);
        }
        g_bWePatchedGtaIdleDelay = false;
    }
}

static void InstallHighFpsAimWalkFix()
{
    // Fix GTA SA >75 FPS aim-strafe freeze in CTaskSimpleUseGun::ControlGunMove (0x0061E0C0):
    // fld dword ptr [CTimer::ms_fTimeStep] + fmul [0.07f] underflows at high FPS.
    // Redirect fld to a fixed 10.1f step and NOP the fmul [0.07f] so W/A/S/D aiming movement works at any FPS.
    static float g_fixedAimDeltaMoveCommand = 10.1f;
    uint8_t* pFld = reinterpret_cast<uint8_t*>(0x0061E0C0);
    uint8_t* pFmul = reinterpret_cast<uint8_t*>(0x0061E0CA);

    static const uint8_t kOrigFld[6]  = { 0xD9, 0x05, 0x5C, 0xCB, 0xB7, 0x00 };
    static const uint8_t kOrigFmul[6] = { 0xD8, 0x0D, 0xA8, 0x8C, 0x85, 0x00 };
    if (std::memcmp(pFld, kOrigFld, 6) != 0 || std::memcmp(pFmul, kOrigFmul, 6) != 0)
    {
        Log("[SampFixes] High-FPS Aim-Walk Fix skipped (bytes already modified at 0x0061E0C0).\n");
        return;
    }

    DWORD oldProt = 0;
    if (VirtualProtect(pFld, 16, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        const float* pVal = &g_fixedAimDeltaMoveCommand;
        std::memcpy(pFld + 2, &pVal, sizeof(pVal));
        std::memset(pFmul, 0x90, 6);
        VirtualProtect(pFld, 16, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), pFld, 16);
        Log("[SampFixes] High-FPS Aim-Walk Fix installed (0x0061E0C0).\n");
    }
}

static void InitSampFpsUnlock(HMODULE hSamp)
{
    if (!hSamp) return;
    const uint8_t* codeStart = nullptr;
    size_t codeSize = 0;
    if (!GetModuleTextSection(hSamp, codeStart, codeSize)) return;

    // 83 FE 0B 7D 0E BA 0A 00 00 00 2B D6 -> samp.dll ~96-100 FPS Sleep(10 - dt) lock
    static const uint8_t kSleep10Pat[] = { 0x83, 0xFE, 0x0B, 0x7D, 0x0E, 0xBA, 0x0A, 0x00, 0x00, 0x00, 0x2B, 0xD6 };
    if (const uint8_t* hit = FindPattern(codeStart, codeSize, kSleep10Pat, "xxxxxxxxxxxx"))
        g_pSampSleep10Jmp = reinterpret_cast<uintptr_t>(hit + 3);

    // 6A 01 FF 15 ?? ?? ?? ?? BA 80 1A 56 00 FF E2 -> samp.dll Sleep(1) before 0x00561A80
    static const uint8_t kSleep1Pat[] = { 0x6A, 0x01, 0xFF, 0x15, 0x00, 0x00, 0x00, 0x00, 0xBA, 0x80, 0x1A, 0x56, 0x00, 0xFF, 0xE2 };
    if (const uint8_t* hit = FindPattern(codeStart, codeSize, kSleep1Pat, "xxxx????xxxxxxx"))
        g_pSampSleep1Arg = reinterpret_cast<uintptr_t>(hit + 1);

    if (g_bUnlockFpsLimit)
    {
        ApplySampFpsUnlock(true);
        Log("[SampFixes] UnlockFpsLimit active (sleep10=0x%p, sleep1=0x%p)\n",
            reinterpret_cast<void*>(g_pSampSleep10Jmp), reinterpret_cast<void*>(g_pSampSleep1Arg));
    }
}

extern "C" __declspec(dllexport) bool Moduri_IsUnlockFpsLimitEnabled()
{
    return g_bUnlockFpsLimit;
}

extern "C" __declspec(dllexport) void Moduri_SetUnlockFpsLimitEnabled(bool enabled)
{
    g_bUnlockFpsLimit = enabled;
    ApplySampFpsUnlock(enabled);
    if (g_iniPath[0] != '\0')
        WritePrivateProfileStringA("VisualFix", "UnlockFpsLimit", enabled ? "1" : "0", g_iniPath);
}

extern "C" __declspec(dllexport) bool Moduri_IsInfiniteRunEnabled()
{
    return g_bInfiniteRun;
}

extern "C" __declspec(dllexport) void Moduri_SetInfiniteRunEnabled(bool enabled)
{
    g_bInfiniteRun = enabled;
    *reinterpret_cast<uint8_t*>(0x00B7CEE4) = enabled ? 1 : 0;
    if (g_iniPath[0] != '\0')
        WritePrivateProfileStringA("GameplayFix", "InfiniteRun", enabled ? "1" : "0", g_iniPath);
}

static DWORD WINAPI InitThread(LPVOID /*param*/)
{
    // Always install lightweight crash reporter (writes <GTA_Root>\moduri_crash.log only on fatal crash)
    g_prevCrashFilter = SetUnhandledExceptionFilter(SampFixesCrashLogger);

    Log("[SampFixes] v1.0 loaded (dir=%s)\n", g_moduleDir);
    EnsureNvidiaThreadedOptDisabled();
    InstallD3D9ResetNullGuards();
    InstallHighFpsAimWalkFix();
    if (g_bFixVideoMode)
        InstallD3D9VideoAndResetFixes();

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
        Log("[SampFixes] samp.dll not detected; exiting.\n");
        return 0;
    }

    // Give samp.dll a moment to complete PE relocation/init if just loaded
    Sleep(150);
    if (g_bShuttingDown) return 0;

    if (!ResolveSampOffsets(hSamp))
        return 0;

    InitSampFpsUnlock(hSamp);

    // 1. Install CObject::Render (0x0059F180) bridge hook
    if (InstallJumpHook(reinterpret_cast<void*>(0x0059F180), &Hook_CObject_Render, &g_origCObjectRender, 9))
        Log("[SampFixes] Hooked CObject::Render at 0x0059F180 (tramp=%p).\n", g_origCObjectRender);
    else
        Log("[SampFixes] ERROR: Failed to hook CObject::Render at 0x0059F180.\n");

    // 2. Install CHud help box fix
    if (InstallJumpHook(reinterpret_cast<void*>(0x0058B6E0), &Hook_CHud_DrawHelpText, &g_origCHudDrawHelpText, 5))
        Log("[SampFixes] Hooked CHud::DrawHelpText at 0x0058B6E0 (tramp=%p).\n", g_origCHudDrawHelpText);

    // 2b. Default vehicle radio to Radio Off (13) on enter while allowing manual retuning
    if (g_bDefaultRadioOff)
    {
        if (PatchRel32Call(reinterpret_cast<void*>(0x004EB64D), &Hook_VehicleStartRadio, &g_origVehicleStartRadio))
            Log("[SampFixes] Patched vehicle StartRadio call at 0x004EB64D -> DefaultRadioOff (orig=%p).\n", g_origVehicleStartRadio);
        else
            Log("[SampFixes] WARN: Could not patch vehicle StartRadio at 0x004EB64D.\n");
    }

    // 2c. Extended native bullet trace lifetime (CBulletTraces::AddTrace 0x00723750)
    if (g_nBulletTraceLifetimeMs > 0)
    {
        if (InstallJumpHook(reinterpret_cast<void*>(0x00723750), &Hook_CBulletTraces_AddTrace, &g_origAddBulletTrace, 5))
            Log("[SampFixes] Hooked CBulletTraces::AddTrace at 0x00723750 -> %d ms (tramp=%p).\n", g_nBulletTraceLifetimeMs, g_origAddBulletTrace);
        else
            Log("[SampFixes] WARN: Could not hook CBulletTraces::AddTrace at 0x00723750.\n");
    }

    // 2d. Standalone fallback bullet holes (auto-yields to Proper Shaders decals when active)
    if (g_bBulletHoles)
    {
        if (InstallJumpHook(reinterpret_cast<void*>(0x0073B550), &Hook_CWeapon_DoBulletImpact, &g_origDoBulletImpact, 7))
            Log("[SampFixes] Hooked CWeapon::DoBulletImpact at 0x0073B550 (tramp=%p).\n", g_origDoBulletImpact);
    }
    if (g_bBulletHoles || g_bBicycleLights)
    {
        if (InstallJumpHook(reinterpret_cast<void*>(0x00723C10), &Hook_CBulletTraces_Render, &g_origBulletTracesRender, 6))
            Log("[SampFixes] Hooked CBulletTraces::Render at 0x00723C10 (tramp=%p).\n", g_origBulletTracesRender);
    }

    // 2d-bis. Auto-enabled bicycle lights (BMX / Bike / Mountain Bike) inside CRenderer::PreRender (0x00553910)
    //         Hooking CRenderer::PreRender directly ensures Proper Shaders' 0x0053E9FE wrapper captures
    //         our bike coronas and deferred point lights alongside native vehicle headlights.
    if (g_bBicycleLights)
    {
        if (InstallJumpHook(reinterpret_cast<void*>(0x00553910), &Hook_PreRender_BikeLights, &g_origPreRenderBikeLights, 5))
            Log("[SampFixes] Hooked CRenderer::PreRender at 0x00553910 -> BicycleLights (tramp=%p).\n", g_origPreRenderBikeLights);
        else
            Log("[SampFixes] WARN: Could not hook CRenderer::PreRender at 0x00553910.\n");
    }

    // 2e. Live transparent ESC menu & Work-in-Background (Anti-AFK)
    InstallPauseAndAntiAfkFixes();

    // 2f. Native Weapons on Back ("Arme pe spate") via CPed::Render (0x005E7680)
    if (g_bWeaponsOnBack)
    {
        if (InstallJumpHook(reinterpret_cast<void*>(0x005E7680), &Hook_CPed_Render, &g_origCPedRender, 7))
            Log("[SampFixes] Hooked CPed::Render at 0x005E7680 -> WeaponsOnBack (tramp=%p).\n", g_origCPedRender);
    }

    // 2g. Native ESC Map Zoom Fix (smooth, fast mouse-wheel zoom on ESC -> Map)
    if (g_bMapZoomFix)
    {
        for (int i = 0; i < 60 && !g_origMapZoomWndProc && !g_bShuttingDown; ++i)
        {
            EnsureMapZoomWndProcHook();
            if (g_origMapZoomWndProc) break;
            Sleep(50);
        }
    }

    // 3. Wait briefly for ProperShaders.asi if loaded after us
    HMODULE hPS = nullptr;
    for (int i = 0; i < 100 && !g_bShuttingDown; ++i)
    {
        hPS = GetModuleHandleA("ProperShaders.asi");
        if (hPS) break;
        Sleep(50);
    }

    if (hPS && !g_bShuttingDown)
    {
        PinCriticalProxyModules();
        DetectProperShadersBulletHolesConfig(hPS);
        InstallProperShadersHooks(hPS);
        EnforceNoMsaaForProperShaders();
    }
    else
        Log("[SampFixes] ProperShaders.asi not loaded; running with native rendering bridge.\n");

    // 4. Built-in /recon [seconds] + smart disconnect helper (waits for CNetGame & CInput)
    InstallReconFeature(hSamp);

    return 0;
}

// ----------------------------------------------------------------------------
// Multiprocess Support (GTA Single-Instance Bypass + ModLoader Per-Process Names)
// ----------------------------------------------------------------------------
static void* g_origCreateFileMappingA = nullptr;
static void* g_origCreateFileMappingW = nullptr;
static void* g_origOpenFileMappingA   = nullptr;
static void* g_origOpenFileMappingW   = nullptr;
static void* g_origCreateSemaphoreA   = nullptr;
static void* g_origCreateSemaphoreW   = nullptr;
static void* g_origOpenSemaphoreA     = nullptr;
static void* g_origOpenSemaphoreW     = nullptr;

static const char* RewriteSharedNameA(const char* name, char (&buf)[32])
{
    if (!name) return nullptr;
    if (strcmp(name, "GTA_PLUGIN_SDK") == 0)
    {
        snprintf(buf, sizeof(buf), "MLSDK_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    if (strcmp(name, "BankLoaderSem") == 0)
    {
        snprintf(buf, sizeof(buf), "BankLoaderSem_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    return name;
}

static const wchar_t* RewriteSharedNameW(const wchar_t* name, wchar_t (&buf)[32])
{
    if (!name) return nullptr;
    if (wcscmp(name, L"GTA_PLUGIN_SDK") == 0)
    {
        swprintf(buf, 32, L"MLSDK_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    if (wcscmp(name, L"BankLoaderSem") == 0)
    {
        swprintf(buf, 32, L"BankLoaderSem_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    return name;
}

static HANDLE WINAPI Hook_CreateFileMappingA(HANDLE hFile, LPSECURITY_ATTRIBUTES lpAttr, DWORD flProtect, DWORD dwMaxHi, DWORD dwMaxLo, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCSTR);
    return reinterpret_cast<Fn>(g_origCreateFileMappingA)(hFile, lpAttr, flProtect, dwMaxHi, dwMaxLo, mapped);
}

static HANDLE WINAPI Hook_CreateFileMappingW(HANDLE hFile, LPSECURITY_ATTRIBUTES lpAttr, DWORD flProtect, DWORD dwMaxHi, DWORD dwMaxLo, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR);
    return reinterpret_cast<Fn>(g_origCreateFileMappingW)(hFile, lpAttr, flProtect, dwMaxHi, dwMaxLo, mapped);
}

static HANDLE WINAPI Hook_OpenFileMappingA(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCSTR);
    return reinterpret_cast<Fn>(g_origOpenFileMappingA)(dwDesiredAccess, bInheritHandle, mapped);
}

static HANDLE WINAPI Hook_OpenFileMappingW(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCWSTR);
    return reinterpret_cast<Fn>(g_origOpenFileMappingW)(dwDesiredAccess, bInheritHandle, mapped);
}

static HANDLE WINAPI Hook_CreateSemaphoreA(LPSECURITY_ATTRIBUTES lpAttr, LONG lInit, LONG lMax, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LONG, LONG, LPCSTR);
    return reinterpret_cast<Fn>(g_origCreateSemaphoreA)(lpAttr, lInit, lMax, mapped);
}

static HANDLE WINAPI Hook_CreateSemaphoreW(LPSECURITY_ATTRIBUTES lpAttr, LONG lInit, LONG lMax, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LONG, LONG, LPCWSTR);
    return reinterpret_cast<Fn>(g_origCreateSemaphoreW)(lpAttr, lInit, lMax, mapped);
}

static HANDLE WINAPI Hook_OpenSemaphoreA(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCSTR);
    return reinterpret_cast<Fn>(g_origOpenSemaphoreA)(dwDesiredAccess, bInheritHandle, mapped);
}

static HANDLE WINAPI Hook_OpenSemaphoreW(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCWSTR);
    return reinterpret_cast<Fn>(g_origOpenSemaphoreW)(dwDesiredAccess, bInheritHandle, mapped);
}

static void* g_origFreeLibrary        = nullptr;

static BOOL WINAPI Hook_FreeLibrary(HMODULE hLibModule)
{
    if (!g_bShuttingDown && hLibModule)
    {
        char modPath[MAX_PATH] = {};
        if (GetModuleFileNameA(hLibModule, modPath, MAX_PATH))
        {
            const char* slash = strrchr(modPath, '\\');
            const char* base = slash ? (slash + 1) : modPath;
            const bool isProxy = (_stricmp(base, "ProperShaders.asi") == 0 ||
                                  _stricmp(base, "Borderless.asi") == 0 ||
                                  _stricmp(base, "CardHUD.asi") == 0);
            if (isProxy || _stricmp(base, "std.asi.dll") == 0)
            {
                if (g_bEnableLog)
                {
                    char callerStr[160] = {};
                    FormatAddrModule(_ReturnAddress(), callerStr, sizeof(callerStr));
                    char logPath[MAX_PATH] = {};
                    BuildGtaRootFilePath("moduri_unload.log", logPath, sizeof(logPath));
                    if (FILE* f = fopen(logPath, "a"))
                    {
                        SYSTEMTIME st = {};
                        GetLocalTime(&st);
                        fprintf(f, "%02u:%02u:%02u FreeLibrary(%s) tid=%lu caller=%s\n",
                            st.wHour, st.wMinute, st.wSecond, base,
                            static_cast<unsigned long>(GetCurrentThreadId()), callerStr);
                        fclose(f);
                    }
                }
                if (isProxy)
                    PinModuleSafe(hLibModule);
            }
        }
    }

    using Fn = BOOL(WINAPI*)(HMODULE);
    return reinterpret_cast<Fn>(g_origFreeLibrary)(hLibModule);
}

static void HookKernel32Export(HMODULE hK32, const char* procName, void* detour, void** outTramp)
{
    if (!hK32 || *outTramp) return;
    void* fn = reinterpret_cast<void*>(GetProcAddress(hK32, procName));
    if (!fn) return;
    // Strictly validate known-safe x86 kernel32 prologues before hooking; if an AV/overlay
    // patched the function with an unrecognized stub, skip it cleanly instead of risking a crash.
    const uint8_t* p = reinterpret_cast<const uint8_t*>(fn);
    size_t copyLen = 0;
    if (p[0] == 0x8B && p[1] == 0xFF && p[2] == 0x55 && p[3] == 0x8B && p[4] == 0xEC)
        copyLen = 5; // mov edi, edi; push ebp; mov ebp, esp
    else if (p[0] == 0xFF && p[1] == 0x25)
        copyLen = 6; // jmp dword ptr [imm32] (WOW64 -> kernelbase)
    else if (p[0] == 0xE9)
        copyLen = 5; // existing rel32 jmp (chained safely by InstallJumpHook)
    else
        return;
    InstallJumpHook(fn, detour, outTramp, copyLen);
}

static void InstallMultiprocessFixEarly()
{
    if (!g_bEnableMultiprocess)
        return;

    // 1. Bypass GTA SA's single-instance check in WinMain (0x00748734: jne 00748745)
    static const uint8_t kSingleInstJne[2] = { 0x75, 0x0F };
    static const uint8_t kNop2[2]          = { 0x90, 0x90 };
    PatchBytesChecked(0x00748734, kSingleInstJne, kNop2, 2);

    // 2. Patch "GTA_PLUGIN_SDK" literal in stock modloader.asi if loaded
    HMODULE hML = GetModuleHandleA("modloader.asi");
    if (hML)
    {
        const uint8_t* found = FindBytesInModule(hML, reinterpret_cast<const uint8_t*>("GTA_PLUGIN_SDK"), 15);
        if (found)
        {
            char uniqueName[16] = {};
            snprintf(uniqueName, sizeof(uniqueName), "MLSDK_%08X", static_cast<unsigned>(GetCurrentProcessId()));
            PatchBytesChecked(reinterpret_cast<uintptr_t>(found), nullptr, reinterpret_cast<const uint8_t*>(uniqueName), 15);
        }
    }

    // 3. Hook kernel32 named-object APIs so std.bank.dll ("BankLoaderSem") & stock modloader.asi
    //    ("GTA_PLUGIN_SDK") isolate per-process without colliding across 2+ GTA SA windows.
    HMODULE hK32 = GetModuleHandleA("kernel32.dll");
    if (hK32)
    {
        HookKernel32Export(hK32, "CreateFileMappingA", &Hook_CreateFileMappingA, &g_origCreateFileMappingA);
        HookKernel32Export(hK32, "CreateFileMappingW", &Hook_CreateFileMappingW, &g_origCreateFileMappingW);
        HookKernel32Export(hK32, "OpenFileMappingA",   &Hook_OpenFileMappingA,   &g_origOpenFileMappingA);
        HookKernel32Export(hK32, "OpenFileMappingW",   &Hook_OpenFileMappingW,   &g_origOpenFileMappingW);
        HookKernel32Export(hK32, "CreateSemaphoreA",   &Hook_CreateSemaphoreA,   &g_origCreateSemaphoreA);
        HookKernel32Export(hK32, "CreateSemaphoreW",   &Hook_CreateSemaphoreW,   &g_origCreateSemaphoreW);
        HookKernel32Export(hK32, "OpenSemaphoreA",     &Hook_OpenSemaphoreA,     &g_origOpenSemaphoreA);
        HookKernel32Export(hK32, "OpenSemaphoreW",     &Hook_OpenSemaphoreW,     &g_origOpenSemaphoreW);
    }
}

// ----------------------------------------------------------------------------
// Standalone Wind Farm IDE/COL Auto-Loader (0x005B927D pre-CStreaming::Init2)
// Allows removing full-file Mapping\LAe2.ide / LAe2.ipl overrides while keeping
// modloader\Texturi\Wind Farm\windfarm.ide (3209..3212) + windfarm.col active.
// ----------------------------------------------------------------------------
static void* g_origStreamingInit2 = nullptr;

static bool TryGetModelInfoByName(const char* name, int* outId)
{
    typedef void* (__cdecl* GetModelInfoFn)(const char*, int*);
    int id = -1;
    void* mi = reinterpret_cast<GetModelInfoFn>(0x004C5940)(name, &id);
    if (outId) *outId = id;
    return mi != nullptr;
}

static void EnsureWindFarmIdeLoaded()
{
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    int existingId = -1;
    if (TryGetModelInfoByName("windturb_base", &existingId))
        return; // Already registered via LAe2.ide or gta.dat

    char exeDir[MAX_PATH] = {};
    if (!GetModuleFileNameA(nullptr, exeDir, MAX_PATH))
        return;
    if (char* sl = strrchr(exeDir, '\\'))
        *sl = '\0';

    const char* kRelDirs[] = {
        "modloader\\Texturi\\Wind Farm",
        "modloader\\Wind Farm"
    };
    for (const char* relDir : kRelDirs)
    {
        char idePath[MAX_PATH] = {};
        snprintf(idePath, sizeof(idePath), "%s\\%s\\windfarm.ide", exeDir, relDir);
        if (GetFileAttributesA(idePath) == INVALID_FILE_ATTRIBUTES)
            continue;

        typedef void(__cdecl* LoadObjectTypesFn)(const char*);
        reinterpret_cast<LoadObjectTypesFn>(0x005B8400)(idePath);

        if (TryGetModelInfoByName("windturb_base", &existingId))
        {
            Log("[SampFixes] Registered standalone Wind Farm IDE (%s, baseId=%d).\n", idePath, existingId);
            char colPath[MAX_PATH] = {};
            snprintf(colPath, sizeof(colPath), "%s\\%s\\windfarm.col", exeDir, relDir);
            if (GetFileAttributesA(colPath) != INVALID_FILE_ATTRIBUTES)
            {
                typedef void(__cdecl* LoadCollisionFileFn)(const char*, uint8_t);
                reinterpret_cast<LoadCollisionFileFn>(0x005B4E60)(colPath, 0);
                Log("[SampFixes] Loaded standalone Wind Farm COL (%s).\n", colPath);
            }
            return;
        }
    }
}

static void __cdecl Hook_PreStreamingInit2()
{
    EnsureWindFarmIdeLoaded();
    if (g_origStreamingInit2)
        reinterpret_cast<void(__cdecl*)()>(g_origStreamingInit2)();
    else
        reinterpret_cast<void(__cdecl*)()>(0x005B8AD0)();
}

static void InstallWindFarmIdeHookEarly()
{
    uint8_t* pCall = reinterpret_cast<uint8_t*>(0x005B927D);
    DWORD oldProt = 0;
    if (VirtualProtect(pCall, 5, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        if (pCall[0] == 0xE8)
        {
            int32_t oldDisp = *reinterpret_cast<int32_t*>(pCall + 1);
            g_origStreamingInit2 = pCall + 5 + oldDisp;
            *reinterpret_cast<int32_t*>(pCall + 1) = static_cast<int32_t>(
                reinterpret_cast<uint8_t*>(&Hook_PreStreamingInit2) - (pCall + 5));
            FlushInstructionCache(GetCurrentProcess(), pCall, 5);
        }
        VirtualProtect(pCall, 5, oldProt, &oldProt);
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        InitModulePaths();
        LoadConfig();
        InstallMultiprocessFixEarly();
        InstallWindFarmIdeHookEarly();
        // Install early startup video-mode / frame-limiter / NVDRS fix synchronously before psSelectDevice runs
        if (g_bFixVideoMode || g_bDisableFrameLimiter || g_bDisableNvidiaThreadedOpt)
        {
            uint8_t* pCall = reinterpret_cast<uint8_t*>(0x0074629C);
            DWORD oldProt = 0;
            if (VirtualProtect(pCall, 5, PAGE_EXECUTE_READWRITE, &oldProt))
            {
                if (pCall[0] == 0xE8)
                {
                    int32_t oldDisp = *reinterpret_cast<int32_t*>(pCall + 1);
                    g_origGetVideoModeList = pCall + 5 + oldDisp;
                    int32_t newDisp = static_cast<int32_t>(
                        reinterpret_cast<uint8_t*>(&Hook_psSelectDevice_GetVideoModeList) - (pCall + 5));
                    *reinterpret_cast<int32_t*>(pCall + 1) = newDisp;
                    FlushInstructionCache(GetCurrentProcess(), pCall, 5);
                }
                VirtualProtect(pCall, 5, oldProt, &oldProt);
            }
        }
        // Pin DLL in memory so ModLoader's gta3.std.asi FreeLibrary on shutdown
        // can NEVER unmap our code while InitThread or GTA hooks are still alive.
        PinModuleSafe(hModule);
        if (HMODULE hK32 = GetModuleHandleA("kernel32.dll"))
            HookKernel32Export(hK32, "FreeLibrary", &Hook_FreeLibrary, &g_origFreeLibrary);
        PinCriticalProxyModules();

        // Install inline NULL-clump guard at 0x004D4636 (inside CAnimManager::BlendAnimation)
        // so the crash at 0x004D463C (mov edi,[eax+ecx] with ecx=NULL) is prevented.
        // This patches INSIDE the function body, not the entry point, so it works even if
        // other mods (SilentPatch, SAMPFUNCS, etc.) hook the entry at 0x004D4610.
        // Must be installed synchronously in DllMain before any spawn code can trigger.
        InstallBlendAnimInlineGuard();

        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        if (g_hInitThread)
        {
            CloseHandle(g_hInitThread);
            g_hInitThread = nullptr;
        }
    }
    return TRUE;
}
