#pragma once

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

constexpr uint8_t RW_RASTERFORMAT_8888 = 0x05;
constexpr uint8_t RW_RASTERFORMAT_888  = 0x06;
constexpr int     RW_RENDERSTATE_ALPHATESTFUNCTIONREF = 30;

// ----------------------------------------------------------------------------
// Shared Globals & Configuration (defined in SampFixes.cpp)
// ----------------------------------------------------------------------------
extern HMODULE       g_hSelf;
extern volatile LONG g_bShuttingDown;
extern volatile LONG g_mainLoopHeartbeat;
extern volatile DWORD g_mainThreadId;

extern char g_moduleDir[MAX_PATH];
extern char g_logPath[MAX_PATH];
extern char g_iniPath[MAX_PATH];

extern bool g_bFixMaterialText;
extern bool g_bHideBlankTex;
extern int  g_nCutoutAlphaRef;
extern bool g_bCutoutTransparent;
extern bool g_bFixPreviewModels;
extern bool g_bFixHelpBoxWidth;
extern bool g_bFixVerticalMouseSens;
extern bool g_bDefaultRadioOff;
extern int  g_nBulletTraceLifetimeMs;
extern bool g_bBulletHoles;
extern int  g_nBulletHoleLifetimeMs;
extern bool g_bWeaponsOnBack;
extern bool g_bBicycleLights;
extern bool g_bDisableFrameLimiter;
extern bool g_bUnlockFpsLimit;
extern bool g_bFixVideoMode;
extern bool g_bDisableNvidiaThreadedOpt;
extern bool g_bCustomEscMenu;
extern bool g_bRememberCameraZoom;
extern int  g_nSavedPedZoom;
extern int  g_nSavedCarZoom;
extern bool g_bEnableMultiprocess;
extern bool g_bEnableRecon;
extern bool g_bCarSpeedFpsFix;
extern bool g_bInfiniteRun;
extern bool g_bMapZoomFix;
extern int  g_nDrawDistance;
extern bool g_bPSBulletHolesConfigured;
extern bool g_bEnableLog;

// SA-MP runtime pointers & struct offsets
extern uint32_t*          g_pbIsRenderingSampObject;
extern uint8_t**          g_ppCurrentRenderingSampObject;
extern RwTexturePartial** g_ppBlankTex;
extern uint32_t           g_offMatTex;
extern uint32_t           g_offDummyD3D;
extern uint32_t           g_offRealD3D;

// Proper Shaders runtime pointers
extern int32_t*       g_pPSRenderPass;
extern const uint8_t* g_pbPSDeferredEnabled;
extern uint8_t*       g_pbPSSampDetected;
extern uint8_t*       g_pbPSReversedDepth;
extern int32_t*       g_pPSMapPipeline;
extern int32_t*       g_pPSVehiclesPipeline;
extern int32_t*       g_pPSSkinsPipeline;
extern uint8_t*       g_pbPSBatchMap;
extern uint8_t*       g_pbPSBatchVeh;
extern uint8_t*       g_pbPSBatchPed;
extern const uint8_t* g_pbPSInWaterRefl;
extern const uint8_t* g_pbPSInShadowPass;
extern const uint8_t* g_pbPSInEnvMapPass;
extern void* const*   g_ppPSReflCamera;

// Inline guard state
extern uint8_t* g_blendAnimCave;

// ----------------------------------------------------------------------------
// Core Helpers (SampFixes.cpp)
// ----------------------------------------------------------------------------
void Log(const char* fmt, ...);
void LogAlways(const char* fmt, ...);
void BuildGtaRootFilePath(const char* fileName, char* outPath, size_t outSize);
void PinModuleSafe(HMODULE hMod);
void PinCriticalProxyModules();
void FormatAddrModule(void* addr, char* outBuf, size_t outSize);
bool AddSampChatMessage(const char* message, DWORD color);
void InvalidateRwD3D9ShaderCache();

inline bool IsLikelyUserPtr(const void* ptr)
{
    const uintptr_t p = reinterpret_cast<uintptr_t>(ptr);
    return p >= 0x00010000u && p < 0xFFFE0000u;
}

inline bool IsValidGamePtr(const void* ptr)
{
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= 0x10000u && addr <= 0xFFFE0000u;
}

bool GetModuleTextSection(HMODULE hMod, const uint8_t*& outStart, size_t& outSize);
const uint8_t* FindPattern(const uint8_t* start, size_t size, const uint8_t* pat, const char* mask);
const uint8_t* FindBytesInModule(HMODULE hMod, const uint8_t* bytes, size_t len);
bool InstallJumpHook(void* targetAddr, void* detourAddr, void** outOrigTrampoline, size_t copyLen);
bool PatchRel32Call(void* callSite, void* newTarget, void** outOrigTarget);
bool PatchBytesChecked(uintptr_t addr, const uint8_t* expected, const uint8_t* replacement, size_t len);
void WriteRel32Jmp(uintptr_t addr, void* target, size_t totalBytes);

// ----------------------------------------------------------------------------
// Module Entrypoints
// ----------------------------------------------------------------------------

// D3D9Fixes.cpp
bool IsProperShadersDepthBufferActive();
void EnforceNoMsaaForProperShaders();
void InstallD3D9VideoAndResetFixes();
void InstallD3D9ResetNullGuards();
void EnsureNvidiaThreadedOptDisabled();
void InstallStartupVideoModeHookEarly();
void NotifyVideoModeFixedInChatIfPending();

// ProperShadersBridge.cpp
bool IsSampSnapshotActive();
void LogExceptionContext(const char* tag, DWORD code, void* addr);
void InstallMaterialTextBridge();
void InstallNightWaterFix();
bool InstallProperShadersHooks(HMODULE hPS);

// VisualFixes.cpp
void InstallVisualFixes();
void DetectProperShadersBulletHolesConfig(HMODULE hPS);
void ApplyDrawDistancePercent(int percent, bool saveToIni);
const char* GetDrawDistanceLabel(int percent);

// WeaponsOnBack.cpp
void InstallWeaponsOnBack();

// FpsAndVehicleFixes.cpp
void ApplySampFpsUnlock(bool enable);
void InitSampFpsUnlock(HMODULE hSamp);
void InstallHighFpsAimWalkFix();
void InstallSwingingChassisFpsFix();

// PauseMenuAndRecon.cpp
void InstallPauseAndAntiAfkFixes();
bool EnsureMapZoomWndProcHook();
void InstallReconFeature(HMODULE hSamp);

// MultiprocessAndAssets.cpp
void InstallMultiprocessFixEarly();
void InstallFreeLibraryGuardEarly();
void InstallWindFarmIdeHookEarly();
void InstallSampQuitFontCleanup(HMODULE hSamp);
