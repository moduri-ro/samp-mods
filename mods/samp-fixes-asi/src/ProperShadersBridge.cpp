#include "SampFixesCommon.h"

// Trampolines
static void* g_origCObjectRender          = nullptr;
static void* g_origPSAlphaCheck           = nullptr;
static void* g_origPSDrawPrim             = nullptr;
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

bool IsSampSnapshotActive()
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

void LogExceptionContext(const char* tag, DWORD code, void* addr)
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

    NotifyVideoModeFixedInChatIfPending();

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

bool InstallProperShadersHooks(HMODULE hPS)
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


// ---------------------------------------------------------------------------
// 2d-ter. Proper Shaders Night Water Fog/Color Fix
// When Proper Shaders' DeferredRenderer is active with [Water] Enabled=0,
// GTA SA's vanilla CWaterLevel::RenderWater still renders with legacy FFP
// distance fog (short FogStart + bright timecyc fog color lifted by HDR),
// turning distant water milky/white at night from helicopters/high altitude.
// Hook CWaterLevel::RenderWater (0x6EF650) and RenderWaterFog (0x6E7760) to
// align night water fog & color with Proper Shaders' dark night atmosphere.
// ---------------------------------------------------------------------------
static void* g_origRenderWater    = nullptr;
static void* g_origRenderWaterFog = nullptr;

static float ComputeWaterNightFactor()
{
    const uint8_t hour = *reinterpret_cast<const uint8_t*>(0x00B70153); // CClock::ms_nGameClockHours
    const uint8_t min  = *reinterpret_cast<const uint8_t*>(0x00B70152); // CClock::ms_nGameClockMinutes
    const float h = static_cast<float>(hour) + static_cast<float>(min) * (1.0f / 60.0f);
    if (h >= 21.0f || h <= 5.0f) return 1.0f;
    if (h > 18.5f && h < 21.0f)  return (h - 18.5f) / 2.5f;
    if (h > 5.0f  && h < 7.0f)   return (7.0f - h) / 2.0f;
    return 0.0f;
}

static void __cdecl Hook_CWaterLevel_RenderWater()
{
    if (!g_origRenderWater)
        return;

    const bool psDeferred = (g_pbPSDeferredEnabled != nullptr && *g_pbPSDeferredEnabled != 0);
    const float nightT = psDeferred ? ComputeWaterNightFactor() : 0.0f;
    if (nightT <= 0.01f)
    {
        reinterpret_cast<void(__cdecl*)()>(g_origRenderWater)();
        return;
    }

    float* pWaterR = reinterpret_cast<float*>(0x00B7C508);
    float* pWaterG = reinterpret_cast<float*>(0x00B7C50C);
    float* pWaterB = reinterpret_cast<float*>(0x00B7C510);
    const float origWR = *pWaterR, origWG = *pWaterG, origWB = *pWaterB;

    const float waterScale = 1.0f - 0.58f * nightT;
    *pWaterR = origWR * waterScale;
    *pWaterG = origWG * waterScale;
    *pWaterB = origWB * waterScale;

    IDirect3DDevice9* dev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
    using RwD3D9SetRenderStateFn = void(__cdecl*)(DWORD, DWORD);
    auto fnRwSetRS = reinterpret_cast<RwD3D9SetRenderStateFn>(0x007FC2D0);

    DWORD origFogCol = 0, origFogStart = 0, origFogEnd = 0;
    bool patchedFog = false;
    if (dev)
    {
        dev->GetRenderState(D3DRS_FOGCOLOR, &origFogCol);
        dev->GetRenderState(D3DRS_FOGSTART, &origFogStart);
        dev->GetRenderState(D3DRS_FOGEND, &origFogEnd);

        const float fr = static_cast<float>((origFogCol >> 16) & 0xFF);
        const float fg = static_cast<float>((origFogCol >> 8)  & 0xFF);
        const float fb = static_cast<float>( origFogCol        & 0xFF);
        const float blend = 0.90f * nightT;
        const uint8_t nr = static_cast<uint8_t>(fr + (10.0f - fr) * blend + 0.5f);
        const uint8_t ng = static_cast<uint8_t>(fg + (14.0f - fg) * blend + 0.5f);
        const uint8_t nb = static_cast<uint8_t>(fb + (20.0f - fb) * blend + 0.5f);
        const DWORD newFogCol = (origFogCol & 0xFF000000u) | (static_cast<DWORD>(nr) << 16) | (static_cast<DWORD>(ng) << 8) | nb;

        float fStart = 0.0f, fEnd = 0.0f;
        memcpy(&fStart, &origFogStart, sizeof(float));
        memcpy(&fEnd,   &origFogEnd,   sizeof(float));
        const float targetStart = fStart + ((std::max)(fStart, 220.0f) - fStart) * nightT;
        const float targetEnd   = fEnd   + ((std::max)(fEnd,   650.0f) - fEnd)   * nightT;
        DWORD newFogStart = 0, newFogEnd = 0;
        memcpy(&newFogStart, &targetStart, sizeof(DWORD));
        memcpy(&newFogEnd,   &targetEnd,   sizeof(DWORD));

        fnRwSetRS(D3DRS_FOGCOLOR, newFogCol);
        fnRwSetRS(D3DRS_FOGSTART, newFogStart);
        fnRwSetRS(D3DRS_FOGEND,   newFogEnd);
        patchedFog = true;
    }

    reinterpret_cast<void(__cdecl*)()>(g_origRenderWater)();

    if (patchedFog)
    {
        fnRwSetRS(D3DRS_FOGCOLOR, origFogCol);
        fnRwSetRS(D3DRS_FOGSTART, origFogStart);
        fnRwSetRS(D3DRS_FOGEND,   origFogEnd);
    }
    *pWaterR = origWR;
    *pWaterG = origWG;
    *pWaterB = origWB;
}

static void __cdecl Hook_CWaterLevel_RenderWaterFog()
{
    if (!g_origRenderWaterFog)
        return;

    const bool psDeferred = (g_pbPSDeferredEnabled != nullptr && *g_pbPSDeferredEnabled != 0);
    if (psDeferred && ComputeWaterNightFactor() > 0.20f)
        return; // Skip flat milky water fog sheet at night under Proper Shaders

    reinterpret_cast<void(__cdecl*)()>(g_origRenderWaterFog)();
}


void InstallMaterialTextBridge()
{
    if (InstallJumpHook(reinterpret_cast<void*>(0x0059F180), &Hook_CObject_Render, &g_origCObjectRender, 9))
        Log("[SampFixes] Hooked CObject::Render at 0x0059F180 (tramp=%p).\n", g_origCObjectRender);
    else
        Log("[SampFixes] ERROR: Failed to hook CObject::Render at 0x0059F180.\n");
}

void InstallNightWaterFix()
{
    if (InstallJumpHook(reinterpret_cast<void*>(0x006EF650), &Hook_CWaterLevel_RenderWater, &g_origRenderWater, 7))
        Log("[SampFixes] Hooked CWaterLevel::RenderWater at 0x006EF650 -> NightWaterFix (tramp=%p).\n", g_origRenderWater);
    if (InstallJumpHook(reinterpret_cast<void*>(0x006E7760), &Hook_CWaterLevel_RenderWaterFog, &g_origRenderWaterFog, 5))
        Log("[SampFixes] Hooked CWaterLevel::RenderWaterFog at 0x006E7760 -> NightWaterFix (tramp=%p).\n", g_origRenderWaterFog);
}
