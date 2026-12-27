#include "SampFixesCommon.h"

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
// Globals & Configuration
// ----------------------------------------------------------------------------
HMODULE g_hSelf = nullptr;
static HANDLE  g_hInitThread = nullptr;
static HANDLE  g_hHangWatchdogThread = nullptr;
volatile LONG  g_bShuttingDown = 0;
volatile LONG  g_mainLoopHeartbeat = 0;
volatile DWORD g_mainThreadId = 0;

char g_moduleDir[MAX_PATH] = {};
char g_logPath[MAX_PATH]   = {};
char g_iniPath[MAX_PATH]   = {};

bool g_bFixMaterialText          = true;
bool g_bHideBlankTex             = true;
int  g_nCutoutAlphaRef           = 96;
bool g_bCutoutTransparent        = true;
bool g_bFixPreviewModels         = true;
bool g_bFixHelpBoxWidth          = true;
bool g_bFixVerticalMouseSens     = true;
bool g_bDefaultRadioOff          = true;
int  g_nBulletTraceLifetimeMs    = 5000;
bool g_bBulletHoles              = true;
int  g_nBulletHoleLifetimeMs     = 60000;
bool g_bWeaponsOnBack            = true;
bool g_bBicycleLights            = true;
bool g_bDisableFrameLimiter      = false;
bool g_bUnlockFpsLimit           = true;
bool g_bFixVideoMode             = true;
bool g_bDisableNvidiaThreadedOpt = true;
bool g_bCustomEscMenu            = true;
bool g_bRememberCameraZoom       = true;
int  g_nSavedPedZoom             = -1;
int  g_nSavedCarZoom             = -1;
bool g_bEnableMultiprocess       = true;
bool g_bEnableRecon              = true;
bool g_bCarSpeedFpsFix           = true;
bool g_bInfiniteRun              = true;
bool g_bMapZoomFix               = true;
int  g_nDrawDistance             = 10;
bool g_bPSBulletHolesConfigured  = false;
bool g_bEnableLog                = false;

// SA-MP runtime pointers & struct offsets
uint32_t*          g_pbIsRenderingSampObject      = nullptr;
uint8_t**          g_ppCurrentRenderingSampObject = nullptr;
RwTexturePartial** g_ppBlankTex                   = nullptr;
uint32_t           g_offMatTex    = 0;
uint32_t           g_offDummyD3D  = 0;
uint32_t           g_offRealD3D   = 0;

// Proper Shaders runtime pointers
int32_t*       g_pPSRenderPass       = nullptr;
const uint8_t* g_pbPSDeferredEnabled = nullptr;
uint8_t*       g_pbPSSampDetected    = nullptr;
uint8_t*       g_pbPSReversedDepth   = nullptr;
int32_t*       g_pPSMapPipeline      = nullptr;
int32_t*       g_pPSVehiclesPipeline = nullptr;
int32_t*       g_pPSSkinsPipeline    = nullptr;
uint8_t*       g_pbPSBatchMap        = nullptr;
uint8_t*       g_pbPSBatchVeh        = nullptr;
uint8_t*       g_pbPSBatchPed        = nullptr;
const uint8_t* g_pbPSInWaterRefl     = nullptr;
const uint8_t* g_pbPSInShadowPass    = nullptr;
const uint8_t* g_pbPSInEnvMapPass    = nullptr;
void* const*   g_ppPSReflCamera      = nullptr;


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
                "DrawDistance=10\n"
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
    {
        int rawDd = static_cast<int>(GetPrivateProfileIntA("VisualFix", "DrawDistance", 10, g_iniPath));
        // Migrate legacy 1/2/3 preset indices to 0..100 percentage scale
        if (rawDd == 1) rawDd = 10;
        else if (rawDd == 2) rawDd = 35;
        else if (rawDd == 3) rawDd = 100;
        g_nDrawDistance = std::clamp(rawDd, 0, 100);
    }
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

void Log(const char* fmt, ...)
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
bool GetModuleTextSection(HMODULE hMod, const uint8_t*& outStart, size_t& outSize)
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

const uint8_t* FindPattern(const uint8_t* start, size_t size, const uint8_t* pat, const char* mask)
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

const uint8_t* FindBytesInModule(HMODULE hMod, const uint8_t* bytes, size_t len)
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

bool InstallJumpHook(void* targetAddr, void* detourAddr, void** outOrigTrampoline, size_t copyLen)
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
    bool matchedMatTextPat = false;
    if (mt)
    {
        uint32_t candidate = *reinterpret_cast<const uint32_t*>(mt + 15);
        if (candidate >= 0x100 && candidate < g_offDummyD3D)
        {
            g_offMatTex = candidate;
            matchedMatTextPat = true;
        }
    }
    if (g_offMatTex == 0)
        g_offMatTex = g_offDummyD3D - 0xEF4;
    if (!matchedMatTextPat)
    {
        Log("[SampFixes] Warning: kMatTextPat did not match on %s; using fallback matTex=+0x%X\n",
            GetSampVersionName(hSamp), g_offMatTex);
    }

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
            for (int k = 10; k < 48; ++k)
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

    Log("[SampFixes] SA-MP %s resolved: active=0x%p, curObj=0x%p, matTex=+0x%X, dummy=+0x%X, real=+0x%X, blankPtr=0x%p (val=0x%p)\n",
        GetSampVersionName(hSamp),
        g_pbIsRenderingSampObject,
        g_ppCurrentRenderingSampObject,
        g_offMatTex,
        g_offDummyD3D,
        g_offRealD3D,
        g_ppBlankTex,
        g_ppBlankTex ? *g_ppBlankTex : nullptr);

    return true;
}


void InvalidateRwD3D9ShaderCache()
{
    *reinterpret_cast<unsigned*>(0x008E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x008E2444)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E2448)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E244C)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E2450)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    // Also invalidate RwD3D9SetSurfaceProperties (0x007FC4D0) cache so D3DMATERIAL9 is always re-applied
    *reinterpret_cast<uint32_t*>(0x00C9A5F4) = 0xFFFFFFFFu;
}


void PinModuleSafe(HMODULE hMod)
{
    if (!hMod)
        return;
    HMODULE hPinned = nullptr;
    GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCSTR>(hMod),
        &hPinned);
}

void PinCriticalProxyModules()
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

void BuildGtaRootFilePath(const char* fileName, char* outPath, size_t outSize)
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


void LogAlways(const char* fmt, ...)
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


bool AddSampChatMessage(const char* message, DWORD color)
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
        case 0xFDB60:  chatPtrOff = 0x2ACA10; addMsgOff = 0x67BE0; break; // 0.3.DL-R1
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


bool PatchRel32Call(void* callSite, void* newTarget, void** outOrigTarget)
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

bool PatchBytesChecked(uintptr_t addr, const uint8_t* expected, const uint8_t* replacement, size_t len)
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


void WriteRel32Jmp(uintptr_t addr, void* target, size_t totalBytes)
{
    uint8_t* p = reinterpret_cast<uint8_t*>(addr);
    DWORD oldProt = 0;
    if (VirtualProtect(p, totalBytes, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        p[0] = 0xE9;
        const int32_t disp = static_cast<int32_t>(
            reinterpret_cast<uint8_t*>(target) - (p + 5));
        std::memcpy(p + 1, &disp, sizeof(disp));
        for (size_t i = 5; i < totalBytes; ++i)
            p[i] = 0x90;
        VirtualProtect(p, totalBytes, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), p, totalBytes);
    }
}


// ----------------------------------------------------------------------------
// Initialization Thread
// ----------------------------------------------------------------------------
static LPTOP_LEVEL_EXCEPTION_FILTER g_prevCrashFilter = nullptr;

void FormatAddrModule(void* addr, char* outBuf, size_t outSize)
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

struct ProcessMemCountersLite
{
    DWORD  cb;
    DWORD  PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage;
    SIZE_T QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage;
    SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage;
    SIZE_T PeakPagefileUsage;
};

static bool IsInterestingModAddr(uintptr_t val, char* outBuf, size_t outSz, bool* outIsCore = nullptr)
{
    if (outIsCore) *outIsCore = false;
    if (val < 0x10000u || val > 0xFFFE0000u)
        return false;
    HMODULE hm = nullptr;
    if (!GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(val), &hm) || !hm)
        return false;

    FormatAddrModule(reinterpret_cast<void*>(val), outBuf, outSz);
    if (outIsCore)
    {
        char lower[160] = {};
        for (size_t i = 0; i + 1 < sizeof(lower) && outBuf[i]; ++i)
            lower[i] = (outBuf[i] >= 'A' && outBuf[i] <= 'Z') ? static_cast<char>(outBuf[i] + 32) : outBuf[i];
        if (strstr(lower, ".asi") || strstr(lower, "nvd3dum") || strstr(lower, "d3d9.dll") ||
            strstr(lower, "samp.dll") || strstr(lower, "gta_sa.exe") || strstr(lower, "atiumdag") ||
            strstr(lower, "igdumd"))
            *outIsCore = true;
    }
    return true;
}

static bool DumpThreadSnapshot(FILE* f, DWORD tid, const char* label, bool fullScan, bool onlyIfInteresting = false)
{
    if (!f || tid == 0 || tid == GetCurrentThreadId())
        return false;

    HANDLE hThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!hThread)
        return false;

    CONTEXT ctx = {};
    ctx.ContextFlags = CONTEXT_FULL;
    uintptr_t ebpChain[24] = {};
    int ebpCount = 0;
    uintptr_t stackVals[512] = {};
    int stackRead = 0;
    const int maxStackWords = fullScan ? 512 : 96;
    bool gotCtx = false;

    if (SuspendThread(hThread) != static_cast<DWORD>(-1))
    {
        if (GetThreadContext(hThread, &ctx))
        {
            gotCtx = true;
            __try {
                uintptr_t ebp = ctx.Ebp;
                for (int d = 0; d < 24 && ebp >= 0x10000u && ebp < 0xFFFE0000u && (ebp & 3u) == 0; ++d)
                {
                    uintptr_t nxt = *reinterpret_cast<const uintptr_t*>(ebp);
                    uintptr_t ret = *reinterpret_cast<const uintptr_t*>(ebp + 4);
                    ebpChain[ebpCount++] = ret;
                    if (nxt <= ebp || nxt - ebp > 0x20000u)
                        break;
                    ebp = nxt;
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}

            __try {
                const uintptr_t* sp = reinterpret_cast<const uintptr_t*>(ctx.Esp);
                for (int i = 0; i < maxStackWords; ++i)
                {
                    stackVals[i] = sp[i];
                    stackRead = i + 1;
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        ResumeThread(hThread);
    }
    CloseHandle(hThread);

    if (!gotCtx)
        return false;

    char eipStr[160] = {};
    bool eipCore = false;
    bool eipValid = IsInterestingModAddr(ctx.Eip, eipStr, sizeof(eipStr), &eipCore);

    if (onlyIfInteresting)
    {
        bool anyCore = eipCore;
        char tmp[160] = {};
        for (int d = 0; d < ebpCount && !anyCore; ++d)
        {
            bool c = false;
            if (IsInterestingModAddr(ebpChain[d], tmp, sizeof(tmp), &c) && c)
                anyCore = true;
        }
        for (int i = 0; i < stackRead && !anyCore; ++i)
        {
            bool c = false;
            if (IsInterestingModAddr(stackVals[i], tmp, sizeof(tmp), &c) && c)
                anyCore = true;
        }
        if (!anyCore)
            return false;
    }

    fprintf(f, "\n--- %s (TID=%lu) ---\n", label, static_cast<unsigned long>(tid));
    fprintf(f, "EIP: %s | ESP=%08X EBP=%08X EAX=%08X EBX=%08X ECX=%08X EDX=%08X ESI=%08X EDI=%08X\n",
        eipValid ? eipStr : "?", ctx.Esp, ctx.Ebp, ctx.Eax, ctx.Ebx, ctx.Ecx, ctx.Edx, ctx.Esi, ctx.Edi);

    if (ebpCount > 0)
    {
        fprintf(f, "EBP call chain:\n");
        for (int d = 0; d < ebpCount; ++d)
        {
            char frameStr[160] = {};
            if (IsInterestingModAddr(ebpChain[d], frameStr, sizeof(frameStr)))
                fprintf(f, "  [%02d] %s\n", d, frameStr);
            else
                fprintf(f, "  [%02d] %08X\n", d, static_cast<unsigned>(ebpChain[d]));
        }
    }

    fprintf(f, "Stack module hits:\n");
    int shown = 0;
    const int maxShown = fullScan ? 32 : 10;
    for (int i = 0; i < stackRead && shown < maxShown; ++i)
    {
        char frameStr[160] = {};
        bool isCore = false;
        if (IsInterestingModAddr(stackVals[i], frameStr, sizeof(frameStr), &isCore))
        {
            if (fullScan || isCore)
            {
                fprintf(f, "  [ESP+%03X] %s\n", i * 4, frameStr);
                ++shown;
            }
        }
    }
    return true;
}

static void WriteHangReport(DWORD stalledMs, LONG lastBeat)
{
    char hangPath[MAX_PATH] = {};
    BuildGtaRootFilePath("moduri_hang.log", hangPath, sizeof(hangPath));
    FILE* f = fopen(hangPath, "w");
    if (!f)
        return;

    SYSTEMTIME st = {};
    GetLocalTime(&st);
    fprintf(f, "=== MODURI.RO Hang / Freeze Report ===\n");
    fprintf(f, "Time: %04u-%02u-%02u %02u:%02u:%02u | Stalled: %lu ms | Heartbeat: %ld\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        static_cast<unsigned long>(stalledMs), static_cast<long>(lastBeat));

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    fprintf(f, "SA-MP: %s\n", hSamp ? GetSampVersionName(hSamp) : "Not loaded");

    // Memory stats (dynamic K32GetProcessMemoryInfo so zero extra link dependency)
    using GetProcMemFn = BOOL(WINAPI*)(HANDLE, ProcessMemCountersLite*, DWORD);
    auto fnGetMem = reinterpret_cast<GetProcMemFn>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "K32GetProcessMemoryInfo"));
    if (fnGetMem)
    {
        ProcessMemCountersLite pmc = {};
        pmc.cb = sizeof(pmc);
        if (fnGetMem(GetCurrentProcess(), &pmc, sizeof(pmc)))
        {
            fprintf(f, "Memory: WS=%.1f MB | PeakWS=%.1f MB | Private=%.1f MB\n",
                pmc.WorkingSetSize / (1024.0 * 1024.0),
                pmc.PeakWorkingSetSize / (1024.0 * 1024.0),
                pmc.PagefileUsage / (1024.0 * 1024.0));
        }
    }

    __try {
        HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        uint8_t userPause = *reinterpret_cast<const uint8_t*>(0x00B7CB49);
        uint8_t menuActive = *reinterpret_cast<const uint8_t*>(0x00BA67A4);
        int32_t currArea = *reinterpret_cast<const int32_t*>(0x00B72914);
        uint32_t frameCtr = *reinterpret_cast<const uint32_t*>(0x00B7CB4C);
        const float* camPos = reinterpret_cast<const float*>(0x00B6F9CC);
        fprintf(f, "State: hwnd=%p(vis=%d,min=%d,hung=%d) pause=%u menu=%u area=%d frame=%u cam=(%.1f, %.1f, %.1f)\n",
            hwnd,
            hwnd ? (IsWindowVisible(hwnd) ? 1 : 0) : -1,
            hwnd ? (IsIconic(hwnd) ? 1 : 0) : -1,
            hwnd ? (IsHungAppWindow(hwnd) ? 1 : 0) : -1,
            static_cast<unsigned>(userPause), static_cast<unsigned>(menuActive),
            currArea, frameCtr, camPos[0], camPos[1], camPos[2]);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}

    DWORD mainTid = g_mainThreadId;
    if (mainTid == 0)
    {
        __try {
            HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
            if (hwnd)
                mainTid = GetWindowThreadProcessId(hwnd, nullptr);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    if (mainTid != 0)
        DumpThreadSnapshot(f, mainTid, "Main Game Thread", true, false);

    // Snapshot other threads touching D3D9 / NVIDIA / ProperShaders / .asi mods
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        const DWORD selfPid = GetCurrentProcessId();
        const DWORD selfTid = GetCurrentThreadId();
        THREADENTRY32 te = {};
        te.dwSize = sizeof(te);
        int dumpedWorkers = 0;
        if (Thread32First(snap, &te))
        {
            do {
                if (te.th32OwnerProcessID == selfPid && te.th32ThreadID != selfTid && te.th32ThreadID != mainTid)
                {
                    if (dumpedWorkers < 12 && DumpThreadSnapshot(f, te.th32ThreadID, "Worker/Driver Thread", false, true))
                        ++dumpedWorkers;
                }
            } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);
    }

    fclose(f);
    LogAlways("[SampFixes] Freeze detected (%lu ms) -> wrote %s\n",
        static_cast<unsigned long>(stalledMs), hangPath);
}

static DWORD WINAPI HangWatchdogThread(LPVOID /*param*/)
{
    LONG lastBeat = 0;
    DWORD lastMoveTick = GetTickCount();
    bool dumpedThisStall = false;

    while (!g_bShuttingDown)
    {
        Sleep(2000);
        if (g_bShuttingDown)
            break;

        LONG curBeat = InterlockedCompareExchange(&g_mainLoopHeartbeat, 0, 0);
        if (curBeat < 30)
        {
            lastBeat = curBeat;
            lastMoveTick = GetTickCount();
            continue;
        }

        if (curBeat != lastBeat)
        {
            lastBeat = curBeat;
            lastMoveTick = GetTickCount();
            dumpedThisStall = false;
            continue;
        }

        DWORD stalledMs = GetTickCount() - lastMoveTick;
        if (stalledMs >= 8000 && !dumpedThisStall)
        {
            dumpedThisStall = true;
            WriteHangReport(stalledMs, lastBeat);
        }
    }
    return 0;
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
                        if (val < 0x10000u || val > 0xFFFE0000u)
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

            if (g_mainThreadId != 0 && GetCurrentThreadId() != g_mainThreadId)
            {
                DumpThreadSnapshot(f, g_mainThreadId, "Main Game Thread (at crash time)", true, false);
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


static void* g_origBlendAnimation = nullptr;

// Code cave for the inline NULL-clump guard at 0x004D4636.
// Written as raw x86 machine code, allocated with VirtualAlloc(PAGE_EXECUTE_READWRITE).
uint8_t* g_blendAnimCave = nullptr;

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

extern "C" __declspec(dllexport) int Moduri_GetDrawDistance()
{
    return g_nDrawDistance;
}

extern "C" __declspec(dllexport) void Moduri_SetDrawDistance(int percent)
{
    ApplyDrawDistancePercent(percent, true);
}


// ----------------------------------------------------------------------------
// Initialization Thread & DllMain
// ----------------------------------------------------------------------------
static DWORD WINAPI InitThread(LPVOID /*param*/)
{
    // Always install lightweight crash reporter (writes <GTA_Root>\moduri_crash.log only on fatal crash)
    g_prevCrashFilter = SetUnhandledExceptionFilter(SampFixesCrashLogger);
    if (!g_hHangWatchdogThread)
        g_hHangWatchdogThread = CreateThread(nullptr, 0, HangWatchdogThread, nullptr, 0, nullptr);

    Log("[SampFixes] v1.0 loaded (dir=%s)\n", g_moduleDir);
    EnsureNvidiaThreadedOptDisabled();
    InstallD3D9ResetNullGuards();
    InstallHighFpsAimWalkFix();
    InstallSwingingChassisFpsFix();
    if (g_bFixVideoMode)
        InstallD3D9VideoAndResetFixes();

    // Wait briefly (up to 3s) for samp.dll so SA-MP startup hooks settle first;
    // in Singleplayer (no samp.dll), continue and install all pure-GTA SA fixes!
    HMODULE hSamp = nullptr;
    for (int i = 0; i < 60 && !g_bShuttingDown; ++i)
    {
        hSamp = GetModuleHandleA("samp.dll");
        if (hSamp) break;
        Sleep(50);
    }

    if (g_bShuttingDown)
        return 0;

    if (hSamp)
    {
        // Give samp.dll a moment to complete PE relocation/init if just loaded
        Sleep(150);
        if (g_bShuttingDown) return 0;

        if (ResolveSampOffsets(hSamp))
        {
            InitSampFpsUnlock(hSamp);

            // 1. CObject::Render (0x0059F180) MaterialText bridge (SA-MP only)
            InstallMaterialTextBridge();
        }
    }
    else
    {
        Log("[SampFixes] samp.dll not detected; running in Singleplayer mode (pure-GTA fixes).\n");
    }

    // 2. HUD, radio, bullet traces/holes & bicycle lights (works in SA-MP & Singleplayer)
    InstallVisualFixes();

    // 2b. Proper Shaders Night Water Fog/Color Fix
    InstallNightWaterFix();

    // 2c. Live transparent ESC menu (SA-MP), camera zoom memory, auto radar/HUD & Car Speed FPS Fix
    InstallPauseAndAntiAfkFixes();

    // 2d. Native Weapons on Back ("Arme pe spate")
    InstallWeaponsOnBack();

    // 2e. Native ESC Map Zoom Fix (smooth, fast mouse-wheel zoom on ESC -> Map)
    if (g_bMapZoomFix)
    {
        for (int i = 0; i < 60 && !g_bShuttingDown; ++i)
        {
            if (EnsureMapZoomWndProcHook()) break;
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

    // 4. Built-in /recon [seconds] + smart disconnect helper & standalone /q font cleanup (SA-MP only)
    if (hSamp)
    {
        InstallReconFeature(hSamp);
        InstallSampQuitFontCleanup(hSamp);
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
        LoadConfig();
        InstallMultiprocessFixEarly();
        InstallWindFarmIdeHookEarly();
        if (g_bFixVideoMode || g_bDisableFrameLimiter || g_bDisableNvidiaThreadedOpt)
            InstallStartupVideoModeHookEarly();

        // Pin DLL in memory so ModLoader's gta3.std.asi FreeLibrary on shutdown
        // can NEVER unmap our code while InitThread or GTA hooks are still alive.
        PinModuleSafe(hModule);
        InstallFreeLibraryGuardEarly();
        PinCriticalProxyModules();

        // Install inline NULL-clump guard at 0x004D4636 (inside CAnimManager::BlendAnimation)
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
        if (g_hHangWatchdogThread)
        {
            CloseHandle(g_hHangWatchdogThread);
            g_hHangWatchdogThread = nullptr;
        }
    }
    return TRUE;
}
