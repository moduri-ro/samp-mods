#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <objidl.h>
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <vector>
#include <unordered_map>
#include "Config.h"
#include "PetBridge.h"
#include "SettingsMenu.h"
#include "WorldProps.h"
#include "../../../shared/ModuriD3D9ResetHook.h"

#pragma comment(linker, "/EXPORT:hdacc_info=_hdacc_info@0")

extern "C" __declspec(dllexport) const char* __stdcall hdacc_info()
{
    return "HDacc.asi v1.0 by moduri.ro - HD SA-MP Accessories & Per-Skin Positioning";
}

// ============================================================================
// HDacc.asi by moduri.ro
//
// Standalone SA-MP HD Accessories Plugin (no d3dx9_43.dll dependency):
//   - Replaces SA-MP Parrot models (19078 TheParrot1 & 19079 TheParrot2) with
//     HD 17,430-tri meshes & 1024x1024 textures loaded from HDacc\parrot\
//     plus left-wing wave animation & random double/triple eye blinking.
//   - Replaces SA-MP Santa Hat models (19064 SantaHat1, 19065 SantaHat2,
//     19066 SantaHat3) with HD knitted + fluffy-fur mesh & 1024px RGBA
//     texture loaded from HDacc\santahat\.
//   - Includes per-skin live Position Editor (saved to acc_positions.ini).
// ============================================================================

static HMODULE        g_hSelf         = nullptr;
static HANDLE         g_hInitThread   = nullptr;
static volatile LONG  g_bShuttingDown = 0;

static char g_moduleDir[MAX_PATH] = {};
static char g_gameRoot[MAX_PATH]  = {};
static char g_logPath[MAX_PATH]   = {};

static IDirect3DTexture9*   g_pParrotOpenTex   = nullptr;
static IDirect3DTexture9*   g_pParrotBlinkTex  = nullptr;
static uint32_t             g_parrotTexW       = 1024;
static uint32_t             g_parrotTexH       = 1024;
static bool                 g_bTexAttempted    = false;

static IDirect3DTexture9*   g_pSantaHatTex     = nullptr;
static uint32_t             g_santaTexW        = 1024;
static uint32_t             g_santaTexH        = 1024;
static bool                 g_bSantaTexAttempted = false;

static IDirect3DTexture9*   g_pXmasTreeTex     = nullptr;
static uint32_t             g_xmasTexW         = 2048;
static uint32_t             g_xmasTexH         = 2048;
static bool                 g_bXmasTexAttempted = false;

static void* g_origRwD3D9SetTexture      = nullptr;
static void* g_origRwTextureSetName      = nullptr;
static void* g_origLoadAtomicFile        = nullptr;
static void* g_origVanillaAtomicRenderCB = nullptr;
static void* g_origPSMapRenderCB         = nullptr;

constexpr uint8_t RW_RASTERFORMAT_888  = 0x05;
constexpr uint8_t RW_RASTERFORMAT_8888 = 0x06;

struct RwRasterPartial
{
    RwRasterPartial* parent;
    uint8_t*         cpPixels;
    uint8_t*         palette;
    int32_t          width;
    int32_t          height;
    int32_t          depth;
    int32_t          stride;
    int16_t          u, v;
    uint8_t          cType;
    uint8_t          cFlags;
    uint8_t          privateFlags;
    uint8_t          cFormat;
    uint8_t*         originalPixels;
    int32_t          originalWidth;
    int32_t          originalHeight;
    int32_t          originalStride;
    IDirect3DTexture9* pD3DTex;
};

struct RwTexturePartial
{
    RwRasterPartial* raster;
    void*            txd;
    void*            inDictNext;
    void*            inDictPrev;
    char             name[32];
    char             mask[32];
    uint32_t         filterAddressing;
    int32_t          refCount;
};

struct RpMaterialPartial
{
    RwTexturePartial* texture;
    uint32_t          color;
};

struct RwMemoryRaw
{
    const void* start;
    uint32_t    length;
};

using RwD3D9SetTextureFn = int (__cdecl*)(void* rwTexture, uint32_t stage);
using RwTextureSetNameFn = RwTexturePartial* (__cdecl*)(RwTexturePartial*, const char*);
using RwStreamOpenFn     = void* (__cdecl*)(int type, int accessType, const void* pData);
using RwStreamCloseFn    = int (__cdecl*)(void* stream, void* pData);
using LoadAtomicFileFn   = void (__cdecl*)(void* stream, uint32_t modelIndex);
using RwD3D9RenderCBFn   = void (__cdecl*)(void* repEntry, void* object, uint8_t type, uint32_t flags);

// ----------------------------------------------------------------------------
// Logging, Paths & Config
// ----------------------------------------------------------------------------
static bool IsLikelyUserPtr(const void* p)
{
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return (v >= 0x00010000u && v < 0xFFFE0000u);
}

static void Log(const char* fmt, ...)
{
    if (!Config::GetEnableLog() || !g_logPath[0])
        return;
    FILE* f = fopen(g_logPath, "a");
    if (!f)
        return;
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fclose(f);
}

static void InitModulePaths()
{
    char path[MAX_PATH] = {};
    if (GetModuleFileNameA(g_hSelf, path, MAX_PATH))
    {
        if (char* slash = strrchr(path, '\\'))
        {
            size_t len = static_cast<size_t>(slash - path);
            if (len < sizeof(g_moduleDir))
            {
                memcpy(g_moduleDir, path, len);
                g_moduleDir[len] = '\0';
            }
        }
    }
    if (!g_moduleDir[0])
        strcpy_s(g_moduleDir, ".");

    char exePath[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exePath, MAX_PATH))
    {
        if (char* slash = strrchr(exePath, '\\'))
        {
            size_t len = static_cast<size_t>(slash - exePath);
            if (len < sizeof(g_gameRoot))
            {
                memcpy(g_gameRoot, exePath, len);
                g_gameRoot[len] = '\0';
            }
        }
    }

    snprintf(g_logPath, sizeof(g_logPath), "%s\\HDacc.log", g_moduleDir);
}

static bool FileExists(const char* p)
{
    DWORD a = GetFileAttributesA(p);
    return (a != INVALID_FILE_ATTRIBUTES) && ((a & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

static bool ResolveAssetPath(const char* relPath, char* outPath, size_t cap)
{
    if (!relPath || !outPath || cap == 0)
        return false;

    snprintf(outPath, cap, "%s\\HDacc\\%s", g_moduleDir, relPath);
    if (FileExists(outPath)) return true;

    snprintf(outPath, cap, "%s\\%s", g_moduleDir, relPath);
    if (FileExists(outPath)) return true;

    snprintf(outPath, cap, "%s\\HDPets\\%s", g_moduleDir, relPath);
    if (FileExists(outPath)) return true;

    if (g_gameRoot[0])
    {
        snprintf(outPath, cap, "%s\\HDacc\\%s", g_gameRoot, relPath);
        if (FileExists(outPath)) return true;

        snprintf(outPath, cap, "%s\\HDPets\\%s", g_gameRoot, relPath);
        if (FileExists(outPath)) return true;
    }

    outPath[0] = '\0';
    return false;
}

static bool ReadFileBytes(const char* path, std::vector<uint8_t>& out)
{
    out.clear();
    FILE* f = fopen(path, "rb");
    if (!f)
        return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 64 * 1024 * 1024)
    {
        fclose(f);
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    size_t readBytes = fread(out.data(), 1, static_cast<size_t>(sz), f);
    fclose(f);
    if (readBytes != static_cast<size_t>(sz))
    {
        out.clear();
        return false;
    }
    return true;
}

// ----------------------------------------------------------------------------
// Pattern Scanning & Cross-Module Thread-Safe x86 Jump Hook
// ----------------------------------------------------------------------------
static const uint8_t* FindPattern(const uint8_t* start, size_t size, const uint8_t* pat, const char* mask)
{
    size_t patLen = strlen(mask);
    if (!start || size < patLen)
        return nullptr;
    for (size_t i = 0; i <= size - patLen; ++i)
    {
        bool match = true;
        for (size_t j = 0; j < patLen; ++j)
        {
            if (mask[j] != '?' && start[i + j] != pat[j])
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
// GDI+ Texture Loader (PNG / JPG -> D3DPOOL_MANAGED D3DFMT_X8R8G8B8 w/ Mipmaps)
// ----------------------------------------------------------------------------
namespace TexLoader
{
    struct GdiplusStartupInputRaw
    {
        UINT32 GdiplusVersion;
        void*  DebugEventCallback;
        BOOL   SuppressBackgroundThread;
        BOOL   SuppressExternalCodecs;
    };

    struct BitmapDataRaw
    {
        UINT     Width;
        UINT     Height;
        INT      Stride;
        INT      PixelFormat;
        void*    Scan0;
        UINT_PTR Reserved;
    };

    struct RectRaw
    {
        INT X, Y, Width, Height;
    };

    using CreateStreamOnHGlobalFn  = HRESULT (WINAPI*)(HGLOBAL, BOOL, IStream**);
    using GdiplusStartupFn         = int (__stdcall*)(ULONG_PTR*, const GdiplusStartupInputRaw*, void*);
    using GdiplusShutdownFn        = void (__stdcall*)(ULONG_PTR);
    using GdipCreateBitmapStreamFn = int (__stdcall*)(IStream*, void**);
    using GdipGetImageDimFn        = int (__stdcall*)(void*, UINT*);
    using GdipBitmapLockBitsFn     = int (__stdcall*)(void*, const RectRaw*, UINT, INT, BitmapDataRaw*);
    using GdipBitmapUnlockBitsFn   = int (__stdcall*)(void*, BitmapDataRaw*);
    using GdipDisposeImageFn       = int (__stdcall*)(void*);

    static IDirect3DTexture9* CreateManagedFromFile(IDirect3DDevice9* pDev, const char* filePath,
                                                    uint32_t* outW, uint32_t* outH, bool keepAlpha = false)
    {
        if (!pDev || !IsLikelyUserPtr(pDev) || !filePath || !filePath[0])
            return nullptr;

        std::vector<uint8_t> bytes;
        if (!ReadFileBytes(filePath, bytes) || bytes.empty())
            return nullptr;

        HMODULE hOle32 = GetModuleHandleA("ole32.dll");
        if (!hOle32) hOle32 = LoadLibraryA("ole32.dll");
        HMODULE hGdip = GetModuleHandleA("gdiplus.dll");
        if (!hGdip) hGdip = LoadLibraryA("gdiplus.dll");
        if (!hOle32 || !hGdip)
            return nullptr;

        auto pCreateStream = reinterpret_cast<CreateStreamOnHGlobalFn>(GetProcAddress(hOle32, "CreateStreamOnHGlobal"));
        auto pStartup      = reinterpret_cast<GdiplusStartupFn>(GetProcAddress(hGdip, "GdiplusStartup"));
        auto pShutdown     = reinterpret_cast<GdiplusShutdownFn>(GetProcAddress(hGdip, "GdiplusShutdown"));
        auto pCreateBmp    = reinterpret_cast<GdipCreateBitmapStreamFn>(GetProcAddress(hGdip, "GdipCreateBitmapFromStream"));
        auto pGetW         = reinterpret_cast<GdipGetImageDimFn>(GetProcAddress(hGdip, "GdipGetImageWidth"));
        auto pGetH         = reinterpret_cast<GdipGetImageDimFn>(GetProcAddress(hGdip, "GdipGetImageHeight"));
        auto pLockBits     = reinterpret_cast<GdipBitmapLockBitsFn>(GetProcAddress(hGdip, "GdipBitmapLockBits"));
        auto pUnlockBits   = reinterpret_cast<GdipBitmapUnlockBitsFn>(GetProcAddress(hGdip, "GdipBitmapUnlockBits"));
        auto pDispose      = reinterpret_cast<GdipDisposeImageFn>(GetProcAddress(hGdip, "GdipDisposeImage"));
        if (!pCreateStream || !pStartup || !pShutdown || !pCreateBmp || !pGetW || !pGetH ||
            !pLockBits || !pUnlockBits || !pDispose)
            return nullptr;

        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
        if (!hMem)
            return nullptr;
        void* pMem = GlobalLock(hMem);
        if (!pMem)
        {
            GlobalFree(hMem);
            return nullptr;
        }
        memcpy(pMem, bytes.data(), bytes.size());
        GlobalUnlock(hMem);

        IStream* pStream = nullptr;
        if (FAILED(pCreateStream(hMem, TRUE, &pStream)) || !pStream)
        {
            GlobalFree(hMem);
            return nullptr;
        }

        ULONG_PTR token = 0;
        GdiplusStartupInputRaw gsi = { 1, nullptr, FALSE, FALSE };
        if (pStartup(&token, &gsi, nullptr) != 0)
        {
            pStream->Release();
            return nullptr;
        }

        void* gpBmp = nullptr;
        IDirect3DTexture9* pTex = nullptr;
        if (pCreateBmp(pStream, &gpBmp) == 0 && gpBmp)
        {
            UINT imgW = 0, imgH = 0;
            if (pGetW(gpBmp, &imgW) == 0 && pGetH(gpBmp, &imgH) == 0 &&
                imgW > 0 && imgH > 0 && imgW <= 4096 && imgH <= 4096)
            {
                RectRaw rc = { 0, 0, static_cast<INT>(imgW), static_cast<INT>(imgH) };
                BitmapDataRaw bd = {};
                constexpr INT kPixelFormat32bppARGB = 0x0026200A;
                if (pLockBits(gpBmp, &rc, 1, kPixelFormat32bppARGB, &bd) == 0 && bd.Scan0)
                {
                    const D3DFORMAT fmt = keepAlpha ? D3DFMT_A8R8G8B8 : D3DFMT_X8R8G8B8;
                    if (SUCCEEDED(pDev->CreateTexture(imgW, imgH, 0, 0, fmt, D3DPOOL_MANAGED, &pTex, nullptr)) && pTex)
                    {
                        const UINT numLevels = pTex->GetLevelCount();
                        std::vector<uint32_t> curBuf(imgW * imgH);
                        const uint8_t* srcBase = reinterpret_cast<const uint8_t*>(bd.Scan0);
                        for (UINT y = 0; y < imgH; ++y)
                        {
                            const uint8_t* row = srcBase + static_cast<ptrdiff_t>(y) * bd.Stride;
                            memcpy(&curBuf[y * imgW], row, imgW * 4);
                        }

                        UINT curW = imgW, curH = imgH;
                        for (UINT lvl = 0; lvl < numLevels; ++lvl)
                        {
                            D3DLOCKED_RECT lr = {};
                            if (SUCCEEDED(pTex->LockRect(lvl, &lr, nullptr, 0)))
                            {
                                uint8_t* dst = reinterpret_cast<uint8_t*>(lr.pBits);
                                for (UINT y = 0; y < curH; ++y)
                                    memcpy(dst + static_cast<size_t>(y) * lr.Pitch, &curBuf[y * curW], curW * 4);
                                pTex->UnlockRect(lvl);
                            }
                            if (lvl + 1 >= numLevels || (curW <= 1 && curH <= 1))
                                break;

                            UINT nextW = (curW > 1) ? (curW / 2) : 1;
                            UINT nextH = (curH > 1) ? (curH / 2) : 1;
                            std::vector<uint32_t> nextBuf(nextW * nextH);
                            for (UINT y = 0; y < nextH; ++y)
                            {
                                UINT y0 = y * 2;
                                UINT y1 = (y0 + 1 < curH) ? (y0 + 1) : y0;
                                for (UINT x = 0; x < nextW; ++x)
                                {
                                    UINT x0 = x * 2;
                                    UINT x1 = (x0 + 1 < curW) ? (x0 + 1) : x0;
                                    uint32_t p00 = curBuf[y0 * curW + x0];
                                    uint32_t p10 = curBuf[y0 * curW + x1];
                                    uint32_t p01 = curBuf[y1 * curW + x0];
                                    uint32_t p11 = curBuf[y1 * curW + x1];
                                    uint32_t b = (((p00 & 0xFF) + (p10 & 0xFF) + (p01 & 0xFF) + (p11 & 0xFF) + 2) >> 2);
                                    uint32_t g = ((((p00 >> 8) & 0xFF) + ((p10 >> 8) & 0xFF) + ((p01 >> 8) & 0xFF) + ((p11 >> 8) & 0xFF) + 2) >> 2);
                                    uint32_t r = ((((p00 >> 16) & 0xFF) + ((p10 >> 16) & 0xFF) + ((p01 >> 16) & 0xFF) + ((p11 >> 16) & 0xFF) + 2) >> 2);
                                    uint32_t a = 0xFFu;
                                    if (keepAlpha)
                                    {
                                        uint32_t a0 = (p00 >> 24) & 0xFF, a1 = (p10 >> 24) & 0xFF;
                                        uint32_t a2 = (p01 >> 24) & 0xFF, a3 = (p11 >> 24) & 0xFF;
                                        uint32_t avgA = (a0 + a1 + a2 + a3 + 2) >> 2;
                                        uint32_t maxA = (a0 > a1) ? a0 : a1;
                                        if (a2 > maxA) maxA = a2;
                                        if (a3 > maxA) maxA = a3;
                                        // Preserve alpha coverage on thin fur tufts across mip levels
                                        a = (avgA + maxA + 1) >> 1;
                                    }
                                    nextBuf[y * nextW + x] = (a << 24) | (r << 16) | (g << 8) | b;
                                }
                            }
                            curBuf.swap(nextBuf);
                            curW = nextW;
                            curH = nextH;
                        }
                        if (outW) *outW = imgW;
                        if (outH) *outH = imgH;
                    }
                    pUnlockBits(gpBmp, &bd);
                }
            }
            pDispose(gpBmp);
        }

        pShutdown(token);
        pStream->Release();
        return pTex;
    }
}

static void EnsureParrotTexturesLoaded(IDirect3DDevice9* pDev)
{
    if (g_pParrotOpenTex || g_bTexAttempted || !pDev || !IsLikelyUserPtr(pDev))
        return;
    g_bTexAttempted = true;

    char openPath[MAX_PATH] = {}, blinkPath[MAX_PATH] = {};
    if (!ResolveAssetPath("parrot\\tony.png", openPath, sizeof(openPath)))
        ResolveAssetPath("parrot\\tony.jpg", openPath, sizeof(openPath));
    if (openPath[0])
    {
        g_pParrotOpenTex = TexLoader::CreateManagedFromFile(pDev, openPath, &g_parrotTexW, &g_parrotTexH);
        Log("[HDPets] Loaded open texture %s (%ux%u -> %p)\n",
            openPath, g_parrotTexW, g_parrotTexH, g_pParrotOpenTex);
    }

    if (g_pParrotOpenTex)
    {
        if (!ResolveAssetPath("parrot\\tony_blink.png", blinkPath, sizeof(blinkPath)))
            ResolveAssetPath("parrot\\tony_blink.jpg", blinkPath, sizeof(blinkPath));
        if (blinkPath[0])
        {
            uint32_t bw = 0, bh = 0;
            g_pParrotBlinkTex = TexLoader::CreateManagedFromFile(pDev, blinkPath, &bw, &bh);
            Log("[HDPets] Loaded blink texture %s (%ux%u -> %p)\n",
                blinkPath, bw, bh, g_pParrotBlinkTex);
        }
    }
}

// ----------------------------------------------------------------------------
// Random Rapid Double/Triple Eye Blink State Machine (0 ms texture pointer swap)
// ----------------------------------------------------------------------------
static uint32_t NextRand(uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static bool ShouldParrotBlinkNow(bool isOffscreenCam)
{
    if (!Config::GetEnableParrot() || !Config::GetParrotEyeBlink() || !g_pParrotBlinkTex || isOffscreenCam)
        return false;
    if (*reinterpret_cast<const uint8_t*>(0x00B7CB49) != 0) // CTimer::m_UserPause
        return false;

    static uint32_t s_rng = 0;
    static uint32_t s_stateEndMs = 0;
    static int      s_blinksLeft = 0;
    static bool     s_isClosed   = false;

    const uint32_t nowMs = *reinterpret_cast<const uint32_t*>(0x00B7CB84);
    if (s_rng == 0)
    {
        s_rng = GetTickCount() ^ 0xA519B3C7u;
        if (s_rng == 0) s_rng = 0x12345678u;
        s_stateEndMs = nowMs + 2200u + (NextRand(s_rng) % 2400u);
        return false;
    }

    if (static_cast<int32_t>(nowMs - s_stateEndMs) >= 0)
    {
        if (!s_isClosed && s_blinksLeft == 0)
        {
            // Start a rapid 2- or 3-blink burst
            s_blinksLeft = (NextRand(s_rng) % 100u < 45u) ? 3 : 2;
            s_isClosed   = true;
            s_stateEndMs = nowMs + 95u + (NextRand(s_rng) % 30u); // 95-125ms closed
        }
        else if (s_isClosed)
        {
            s_isClosed = false;
            --s_blinksLeft;
            if (s_blinksLeft > 0)
                s_stateEndMs = nowMs + 100u + (NextRand(s_rng) % 35u); // 100-135ms gap between quick blinks
            else
                s_stateEndMs = nowMs + 3200u + (NextRand(s_rng) % 3600u); // 3.2-6.8s idle wait
        }
        else
        {
            // Re-close for next rapid blink inside burst
            s_isClosed   = true;
            s_stateEndMs = nowMs + 95u + (NextRand(s_rng) % 30u);
        }
    }

    return s_isClosed;
}

static void EnsureSantaTextureLoaded(IDirect3DDevice9* pDev)
{
    if (g_pSantaHatTex || g_bSantaTexAttempted || !pDev || !IsLikelyUserPtr(pDev))
        return;
    g_bSantaTexAttempted = true;

    char hatPath[MAX_PATH] = {};
    if (ResolveAssetPath("santahat\\santahat.png", hatPath, sizeof(hatPath)))
    {
        g_pSantaHatTex = TexLoader::CreateManagedFromFile(pDev, hatPath, &g_santaTexW, &g_santaTexH, false);
        Log("[HDacc] Loaded Santa Hat texture %s (%ux%u -> %p)\n",
            hatPath, g_santaTexW, g_santaTexH, g_pSantaHatTex);
    }
}

static bool IsSantaHatTextureName(const char* name)
{
    if (!name) return false;
    return (_strnicmp(name, "santahat1", 32) == 0 ||
            _strnicmp(name, "santahat2", 32) == 0 ||
            _strnicmp(name, "santahat3", 32) == 0);
}

static void EnsureXmasTreeTextureLoaded(IDirect3DDevice9* pDev)
{
    if (g_pXmasTreeTex || g_bXmasTexAttempted || !pDev || !IsLikelyUserPtr(pDev))
        return;
    g_bXmasTexAttempted = true;

    char treePath[MAX_PATH] = {};
    if (ResolveAssetPath("xmastree\\xmastree.png", treePath, sizeof(treePath)))
    {
        g_pXmasTreeTex = TexLoader::CreateManagedFromFile(pDev, treePath, &g_xmasTexW, &g_xmasTexH, false);
        Log("[HDacc] Loaded Xmas Tree texture %s (%ux%u -> %p)\n",
            treePath, g_xmasTexW, g_xmasTexH, g_pXmasTreeTex);
    }
}

static bool IsXmasTreeTextureName(const char* name)
{
    if (!name) return false;
    return (_strnicmp(name, "Foil1-128x128", 32) == 0);
}

static bool TryUpdateAccessoryTexture(RwTexturePartial* tex, bool isOffscreenCam, bool* outIsParrot, bool* outIsSanta)
{
    if (g_bShuttingDown || !tex || !IsLikelyUserPtr(tex))
        return false;

    bool matchedParrot = false;
    bool matchedSanta  = false;
    bool matchedTree   = false;
    __try {
        if (Config::GetEnableParrot() && tex->name[0] == 't' && strncmp(tex->name, "tony", 32) == 0)
            matchedParrot = true;
        else if (Config::GetEnableSantaHat() && (tex->name[0] == 's' || tex->name[0] == 'S') && IsSantaHatTextureName(tex->name))
            matchedSanta = true;
        else if (Config::GetEnableXmasTree() && (tex->name[0] == 'f' || tex->name[0] == 'F') && IsXmasTreeTextureName(tex->name))
            matchedTree = true;

        if (!matchedParrot && !matchedSanta && !matchedTree)
            return false;

        RwRasterPartial* raster = tex->raster;
        if (!raster || !IsLikelyUserPtr(raster))
        {
            if (outIsParrot) *outIsParrot |= matchedParrot;
            if (outIsSanta)  *outIsSanta  |= matchedSanta;
            return true;
        }

        IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        IDirect3DTexture9* desired = nullptr;
        uint32_t tw = 1024, th = 1024;
        uint8_t rwFmt = RW_RASTERFORMAT_888;
        uint8_t hasAlphaFlag = 0;

        if (matchedParrot)
        {
            EnsureParrotTexturesLoaded(pDev);
            if (g_pParrotOpenTex)
            {
                desired = ShouldParrotBlinkNow(isOffscreenCam) ? g_pParrotBlinkTex : g_pParrotOpenTex;
                if (!desired) desired = g_pParrotOpenTex;
                tw = g_parrotTexW;
                th = g_parrotTexH;
                rwFmt = RW_RASTERFORMAT_888;
                hasAlphaFlag = 0;
            }
        }
        else if (matchedSanta)
        {
            EnsureSantaTextureLoaded(pDev);
            if (g_pSantaHatTex)
            {
                desired = g_pSantaHatTex;
                tw = g_santaTexW;
                th = g_santaTexH;
                rwFmt = RW_RASTERFORMAT_888;
                hasAlphaFlag = 0;
            }
        }
        else if (matchedTree)
        {
            EnsureXmasTreeTextureLoaded(pDev);
            if (g_pXmasTreeTex)
            {
                desired = g_pXmasTreeTex;
                tw = g_xmasTexW;
                th = g_xmasTexH;
                rwFmt = RW_RASTERFORMAT_888;
                hasAlphaFlag = 0;
            }
        }

        if (desired && raster->pD3DTex != desired)
        {
            if (raster->pD3DTex && IsLikelyUserPtr(raster->pD3DTex))
                raster->pD3DTex->Release();
            desired->AddRef();
            raster->pD3DTex = desired;
            raster->width   = static_cast<int32_t>(tw);
            raster->height  = static_cast<int32_t>(th);
            raster->depth   = 32;
            raster->stride  = static_cast<int32_t>(tw * 4);
            raster->cFormat = static_cast<uint8_t>((raster->cFormat & 0xF0u) | rwFmt);
            tex->filterAddressing = (tex->filterAddressing & ~0xFFu) | 0x06u; // rwFILTERMIPLINEAR

            // Mark RenderWare D3D9 raster alpha flag so VanillaRenderCB / ProperShaders recognize 8888 alpha
            const int32_t rwD3D9RasOff = *reinterpret_cast<const int32_t*>(0x00B4E9E0);
            if (rwD3D9RasOff > 0 && rwD3D9RasOff < 0x200)
                *(reinterpret_cast<uint8_t*>(raster) + rwD3D9RasOff + 8) = hasAlphaFlag;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (outIsParrot) *outIsParrot |= matchedParrot;
    if (outIsSanta)  *outIsSanta  |= matchedSanta;
    return matchedParrot || matchedSanta || matchedTree;
}

static inline uint8_t GetAccConfigMask()
{
    return static_cast<uint8_t>(
        (Config::GetEnableParrot()   ? 1u : 0u) |
        (Config::GetEnableSantaHat() ? 2u : 0u) |
        (Config::GetEnableXmasTree() ? 4u : 0u));
}

static inline bool CouldBeAccTexFirstChar(char c)
{
    return (c == 't' || c == 's' || c == 'S' || c == 'f' || c == 'F');
}

struct NonAccTexCacheSlot
{
    const void* tex;
    uint32_t    name4;
    uint8_t     cfgMask;
};

struct NonAccRepCacheSlot
{
    const void* repEntry;
    uint32_t    serialNumber;
    int32_t     numMeshes;
    uint8_t     cfgMask;
};

constexpr size_t kNonAccTexCacheSize = 1024u;
constexpr size_t kNonAccRepCacheSize = 2048u;
static NonAccTexCacheSlot g_nonAccTexCache[kNonAccTexCacheSize] = {};
static NonAccRepCacheSlot g_nonAccRepCache[kNonAccRepCacheSize] = {};

static inline size_t HashPtr(const void* p, size_t mask)
{
    const uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return ((v >> 4) ^ (v >> 13)) & mask;
}

static void ClearAccNegativeCaches()
{
    memset(g_nonAccTexCache, 0, sizeof(g_nonAccTexCache));
    memset(g_nonAccRepCache, 0, sizeof(g_nonAccRepCache));
}

static void TryUpdateRepEntryAccTextures(void* repEntry, bool isOffscreenCam, bool* outIsParrot, bool* outIsSanta)
{
    if (outIsParrot) *outIsParrot = false;
    if (outIsSanta)  *outIsSanta  = false;
    const uint8_t cfgMask = GetAccConfigMask();
    if (cfgMask == 0 || g_bShuttingDown || !repEntry || !IsLikelyUserPtr(repEntry))
        return;

    const size_t cacheIdx = HashPtr(repEntry, kNonAccRepCacheSize - 1u);
    NonAccRepCacheSlot& slot = g_nonAccRepCache[cacheIdx];
    uint8_t* hdr = reinterpret_cast<uint8_t*>(repEntry) + 0x18;

    // Fast path: skip mesh loop & SEH frame for non-accessory map/building geometries
    if (slot.repEntry == repEntry && slot.cfgMask == cfgMask)
    {
        const uint32_t ser = *reinterpret_cast<const uint32_t*>(hdr + 0x00);
        const int32_t  cnt = *reinterpret_cast<const int32_t*>(hdr + 0x04);
        if (slot.serialNumber == ser && slot.numMeshes == cnt)
            return;
    }

    uint32_t serialNumber = 0;
    int32_t  numMeshes    = 0;
    bool     matchedAny   = false;
    bool     validHeader  = false;

    __try {
        serialNumber = *reinterpret_cast<const uint32_t*>(hdr + 0x00);
        numMeshes    = *reinterpret_cast<const int32_t*>(hdr + 0x04);
        if (numMeshes <= 0 || numMeshes > 64)
            return;
        validHeader = true;
        for (int32_t i = 0; i < numMeshes; ++i)
        {
            uint8_t* inst = hdr + 0x40 + i * 0x24;
            RpMaterialPartial* mat = *reinterpret_cast<RpMaterialPartial**>(inst + 0x08);
            if (mat && IsLikelyUserPtr(mat))
            {
                RwTexturePartial* tex = mat->texture;
                if (tex && IsLikelyUserPtr(tex) && CouldBeAccTexFirstChar(tex->name[0]))
                {
                    if (TryUpdateAccessoryTexture(tex, isOffscreenCam, outIsParrot, outIsSanta))
                        matchedAny = true;
                }
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }

    if (validHeader && !matchedAny)
    {
        slot.repEntry     = repEntry;
        slot.serialNumber = serialNumber;
        slot.numMeshes    = numMeshes;
        slot.cfgMask      = cfgMask;
    }
}

// ----------------------------------------------------------------------------
// Accessory Mesh Vertex Animation (Parrot Wing + Santa Hat Tail/Pom Physics)
// ----------------------------------------------------------------------------
struct AccResEntryInfo
{
    uint32_t                     serialNumber;
    IDirect3DVertexBuffer9*      pVB;
    uint32_t                     vbOffset;
    uint32_t                     vbStride;
    IDirect3DVertexDeclaration9* pDecl;
    uint32_t                     numVerts;
    int32_t                      normalOffset;
    int32_t                      texOffset;
};

struct AnimatedAccVert
{
    uint32_t index;
    float    rx, ry, rz;
    float    rnx, rny, rnz;
    float    weight;
};

struct ParrotWingCacheEntry
{
    uint32_t                     serialNumber = 0;
    IDirect3DVertexBuffer9*      pVB          = nullptr;
    uint32_t                     vbOffset     = 0;
    uint32_t                     vbStride     = 0;
    uint32_t                     numVerts     = 0;
    int32_t                      normalOffset = -1;
    float                        pivUp        = 0.079f;
    float                        pivSide      = -0.052f;
    float                        lastAngle    = 0.0f;
    std::vector<AnimatedAccVert> verts;
};

struct SantaTailCacheEntry
{
    uint32_t                     serialNumber = 0;
    IDirect3DVertexBuffer9*      pVB          = nullptr;
    uint32_t                     vbOffset     = 0;
    uint32_t                     vbStride     = 0;
    uint32_t                     numVerts     = 0;
    int32_t                      normalOffset = -1;
    float                        lastPitch    = 0.0f;
    float                        lastSway     = 0.0f;
    std::vector<AnimatedAccVert> verts;
};

static std::unordered_map<void*, ParrotWingCacheEntry> g_parrotWingCache;
static std::unordered_map<void*, SantaTailCacheEntry>  g_santaTailCache;

static float Clamp01(float x)
{
    return (x <= 0.0f) ? 0.0f : ((x >= 1.0f) ? 1.0f : x);
}

static float SmoothStep(float e0, float e1, float x)
{
    const float t = Clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

static float ComputeParrotWingWeight(float up, float fwd, float side)
{
    const float wSide = SmoothStep(-0.066f, -0.090f, side);
    if (wSide <= 0.001f) return 0.0f;
    const float wFwd = SmoothStep(-0.025f, 0.005f, fwd);
    if (wFwd <= 0.001f) return 0.0f;
    const float lowMetric = up - 0.30f * (-side - 0.070f);
    const float wLow = SmoothStep(0.034f, 0.056f, lowMetric);
    if (wLow <= 0.001f) return 0.0f;
    const float inCheekSide = 1.0f - SmoothStep(-0.095f, -0.106f, side);
    const float wHead = (1.0f - SmoothStep(0.084f, 0.095f, up) * inCheekSide)
                      * (1.0f - SmoothStep(0.106f, 0.113f, up));
    return wSide * wFwd * wLow * wHead;
}

static bool ReadResEntryInfoSafe(void* repEntry, AccResEntryInfo* out, uint32_t minVerts, uint32_t maxVerts)
{
    if (!repEntry || !out || !IsLikelyUserPtr(repEntry))
        return false;
    __try {
        uint8_t* hdr = reinterpret_cast<uint8_t*>(repEntry) + 0x18;
        out->serialNumber = *reinterpret_cast<uint32_t*>(hdr + 0x00);
        uint32_t numMeshes = *reinterpret_cast<uint32_t*>(hdr + 0x04);
        if (numMeshes == 0 || numMeshes > 64)
            return false;
        out->pVB      = *reinterpret_cast<IDirect3DVertexBuffer9**>(hdr + 0x10);
        out->vbOffset = *reinterpret_cast<uint32_t*>(hdr + 0x14);
        out->vbStride = *reinterpret_cast<uint32_t*>(hdr + 0x18);
        out->pDecl    = *reinterpret_cast<IDirect3DVertexDeclaration9**>(hdr + 0x34);
        out->numVerts = *reinterpret_cast<uint32_t*>(hdr + 0x3C);
        if (!out->pVB || !IsLikelyUserPtr(out->pVB) || !out->pDecl || !IsLikelyUserPtr(out->pDecl))
            return false;
        if (out->numVerts < minVerts || out->numVerts > maxVerts || out->vbStride < 12u || out->vbStride > 128u)
            return false;

        D3DVERTEXELEMENT9 elems[16];
        UINT numElems = 16;
        if (FAILED(out->pDecl->GetDeclaration(elems, &numElems)))
            return false;
        bool hasPos = false;
        out->normalOffset = -1;
        out->texOffset    = -1;
        for (UINT i = 0; i < numElems; ++i)
        {
            if (elems[i].Stream == 0xFF)
                break;
            if (elems[i].Stream == 0)
            {
                if (elems[i].Type == D3DDECLTYPE_FLOAT3)
                {
                    if (elems[i].Usage == D3DDECLUSAGE_POSITION && elems[i].Offset == 0)
                        hasPos = true;
                    else if (elems[i].Usage == D3DDECLUSAGE_NORMAL)
                        out->normalOffset = static_cast<int32_t>(elems[i].Offset);
                }
                else if (elems[i].Type == D3DDECLTYPE_FLOAT2 &&
                         elems[i].Usage == D3DDECLUSAGE_TEXCOORD && elems[i].UsageIndex == 0 &&
                         out->texOffset < 0)
                {
                    out->texOffset = static_cast<int32_t>(elems[i].Offset);
                }
            }
        }
        return hasPos;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool LockScanMinUpSafe(const AccResEntryInfo* info, float* outMinUp)
{
    void* pData = nullptr;
    __try {
        if (FAILED(info->pVB->Lock(info->vbOffset, info->numVerts * info->vbStride, &pData, D3DLOCK_READONLY)) || !pData)
            return false;
        float minUp = 1e9f;
        const uint8_t* base = reinterpret_cast<const uint8_t*>(pData);
        for (uint32_t i = 0; i < info->numVerts; ++i)
        {
            const float* pf = reinterpret_cast<const float*>(base + i * info->vbStride);
            const float up = pf[0] * 0.896f + pf[1] * 0.444f;
            if (up < minUp) minUp = up;
        }
        info->pVB->Unlock();
        *outMinUp = minUp;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        if (pData) info->pVB->Unlock();
        return false;
    }
}

static bool LockReadVertChunkSafe(const AccResEntryInfo* info, uint32_t startIdx, uint32_t count,
                                  float dUp, float dSide, AnimatedAccVert* outBuf, uint32_t* outFound)
{
    void* pData = nullptr;
    uint32_t found = 0;
    __try {
        const uint32_t byteOff = info->vbOffset + startIdx * info->vbStride;
        const uint32_t byteLen = count * info->vbStride;
        if (FAILED(info->pVB->Lock(byteOff, byteLen, &pData, D3DLOCK_READONLY)) || !pData)
            return false;
        const uint8_t* base = reinterpret_cast<const uint8_t*>(pData);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint8_t* vptr = base + i * info->vbStride;
            const float* pf = reinterpret_cast<const float*>(vptr);
            // Map neutral vanilla-anchored coordinates (minUp=-0.013, fwd=+0.030, side=0.000) into canonical wing mask
            const float up   = (pf[0] * 0.896f + pf[1] * 0.444f) - 0.007f - dUp;
            const float fwd  = (-pf[0] * 0.444f + pf[1] * 0.896f) - 0.004f;
            const float side = pf[2] - 0.012f - dSide;
            const float w = ComputeParrotWingWeight(up, fwd, side);
            if (w > 0.005f)
            {
                AnimatedAccVert& dst = outBuf[found++];
                dst.index = startIdx + i;
                dst.rx = pf[0]; dst.ry = pf[1]; dst.rz = pf[2];
                if (info->normalOffset >= 0)
                {
                    const float* nf = reinterpret_cast<const float*>(vptr + info->normalOffset);
                    dst.rnx = nf[0]; dst.rny = nf[1]; dst.rnz = nf[2];
                }
                else
                {
                    dst.rnx = 0.0f; dst.rny = 0.0f; dst.rnz = 1.0f;
                }
                dst.weight = w;
            }
        }
        info->pVB->Unlock();
        *outFound = found;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        if (pData) info->pVB->Unlock();
        return false;
    }
}

static bool LockWriteWingPoseSafe(const AccResEntryInfo* info, const AnimatedAccVert* verts, uint32_t count,
                                  float pivUp, float pivSide, float angleRad)
{
    if (!count)
        return true;
    void* pData = nullptr;
    __try {
        if (FAILED(info->pVB->Lock(info->vbOffset, info->numVerts * info->vbStride, &pData, 0)) || !pData)
            return false;
        uint8_t* base = reinterpret_cast<uint8_t*>(pData);
        const bool restExact = (fabsf(angleRad) < 0.0005f);
        for (uint32_t i = 0; i < count; ++i)
        {
            const AnimatedAccVert& v = verts[i];
            uint8_t* vptr = base + v.index * info->vbStride;
            float* pf = reinterpret_cast<float*>(vptr);
            if (restExact)
            {
                pf[0] = v.rx; pf[1] = v.ry; pf[2] = v.rz;
                if (info->normalOffset >= 0)
                {
                    float* nf = reinterpret_cast<float*>(vptr + info->normalOffset);
                    nf[0] = v.rnx; nf[1] = v.rny; nf[2] = v.rnz;
                }
            }
            else
            {
                const float a = angleRad * v.weight;
                const float ca = cosf(a);
                const float sa = sinf(a);
                const float up   =  v.rx * 0.896f + v.ry * 0.444f;
                const float fwd  = -v.rx * 0.444f + v.ry * 0.896f;
                const float ds = v.rz - pivSide;
                const float du = up   - pivUp;
                const float side2 = pivSide + ds * ca + du * sa;
                const float up2   = pivUp   - ds * sa + du * ca;
                pf[0] = up2 * 0.896f - fwd * 0.444f;
                pf[1] = up2 * 0.444f + fwd * 0.896f;
                pf[2] = side2;
                if (info->normalOffset >= 0)
                {
                    const float nup   =  v.rnx * 0.896f + v.rny * 0.444f;
                    const float nfwd  = -v.rnx * 0.444f + v.rny * 0.896f;
                    const float nside2 = v.rnz * ca + nup * sa;
                    const float nup2   = -v.rnz * sa + nup * ca;
                    const float len = sqrtf(nup2 * nup2 + nfwd * nfwd + nside2 * nside2);
                    const float inv = (len > 1e-6f) ? (1.0f / len) : 1.0f;
                    float* nf = reinterpret_cast<float*>(vptr + info->normalOffset);
                    nf[0] = (nup2 * 0.896f - nfwd * 0.444f) * inv;
                    nf[1] = (nup2 * 0.444f + nfwd * 0.896f) * inv;
                    nf[2] = nside2 * inv;
                }
            }
        }
        info->pVB->Unlock();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        if (pData) info->pVB->Unlock();
        return false;
    }
}

static float ReadLocalPlayerSpeedSqSafe()
{
    __try {
        const uint8_t* ped = *reinterpret_cast<const uint8_t* const*>(0x00B6F5F0);
        if (!ped || !IsLikelyUserPtr(ped))
            return 0.0f;
        const float vx = *reinterpret_cast<const float*>(ped + 0x44);
        const float vy = *reinterpret_cast<const float*>(ped + 0x48);
        return vx * vx + vy * vy;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0.0f;
    }
}

static float ComputeWingTargetAngle(bool isOffscreenCam)
{
    if (!Config::GetEnableParrot() || !Config::GetParrotWingAnim() || isOffscreenCam || *reinterpret_cast<const uint8_t*>(0x00B7CB49) != 0)
        return 0.0f;

    static uint32_t s_lastUpdateMs = 0;
    static uint32_t s_runPhaseMs   = 0;
    static float    s_runBlend     = 0.0f;
    static float    s_cachedAngle  = 0.0f;

    const uint32_t nowMs = *reinterpret_cast<const uint32_t*>(0x00B7CB84);
    if (s_lastUpdateMs == nowMs)
        return s_cachedAngle;

    uint32_t dtMs = (s_lastUpdateMs != 0 && nowMs >= s_lastUpdateMs) ? (nowMs - s_lastUpdateMs) : 16u;
    if (dtMs > 100u) dtMs = 100u;
    s_lastUpdateMs = nowMs;

    const float speedSq = ReadLocalPlayerSpeedSqSafe();
    const bool movingFast = (speedSq > 0.0018f);
    const float targetBlend = movingFast ? 1.0f : 0.0f;
    const float step = static_cast<float>(dtMs) / 260.0f;
    if (s_runBlend < targetBlend)
        s_runBlend = (s_runBlend + step > targetBlend) ? targetBlend : (s_runBlend + step);
    else if (s_runBlend > targetBlend)
        s_runBlend = (s_runBlend - step < targetBlend) ? targetBlend : (s_runBlend - step);

    float angleDeg = 0.0f;
    if (s_runBlend > 0.01f)
    {
        s_runPhaseMs += dtMs;
        const float tSec = static_cast<float>(s_runPhaseMs) * 0.001f;
        const float wave = sinf(tSec * 2.8f * 6.2831853f);
        const float rawDeg = (wave >= 0.0f) ? (wave * 24.0f) : (wave * 13.0f);
        angleDeg = rawDeg * s_runBlend;
    }
    else
    {
        s_runPhaseMs = 0;
        const uint32_t cycle = nowMs % 6200u;
        if (cycle < 1500u)
        {
            const float u = static_cast<float>(cycle) / 1500.0f;
            const float env = sinf(u * 3.14159265f);
            const float osc = sinf(u * 2.0f * 6.2831853f);
            const float rawDeg = (osc >= 0.0f) ? (osc * 22.0f) : (osc * 10.0f);
            angleDeg = rawDeg * env;
        }
    }

    s_cachedAngle = angleDeg * (3.14159265f / 180.0f);
    return s_cachedAngle;
}

static void UpdateParrotWingAnimation(void* repEntry, bool isParrot, bool isOffscreenCam)
{
    if (!Config::GetEnableParrot() || g_bShuttingDown || !isParrot)
        return;

    AccResEntryInfo info = {};
    if (!ReadResEntryInfoSafe(repEntry, &info, 11409u, 11409u))
        return;

    ParrotWingCacheEntry& entry = g_parrotWingCache[repEntry];
    if (entry.verts.empty() || entry.serialNumber != info.serialNumber ||
        entry.pVB != info.pVB || entry.vbOffset != info.vbOffset || entry.numVerts != info.numVerts)
    {
        float minUp = -0.013f;
        if (!LockScanMinUpSafe(&info, &minUp))
            return;

        const float dUp   = (minUp < -0.015f) ? (minUp + 0.013f) : 0.0f;
        const float dSide = (minUp < -0.015f) ? -0.004f : 0.0f;

        entry.serialNumber = info.serialNumber;
        entry.pVB          = info.pVB;
        entry.vbOffset     = info.vbOffset;
        entry.vbStride     = info.vbStride;
        entry.numVerts     = info.numVerts;
        entry.normalOffset = info.normalOffset;
        entry.pivUp        = 0.079f + dUp;
        entry.pivSide      = -0.052f + dSide;
        entry.lastAngle    = 0.0f;
        entry.verts.clear();
        entry.verts.reserve(960);

        constexpr uint32_t kChunk = 2048u;
        std::vector<AnimatedAccVert> tmp(kChunk);
        for (uint32_t start = 0; start < info.numVerts; start += kChunk)
        {
            const uint32_t cnt = (start + kChunk <= info.numVerts) ? kChunk : (info.numVerts - start);
            uint32_t found = 0;
            if (!LockReadVertChunkSafe(&info, start, cnt, dUp, dSide, tmp.data(), &found))
            {
                entry.verts.clear();
                return;
            }
            entry.verts.insert(entry.verts.end(), tmp.begin(), tmp.begin() + found);
        }
        Log("[HDPets] Snapshotted %u left-wing verts for repEntry=%p (minUp=%.4f, dUp=%.4f)\n",
            static_cast<unsigned>(entry.verts.size()), repEntry, minUp, dUp);
    }

    if (entry.verts.empty())
        return;

    const float targetAngle = ComputeWingTargetAngle(isOffscreenCam);
    const bool returningToZero = (fabsf(targetAngle) < 0.0005f && fabsf(entry.lastAngle) >= 0.0005f);
    if (!returningToZero && fabsf(targetAngle - entry.lastAngle) < 0.0025f)
        return;

    if (LockWriteWingPoseSafe(&info, entry.verts.data(), static_cast<uint32_t>(entry.verts.size()),
                              entry.pivUp, entry.pivSide, targetAngle))
    {
        entry.lastAngle = (fabsf(targetAngle) < 0.0005f) ? 0.0f : targetAngle;
    }
}

// ----------------------------------------------------------------------------
// Santa Hat Tail & Pom-Pom Secondary Motion (Spring-Damper Driven by Player)
// ----------------------------------------------------------------------------
static float ComputeSantaTailWeight(float rx, float rz, float u, float v, bool hasUV)
{
    if (hasUV && u >= 0.72f)
        return 0.0f; // brim cuff remains anchored solidly on head
    constexpr float kCosT = 0.809017f;
    constexpr float kSinT = 0.587785f;
    const float fr = rx * kCosT + rz * kSinT;
    if (fr >= -0.125f)
        return 0.0f; // keeps dome-to-brim seam 100% sealed (brim ends at -0.1235, pom starts at -0.1527)
    if (hasUV && v >= 0.60f)
        return 1.0f; // sherpa pom-pom swings rigidly intact at cone tip
    return SmoothStep(-0.125f, -0.153f, fr);
}

static bool LockReadSantaChunkSafe(const AccResEntryInfo* info, uint32_t startIdx, uint32_t count,
                                   AnimatedAccVert* outBuf, uint32_t* outFound)
{
    const bool hasUV = (info->texOffset >= 0);
    void* pData = nullptr;
    uint32_t found = 0;
    __try {
        const uint32_t byteOff = info->vbOffset + startIdx * info->vbStride;
        const uint32_t byteLen = count * info->vbStride;
        if (FAILED(info->pVB->Lock(byteOff, byteLen, &pData, D3DLOCK_READONLY)) || !pData)
            return false;
        const uint8_t* base = reinterpret_cast<const uint8_t*>(pData);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint8_t* vptr = base + i * info->vbStride;
            const float* pf = reinterpret_cast<const float*>(vptr);
            float u = 0.0f, v = 0.0f;
            if (hasUV)
            {
                const float* tf = reinterpret_cast<const float*>(vptr + info->texOffset);
                u = tf[0]; v = tf[1];
            }
            const float w = ComputeSantaTailWeight(pf[0], pf[2], u, v, hasUV);
            if (w > 0.005f)
            {
                AnimatedAccVert& dst = outBuf[found++];
                dst.index = startIdx + i;
                dst.rx = pf[0]; dst.ry = pf[1]; dst.rz = pf[2];
                if (info->normalOffset >= 0)
                {
                    const float* nf = reinterpret_cast<const float*>(vptr + info->normalOffset);
                    dst.rnx = nf[0]; dst.rny = nf[1]; dst.rnz = nf[2];
                }
                else
                {
                    dst.rnx = 0.0f; dst.rny = 0.0f; dst.rnz = 1.0f;
                }
                dst.weight = w;
            }
        }
        info->pVB->Unlock();
        *outFound = found;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        if (pData) info->pVB->Unlock();
        return false;
    }
}

static bool LockWriteSantaPoseSafe(const AccResEntryInfo* info, const AnimatedAccVert* verts, uint32_t count,
                                   float pitchRad, float swayRad)
{
    if (!count)
        return true;
    void* pData = nullptr;
    __try {
        if (FAILED(info->pVB->Lock(info->vbOffset, info->numVerts * info->vbStride, &pData, 0)) || !pData)
            return false;
        uint8_t* base = reinterpret_cast<uint8_t*>(pData);
        const bool restExact = (fabsf(pitchRad) < 0.0005f && fabsf(swayRad) < 0.0005f);
        // Higher tail pendulum hinge (~10 cm lever arm to pom-pom) in upright head space (tilt = 36 deg)
        constexpr float kCosT  = 0.809017f;
        constexpr float kSinT  = 0.587785f;
        constexpr float kPivFR = -0.125f;
        constexpr float kPivRT =  0.012f;
        constexpr float kPivUP =  0.085f;

        for (uint32_t i = 0; i < count; ++i)
        {
            const AnimatedAccVert& v = verts[i];
            uint8_t* vptr = base + v.index * info->vbStride;
            float* pf = reinterpret_cast<float*>(vptr);
            if (restExact)
            {
                pf[0] = v.rx; pf[1] = v.ry; pf[2] = v.rz;
                if (info->normalOffset >= 0)
                {
                    float* nf = reinterpret_cast<float*>(vptr + info->normalOffset);
                    nf[0] = v.rnx; nf[1] = v.rny; nf[2] = v.rnz;
                }
            }
            else
            {
                const float p = pitchRad * v.weight;
                const float s = swayRad  * v.weight;
                const float cp = cosf(p), sp = sinf(p);
                const float cs = cosf(s), ss = sinf(s);

                const float fr  =  v.rx * kCosT + v.rz * kSinT;
                const float rt  =  v.ry;
                const float up  = -v.rx * kSinT + v.rz * kCosT;

                const float dfr = fr - kPivFR;
                const float drt = rt - kPivRT;
                const float dup = up - kPivUP;

                const float dfr1 =  dfr * cp + dup * sp;
                const float dup1 = -dfr * sp + dup * cp;

                const float drt2 = drt * cs - dup1 * ss;
                const float dup2 = drt * ss + dup1 * cs;

                const float frOut = kPivFR + dfr1;
                const float rtOut = kPivRT + drt2;
                const float upOut = kPivUP + dup2;

                pf[0] = frOut * kCosT - upOut * kSinT;
                pf[1] = rtOut;
                pf[2] = frOut * kSinT + upOut * kCosT;

                if (info->normalOffset >= 0)
                {
                    const float nfr  =  v.rnx * kCosT + v.rnz * kSinT;
                    const float nrt  =  v.rny;
                    const float nup  = -v.rnx * kSinT + v.rnz * kCosT;

                    const float nfr1 =  nfr * cp + nup * sp;
                    const float nup1 = -nfr * sp + nup * cp;
                    const float nrt2 =  nrt * cs - nup1 * ss;
                    const float nup2 =  nrt * ss + nup1 * cs;

                    const float len = sqrtf(nfr1 * nfr1 + nrt2 * nrt2 + nup2 * nup2);
                    const float inv = (len > 1e-6f) ? (1.0f / len) : 1.0f;
                    float* nf = reinterpret_cast<float*>(vptr + info->normalOffset);
                    nf[0] = (nfr1 * kCosT - nup2 * kSinT) * inv;
                    nf[1] =  nrt2 * inv;
                    nf[2] = (nfr1 * kSinT + nup2 * kCosT) * inv;
                }
            }
        }
        info->pVB->Unlock();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        if (pData) info->pVB->Unlock();
        return false;
    }
}

struct SantaPedKinematics
{
    float horizSpeed;
    float vz;
    float heading;
    bool  hasHeading;
    bool  inAir;
    bool  inVehicle;
};

static SantaPedKinematics ReadLocalPedKinematicsSafe()
{
    SantaPedKinematics k = {};
    __try {
        const uint8_t* ped = *reinterpret_cast<const uint8_t* const*>(0x00B6F5F0);
        if (!ped || !IsLikelyUserPtr(ped))
            return k;

        const uint8_t flags2 = *(ped + 0x46D);
        k.inVehicle = ((flags2 & 0x01u) != 0);
        k.inAir     = ((flags2 & 0x02u) != 0);

        const uint8_t* velSrc = ped;
        if (k.inVehicle)
        {
            const uint8_t* veh = *reinterpret_cast<const uint8_t* const*>(ped + 0x58C);
            if (veh && IsLikelyUserPtr(veh))
                velSrc = veh;
        }

        const float vx = *reinterpret_cast<const float*>(velSrc + 0x44);
        const float vy = *reinterpret_cast<const float*>(velSrc + 0x48);
        k.vz           = *reinterpret_cast<const float*>(velSrc + 0x4C);
        k.horizSpeed   = sqrtf(vx * vx + vy * vy);
        k.heading      = *reinterpret_cast<const float*>(ped + 0x558);
        k.hasHeading   = true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return k;
}

static void ComputeSantaTailPose(bool isOffscreenCam, float* outPitchRad, float* outSwayRad)
{
    if (!Config::GetEnableSantaHat() || isOffscreenCam || *reinterpret_cast<const uint8_t*>(0x00B7CB49) != 0)
    {
        *outPitchRad = 0.0f;
        *outSwayRad  = 0.0f;
        return;
    }

    static uint32_t s_lastMs      = 0;
    static float    s_stridePhase = 0.0f;
    static float    s_idleTime    = 0.0f;
    static float    s_lastHeading = 0.0f;
    static bool     s_hasPrevHead = false;
    static float    s_pitchPos    = 0.0f;
    static float    s_pitchVel    = 0.0f;
    static float    s_swayPos     = 0.0f;
    static float    s_swayVel     = 0.0f;

    const uint32_t nowMs = *reinterpret_cast<const uint32_t*>(0x00B7CB84);
    if (s_lastMs != nowMs)
    {
        uint32_t dtMs = (s_lastMs != 0 && nowMs >= s_lastMs) ? (nowMs - s_lastMs) : 16u;
        if (dtMs > 50u) dtMs = 50u;
        s_lastMs = nowMs;
        const float dt = static_cast<float>(dtMs) * 0.001f;
        s_idleTime += dt;

        const SantaPedKinematics kin = ReadLocalPedKinematicsSafe();

        float turnRate = 0.0f;
        if (kin.hasHeading)
        {
            if (s_hasPrevHead && dt > 0.001f)
            {
                float dh = kin.heading - s_lastHeading;
                while (dh >  3.14159265f) dh -= 6.2831853f;
                while (dh < -3.14159265f) dh += 6.2831853f;
                turnRate = dh / dt;
            }
            s_lastHeading = kin.heading;
            s_hasPrevHead = true;
        }

        // Keep pitch locked at 0 so dome never lifts upward or stretches; clear left/right pendulum wag
        float swayTarget = 0.0f;

        if (!kin.inVehicle && kin.horizSpeed > 0.010f)
        {
            // Clearly visible even on slow Alt-walk (~0.24 rad), brisker on jog/sprint (~0.42 rad)
            float walkBlend = (kin.horizSpeed - 0.010f) / 0.120f;
            if (walkBlend < 0.0f) walkBlend = 0.0f;
            if (walkBlend > 1.0f) walkBlend = 1.0f;

            const float freqHz  = 1.85f + 1.45f * walkBlend;
            s_stridePhase += dt * freqHz * 6.2831853f;
            if (s_stridePhase > 628.31853f) s_stridePhase -= 628.31853f;

            const float swayAmp = 0.24f + 0.18f * walkBlend; // +/- 14 deg walking -> +/- 24 deg running
            swayTarget = sinf(s_stridePhase) * swayAmp;
        }
        else if (kin.inVehicle && kin.horizSpeed > 0.08f)
        {
            float vehBlend = (kin.horizSpeed - 0.08f) / 0.55f;
            if (vehBlend > 1.0f) vehBlend = 1.0f;
            swayTarget = sinf(s_idleTime * 2.8f) * (0.08f * vehBlend);
        }
        else
        {
            // Gentle idle float so pom-pom never feels frozen
            swayTarget = sinf(s_idleTime * 1.25f + 0.6f) * 0.045f;
        }

        float turnSway = turnRate * 0.08f;
        if (turnSway < -0.22f) turnSway = -0.22f;
        if (turnSway >  0.22f) turnSway =  0.22f;
        swayTarget += turnSway;

        constexpr float kOmega = 13.5f;
        constexpr float kZeta  = 0.45f;
        s_pitchPos = 0.0f;
        s_pitchVel = 0.0f;

        s_swayVel  += (kOmega * kOmega * (swayTarget - s_swayPos) - 2.0f * kZeta * kOmega * s_swayVel) * dt;
        s_swayPos  += s_swayVel * dt;
        if (s_swayPos < -0.48f) { s_swayPos = -0.48f; s_swayVel = 0.0f; }
        if (s_swayPos >  0.48f) { s_swayPos =  0.48f; s_swayVel = 0.0f; }
    }

    *outPitchRad = s_pitchPos;
    *outSwayRad  = s_swayPos;
}

static void UpdateSantaTailAnimation(void* repEntry, bool isSantaHat, bool isOffscreenCam)
{
    if (!Config::GetEnableSantaHat() || g_bShuttingDown || !isSantaHat)
        return;

    AccResEntryInfo info = {};
    if (!ReadResEntryInfoSafe(repEntry, &info, 2000u, 30000u))
        return;

    SantaTailCacheEntry& entry = g_santaTailCache[repEntry];
    if (entry.verts.empty() || entry.serialNumber != info.serialNumber ||
        entry.pVB != info.pVB || entry.vbOffset != info.vbOffset || entry.numVerts != info.numVerts)
    {
        entry.serialNumber = info.serialNumber;
        entry.pVB          = info.pVB;
        entry.vbOffset     = info.vbOffset;
        entry.vbStride     = info.vbStride;
        entry.numVerts     = info.numVerts;
        entry.normalOffset = info.normalOffset;
        entry.lastPitch    = 0.0f;
        entry.lastSway     = 0.0f;
        entry.verts.clear();
        entry.verts.reserve(5120);

        constexpr uint32_t kChunk = 2048u;
        std::vector<AnimatedAccVert> tmp(kChunk);
        for (uint32_t start = 0; start < info.numVerts; start += kChunk)
        {
            const uint32_t cnt = (start + kChunk <= info.numVerts) ? kChunk : (info.numVerts - start);
            uint32_t found = 0;
            if (!LockReadSantaChunkSafe(&info, start, cnt, tmp.data(), &found))
            {
                entry.verts.clear();
                return;
            }
            entry.verts.insert(entry.verts.end(), tmp.begin(), tmp.begin() + found);
        }
        Log("[HDacc] Snapshotted %u Santa tail/pom verts for repEntry=%p\n",
            static_cast<unsigned>(entry.verts.size()), repEntry);
    }

    if (entry.verts.empty())
        return;

    float targetPitch = 0.0f, targetSway = 0.0f;
    ComputeSantaTailPose(isOffscreenCam, &targetPitch, &targetSway);

    const bool returningToZero =
        ((fabsf(targetPitch) < 0.0005f && fabsf(targetSway) < 0.0005f) &&
         (fabsf(entry.lastPitch) >= 0.0005f || fabsf(entry.lastSway) >= 0.0005f));
    if (!returningToZero &&
        fabsf(targetPitch - entry.lastPitch) < 0.0020f &&
        fabsf(targetSway  - entry.lastSway)  < 0.0020f)
    {
        return;
    }

    if (LockWriteSantaPoseSafe(&info, entry.verts.data(), static_cast<uint32_t>(entry.verts.size()),
                               targetPitch, targetSway))
    {
        entry.lastPitch = (fabsf(targetPitch) < 0.0005f) ? 0.0f : targetPitch;
        entry.lastSway  = (fabsf(targetSway)  < 0.0005f) ? 0.0f : targetSway;
    }
}

// ----------------------------------------------------------------------------
// RenderWare & D3D9 Hooks (True On-Demand Lazy Loading)
// ----------------------------------------------------------------------------
static bool TryLoadAtomicFromAsset(const char* relPath, uint32_t modelIndex, const char* label)
{
    char fullPath[MAX_PATH] = {};
    std::vector<uint8_t> buf;
    if (!ResolveAssetPath(relPath, fullPath, sizeof(fullPath)) || !ReadFileBytes(fullPath, buf) || buf.empty())
        return false;

    RwMemoryRaw mem = { buf.data(), static_cast<uint32_t>(buf.size()) };
    void* hdStream = reinterpret_cast<RwStreamOpenFn>(0x007ECEF0)(3 /*rwSTREAMMEMORY*/, 1 /*rwSTREAMREAD*/, &mem);
    if (!hdStream)
        return false;

    reinterpret_cast<LoadAtomicFileFn>(g_origLoadAtomicFile)(hdStream, modelIndex);
    reinterpret_cast<RwStreamCloseFn>(0x007ECE20)(hdStream, nullptr);
    Log("[HDacc] Lazy-loaded model %u with %s (%u bytes)\n", modelIndex, label, mem.length);
    return true;
}

static void __cdecl Hook_CFileLoader_LoadAtomicFile(void* stream, uint32_t modelIndex)
{
    if (Config::GetEnableParrot() && (modelIndex == 19078u || modelIndex == 19079u))
    {
        ClearAccNegativeCaches();
        const char* rel = (modelIndex == 19078u) ? "parrot\\TheParrot1.hdpet" : "parrot\\TheParrot2.hdpet";
        if (TryLoadAtomicFromAsset(rel, modelIndex, "HD Parrot DFF"))
            return;
    }
    if (Config::GetEnableSantaHat() && (modelIndex == 19064u || modelIndex == 19065u || modelIndex == 19066u))
    {
        ClearAccNegativeCaches();
        if (TryLoadAtomicFromAsset("santahat\\SantaHat.hdpet", modelIndex, "HD Santa Hat DFF"))
            return;
    }
    if (Config::GetEnableXmasTree() && modelIndex == 19076u)
    {
        ClearAccNegativeCaches();
        if (TryLoadAtomicFromAsset("xmastree\\XmasTree1.hdpet", modelIndex, "HD Xmas Tree DFF"))
            return;
    }
    reinterpret_cast<LoadAtomicFileFn>(g_origLoadAtomicFile)(stream, modelIndex);
}

static int __cdecl Hook_RwD3D9SetTexture(void* rwTexture, uint32_t stage)
{
    if (rwTexture && !g_bShuttingDown)
    {
        const uint8_t cfgMask = GetAccConfigMask();
        if (cfgMask != 0 && IsLikelyUserPtr(rwTexture))
        {
            auto* tex = reinterpret_cast<RwTexturePartial*>(rwTexture);
            if (CouldBeAccTexFirstChar(tex->name[0]))
            {
                const uint32_t name4 = *reinterpret_cast<const uint32_t*>(tex->name);
                const size_t idx = HashPtr(tex, kNonAccTexCacheSize - 1u);
                NonAccTexCacheSlot& slot = g_nonAccTexCache[idx];
                if (slot.tex != tex || slot.name4 != name4 || slot.cfgMask != cfgMask)
                {
                    if (!TryUpdateAccessoryTexture(tex, false, nullptr, nullptr))
                    {
                        slot.tex     = tex;
                        slot.name4   = name4;
                        slot.cfgMask = cfgMask;
                    }
                }
            }
        }
    }
    return reinterpret_cast<RwD3D9SetTextureFn>(g_origRwD3D9SetTexture)(rwTexture, stage);
}

static RwTexturePartial* __cdecl Hook_RwTextureSetName(RwTexturePartial* tex, const char* name)
{
    if (tex)
        g_nonAccTexCache[HashPtr(tex, kNonAccTexCacheSize - 1u)].tex = nullptr;
    RwTexturePartial* ret = reinterpret_cast<RwTextureSetNameFn>(g_origRwTextureSetName)(tex, name);
    if (ret && ret != tex)
        g_nonAccTexCache[HashPtr(ret, kNonAccTexCacheSize - 1u)].tex = nullptr;
    if (name && ((name[0] == 't' && strcmp(name, "tony") == 0) || IsSantaHatTextureName(name) || IsXmasTreeTextureName(name)))
        TryUpdateAccessoryTexture(ret ? ret : tex, false, nullptr, nullptr);
    return ret;
}

static void InvokeRenderCBWithAcc(void* origCB, void* repEntry, void* object, uint8_t type, uint32_t flags)
{
    bool isParrot = false, isSantaHat = false;
    TryUpdateRepEntryAccTextures(repEntry, false, &isParrot, &isSantaHat);
    if (isParrot)
        UpdateParrotWingAnimation(repEntry, true, false);
    if (isSantaHat)
        UpdateSantaTailAnimation(repEntry, true, false);
    if (origCB)
        reinterpret_cast<RwD3D9RenderCBFn>(origCB)(repEntry, object, type, flags);
}

static void __cdecl Hook_VanillaAtomicRenderCB(void* repEntry, void* object, uint8_t type, uint32_t flags)
{
    InvokeRenderCBWithAcc(g_origVanillaAtomicRenderCB, repEntry, object, type, flags);
}

static void __cdecl Hook_PS_MapRenderCB(void* repEntry, void* object, uint8_t type, uint32_t flags)
{
    InvokeRenderCBWithAcc(g_origPSMapRenderCB, repEntry, object, type, flags);
}

static bool TryHookProperShadersMapCB()
{
    HMODULE hPS = GetModuleHandleA("ProperShaders.asi");
    if (!hPS)
        return false;

    const uint8_t* base = reinterpret_cast<const uint8_t*>(hPS);
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    const uint8_t* textStart = nullptr;
    size_t textSize = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
    {
        if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)
        {
            textStart = base + sec[i].VirtualAddress;
            textSize = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            break;
        }
    }
    if (!textStart || textSize < 64)
        return false;

    static const uint8_t kMapCBPat[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8,
        0x80, 0x3D, 0,0,0,0, 0x00,
        0xFF, 0x75, 0x14, 0x8B, 0x55, 0x0C, 0x8B, 0x4D, 0x08, 0xFF, 0x75, 0x10
    };
    const uint8_t* pMapCB = FindPattern(textStart, textSize, kMapCBPat, "xxxxxxxx????xxxxxxxxxxxxx");
    if (!pMapCB)
    {
        // Note: if SampFixes.asi hooked pMapCB first, bytes 0..4 are E9 <rel32>, while bytes 6..24 still match!
        const uint8_t* pTail = FindPattern(textStart, textSize, kMapCBPat + 6, "xx????xxxxxxxxxxxxx");
        if (pTail && pTail >= textStart + 6 && pTail[-6] == 0xE9)
            pMapCB = pTail - 6;
    }
    if (!pMapCB)
        return false;

    bool ok = InstallJumpHook(const_cast<uint8_t*>(pMapCB), &Hook_PS_MapRenderCB, &g_origPSMapRenderCB, 6);
    Log("[HDPets] Hooked ProperShaders MapRenderCB %p (ok=%d, tramp=%p)\n", pMapCB, ok ? 1 : 0, g_origPSMapRenderCB);
    return ok;
}

static void* g_origRenderEffects = reinterpret_cast<void*>(0x0053E170);

static void __cdecl Hook_RenderEffects()
{
    if (g_origRenderEffects)
        reinterpret_cast<void(__cdecl*)()>(g_origRenderEffects)();
    if (!g_bShuttingDown)
    {
        WorldProps::RenderAll(
            SettingsMenu::IsDevOpen(),
            SettingsMenu::GetDevSelectedPropIndex(),
            Config::GetEnableSnowmen(),
            Config::GetEnableXmasTree());
    }
}

static void OnDeviceLost()
{
    ClearAccNegativeCaches();
    WorldProps::UnloadAllModels();
    SettingsMenu::OnLostDevice();
}

static void OnDeviceReset()
{
    SettingsMenu::OnResetDevice();
}

static void* g_origCoronasRender = reinterpret_cast<void*>(0x0058D490);

static void __cdecl Hook_DrawAfterFade()
{
    if (g_origCoronasRender)
        reinterpret_cast<void(__cdecl*)()>(g_origCoronasRender)();
    else
        reinterpret_cast<void(__cdecl*)()>(0x0058D490)();

    PetBridge::Process();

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

    if (p[0] == 0xE8)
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

static DWORD WINAPI InitThread(LPVOID)
{
    InitModulePaths();
    Config::Load();
    Log("[HDacc] Starting init (dir=%s, gameRoot=%s, Parrot=%d, Wing=%d, Blink=%d, SantaHat=%d, XmasTree=%d)\n",
        g_moduleDir, g_gameRoot, Config::GetEnableParrot() ? 1 : 0, Config::GetParrotWingAnim() ? 1 : 0,
        Config::GetParrotEyeBlink() ? 1 : 0, Config::GetEnableSantaHat() ? 1 : 0, Config::GetEnableXmasTree() ? 1 : 0);

    if (g_bShuttingDown)
        return 0;

    bool okSetTex  = InstallJumpHook(reinterpret_cast<void*>(0x007FDE70), &Hook_RwD3D9SetTexture, &g_origRwD3D9SetTexture, 7);
    bool okSetName = InstallJumpHook(reinterpret_cast<void*>(0x007F38A0), &Hook_RwTextureSetName, &g_origRwTextureSetName, 9);
    bool okLoadDff = InstallJumpHook(reinterpret_cast<void*>(0x005371F0), &Hook_CFileLoader_LoadAtomicFile, &g_origLoadAtomicFile, 6);
    bool okVanCB   = InstallJumpHook(reinterpret_cast<void*>(0x00756DF0), &Hook_VanillaAtomicRenderCB, &g_origVanillaAtomicRenderCB, 5);
    Log("[HDPets] Core hooks installed: SetTex=%d SetName=%d LoadDff=%d VanCB=%d\n",
        okSetTex ? 1 : 0, okSetName ? 1 : 0, okLoadDff ? 1 : 0, okVanCB ? 1 : 0);

    for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
    {
        if (GetModuleHandleA("samp.dll"))
            break;
        Sleep(50);
    }
    if (g_bShuttingDown)
        return 0;

    Sleep(150);
    if (g_bShuttingDown)
        return 0;

    SettingsMenu::Initialize();
    WorldProps::Initialize(Config::GetModuleDir(), g_gameRoot, &ResolveAssetPath, &TexLoader::CreateManagedFromFile, &Log);
    HookCall(reinterpret_cast<void*>(0x0053E222), &Hook_RenderEffects, &g_origRenderEffects);
    HookCall(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origCoronasRender);
    ModuriD3D9Reset::Install(&OnDeviceLost, &OnDeviceReset);

    for (int i = 0; i < 100 && !g_bShuttingDown; ++i)
    {
        if (TryHookProperShadersMapCB())
            break;
        Sleep(100);
    }

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        Config::SetModuleHandle(hModule);
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        ModuriD3D9Reset::Disable();
        SettingsMenu::Shutdown();
        WorldProps::UnloadAllModels();
        g_parrotWingCache.clear();
        g_santaTailCache.clear();
        if (g_pXmasTreeTex)
        {
            g_pXmasTreeTex->Release();
            g_pXmasTreeTex = nullptr;
        }
        if (g_pSantaHatTex)
        {
            g_pSantaHatTex->Release();
            g_pSantaHatTex = nullptr;
        }
        if (g_pParrotBlinkTex)
        {
            g_pParrotBlinkTex->Release();
            g_pParrotBlinkTex = nullptr;
        }
        if (g_pParrotOpenTex)
        {
            g_pParrotOpenTex->Release();
            g_pParrotOpenTex = nullptr;
        }
        if (g_hInitThread)
        {
            CloseHandle(g_hInitThread);
            g_hInitThread = nullptr;
        }
    }
    return TRUE;
}
