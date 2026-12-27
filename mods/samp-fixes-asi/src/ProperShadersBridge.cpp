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
static bool           g_bCurSampObjHasBlankTex = false;
static bool           g_bCurMeshUseCutoutAlphaRef = false;

// Track cutout SA-MP textures drawn in G-buffer pass 1 this frame so we only suppress
// Forward pass 0 when the texture actually rendered in pass 1 (never hiding DRAW_LAST /
// RenderAttachedAlpha objects that only execute during pass 0).
struct Pass1DrawnEntry
{
    const RwTexturePartial* tex;
    uint32_t                frame;
};
static Pass1DrawnEntry g_pass1Drawn[64] = {};
static int             g_pass1DrawnNext = 0;

static inline uint32_t GetGameFrameCounter()
{
    return *reinterpret_cast<const uint32_t*>(0x00B7CB4C); // CTimer::m_FrameCounter
}

static void MarkDrawnInPass1(const RwTexturePartial* tex)
{
    if (!tex) return;
    const uint32_t frame = GetGameFrameCounter();
    for (int i = 0; i < 64; ++i)
    {
        if (g_pass1Drawn[i].tex == tex)
        {
            g_pass1Drawn[i].frame = frame;
            return;
        }
    }
    g_pass1Drawn[g_pass1DrawnNext].tex   = tex;
    g_pass1Drawn[g_pass1DrawnNext].frame = frame;
    g_pass1DrawnNext = (g_pass1DrawnNext + 1) & 63;
}

static bool WasDrawnInPass1ThisFrame(const RwTexturePartial* tex)
{
    if (!tex) return false;
    const uint32_t frame = GetGameFrameCounter();
    for (int i = 0; i < 64; ++i)
    {
        if (g_pass1Drawn[i].tex == tex && g_pass1Drawn[i].frame == frame)
            return true;
    }
    return false;
}

static inline bool HasAlphaRasterFormat(const RwTexturePartial* tex)
{
    if (!IsLikelyUserPtr(tex) || !IsLikelyUserPtr(tex->raster))
        return false;
    const uint8_t fmt = tex->raster->cFormat & 0x0Fu;
    return (fmt == 0x01u || fmt == 0x03u || fmt == 0x05u); // 1555, 4444, 8888
}

struct SavedRasterSlot
{
    RwRasterPartial*   raster;
    IDirect3DTexture9* origD3D;
    int32_t            origWidth;
    int32_t            origHeight;
    uint8_t            origFormat;
};

static bool BeginSampObjectRender(SavedRasterSlot* saved, int& savedCount, bool& outIsSampObj, const char* sourceTag);
static void RestoreMaterialTextSlots(SavedRasterSlot* saved, int savedCount, bool isSampObj);
static bool g_bMapCBHitInCurrentObject = false;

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

static const int               kSnapshotSavedRSCount  = 20;
static int                     s_nSnapshotDepth       = 0;
static void*                   s_pActiveSnapshotCam   = nullptr;
static IDirect3DVertexShader9* s_pSnapshotOrigVS      = nullptr;
static IDirect3DPixelShader9*  s_pSnapshotOrigPS      = nullptr;
static IDirect3DSurface9*      s_pSnapshotOrigMRT[3]  = {};
static DWORD                   s_savedRS[kSnapshotSavedRSCount] = {};
static DWORD                   s_savedTSS0TexCoordIdx = 0;
static DWORD                   s_savedTSS0TexXform    = D3DTTFF_DISABLE;
static DWORD                   s_savedTSS0ResultArg   = D3DTA_CURRENT;
static DWORD                   s_savedSamp0Srgb       = 0;
static bool                    s_hasSavedRS           = false;
static int                     s_logBeginCount        = 0;
static int                     s_logMapCount          = 0;
static int                     s_logVehCount          = 0;
static int                     s_logSkinCount         = 0;

static const D3DRENDERSTATETYPE kSnapshotSavedRS[kSnapshotSavedRSCount] = {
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
    D3DRS_BLENDOP,
    D3DRS_TEXTUREFACTOR,
    D3DRS_SPECULARENABLE,
    D3DRS_NORMALIZENORMALS,
    D3DRS_FILLMODE,
    D3DRS_RANGEFOGENABLE,
    D3DRS_DITHERENABLE,
    D3DRS_WRAP0,
    D3DRS_MULTISAMPLEANTIALIAS
};

static void ReleaseSnapshotSavedComState()
{
    for (DWORD i = 0; i < 3; ++i)
    {
        if (s_pSnapshotOrigMRT[i])
        {
            s_pSnapshotOrigMRT[i]->Release();
            s_pSnapshotOrigMRT[i] = nullptr;
        }
    }
    if (s_pSnapshotOrigVS) { s_pSnapshotOrigVS->Release(); s_pSnapshotOrigVS = nullptr; }
    if (s_pSnapshotOrigPS) { s_pSnapshotOrigPS->Release(); s_pSnapshotOrigPS = nullptr; }
    s_hasSavedRS = false;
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

        // Reset Proper Shaders' fog, high alpha-ref cutout (200/254), stencil, sRGB,
        // texture factor, fill mode, wrap, and separate-alpha states
        ForceRwAndD3DRenderState(pDev, D3DRS_FOGENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_RANGEFOGENABLE, FALSE);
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
        ForceRwAndD3DRenderState(pDev, D3DRS_TEXTUREFACTOR, 0xFFFFFFFFu);
        ForceRwAndD3DRenderState(pDev, D3DRS_SPECULARENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_NORMALIZENORMALS, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_FILLMODE, D3DFILL_SOLID);
        ForceRwAndD3DRenderState(pDev, D3DRS_DITHERENABLE, FALSE);
        ForceRwAndD3DRenderState(pDev, D3DRS_WRAP0, 0);
        ForceRwAndD3DRenderState(pDev, D3DRS_MULTISAMPLEANTIALIAS, FALSE);
        if (!isSkin)
        {
            ForceRwAndD3DRenderState(pDev, D3DRS_VERTEXBLEND, D3DVBF_DISABLE);
            ForceRwAndD3DRenderState(pDev, D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE);
        }

        // Clear stage 0..3 texture caches & force clean TSS/sampler state so vanilla callback binds cleanly
        for (uint32_t s = 0; s < 4; ++s)
        {
            reinterpret_cast<RwD3D9SetTextureFn>(0x007FDE70)(nullptr, s);
            pDev->SetTexture(s, nullptr);
            pDev->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
        }
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLOROP,               D3DTOP_MODULATE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLORARG1,             D3DTA_TEXTURE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLORARG2,             D3DTA_DIFFUSE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAOP,               D3DTOP_MODULATE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAARG1,             D3DTA_TEXTURE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAARG2,             D3DTA_DIFFUSE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_TEXCOORDINDEX,         0);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_RESULTARG,             D3DTA_CURRENT);
        ForceRwAndD3DTSS(pDev, 1, D3DTSS_COLOROP,               D3DTOP_DISABLE);
        ForceRwAndD3DTSS(pDev, 1, D3DTSS_ALPHAOP,               D3DTOP_DISABLE);
        pDev->SetTextureStageState(2, D3DTSS_COLOROP, D3DTOP_DISABLE);
        pDev->SetTextureStageState(2, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        pDev->SetTextureStageState(3, D3DTSS_COLOROP, D3DTOP_DISABLE);
        pDev->SetTextureStageState(3, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static bool IsProperShadersAuxPass()
{
    if (g_pbPSInShadowPass && *g_pbPSInShadowPass != 0) return true;
    if (g_pbPSInEnvMapPass && *g_pbPSInEnvMapPass != 0) return true;
    if (g_pbPSInWaterRefl  && *g_pbPSInWaterRefl  != 0) return true;
    return false;
}

static bool HasAnyActiveMaterialTextNotInPass1()
{
    if (g_activeTextCount <= 0)
        return false;
    for (int i = 0; i < g_activeTextCount; ++i)
    {
        if (g_activeTextSlots[i].rwTex && !WasDrawnInPass1ThisFrame(g_activeTextSlots[i].rwTex))
            return true;
    }
    return false;
}

static bool HasAnyActiveTransparentMaterialText()
{
    for (int i = 0; i < g_activeTextCount; ++i)
    {
        if (g_activeTextSlots[i].isTransparent)
            return true;
    }
    return false;
}

struct LocalVanillaStateBackup
{
    bool                    active;
    IDirect3DDevice9*       pDev;
    IDirect3DVertexShader9* origVS;
    IDirect3DPixelShader9*  origPS;
    IDirect3DBaseTexture9*  origTex[4];
    DWORD                   origRS[kSnapshotSavedRSCount];
    DWORD                   origAlphaBlend;
    DWORD                   origSrcBlend;
    DWORD                   origDestBlend;
    DWORD                   origTss0ColorOp;
    DWORD                   origTss0ColorArg1;
    DWORD                   origTss0ColorArg2;
    DWORD                   origTss0AlphaOp;
    DWORD                   origTss0AlphaArg1;
    DWORD                   origTss0AlphaArg2;
    DWORD                   origTss0TexCoordIdx;
    DWORD                   origTss0TexXform;
    DWORD                   origTss0ResultArg;
    DWORD                   origTss1ColorOp;
    DWORD                   origTss1AlphaOp;
    DWORD                   origSamp0Srgb;
};

static void CaptureAndPrepareLocalVanillaState(LocalVanillaStateBackup& bk, bool isTransparentText)
{
    memset(&bk, 0, sizeof(bk));
    __try {
        IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        if (!pDev || !IsLikelyUserPtr(pDev))
            return;

        bk.pDev = pDev;
        pDev->GetVertexShader(&bk.origVS);
        pDev->GetPixelShader(&bk.origPS);
        for (DWORD s = 0; s < 4; ++s)
            pDev->GetTexture(s, &bk.origTex[s]);
        for (int i = 0; i < kSnapshotSavedRSCount; ++i)
            pDev->GetRenderState(kSnapshotSavedRS[i], &bk.origRS[i]);
        pDev->GetRenderState(D3DRS_ALPHABLENDENABLE, &bk.origAlphaBlend);
        pDev->GetRenderState(D3DRS_SRCBLEND,         &bk.origSrcBlend);
        pDev->GetRenderState(D3DRS_DESTBLEND,        &bk.origDestBlend);
        pDev->GetTextureStageState(0, D3DTSS_COLOROP,               &bk.origTss0ColorOp);
        pDev->GetTextureStageState(0, D3DTSS_COLORARG1,             &bk.origTss0ColorArg1);
        pDev->GetTextureStageState(0, D3DTSS_COLORARG2,             &bk.origTss0ColorArg2);
        pDev->GetTextureStageState(0, D3DTSS_ALPHAOP,               &bk.origTss0AlphaOp);
        pDev->GetTextureStageState(0, D3DTSS_ALPHAARG1,             &bk.origTss0AlphaArg1);
        pDev->GetTextureStageState(0, D3DTSS_ALPHAARG2,             &bk.origTss0AlphaArg2);
        pDev->GetTextureStageState(0, D3DTSS_TEXCOORDINDEX,         &bk.origTss0TexCoordIdx);
        pDev->GetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, &bk.origTss0TexXform);
        pDev->GetTextureStageState(0, D3DTSS_RESULTARG,             &bk.origTss0ResultArg);
        pDev->GetTextureStageState(1, D3DTSS_COLOROP,               &bk.origTss1ColorOp);
        pDev->GetTextureStageState(1, D3DTSS_ALPHAOP,               &bk.origTss1AlphaOp);
        pDev->GetSamplerState(0, D3DSAMP_SRGBTEXTURE,               &bk.origSamp0Srgb);
        bk.active = true;

        PrepareVanillaDrawState(false);

        if (isTransparentText)
        {
            ForceRwAndD3DRenderState(pDev, D3DRS_ALPHATESTENABLE, TRUE);
            ForceRwAndD3DRenderState(pDev, D3DRS_ALPHAREF, static_cast<uint32_t>(g_nCutoutAlphaRef));
            ForceRwAndD3DRenderState(pDev, D3DRS_ALPHABLENDENABLE, TRUE);
            ForceRwAndD3DRenderState(pDev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            ForceRwAndD3DRenderState(pDev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        }
        else
        {
            ForceRwAndD3DRenderState(pDev, D3DRS_ALPHATESTENABLE, FALSE);
            ForceRwAndD3DRenderState(pDev, D3DRS_ALPHABLENDENABLE, FALSE);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void RestoreLocalVanillaState(LocalVanillaStateBackup& bk)
{
    if (!bk.active || !bk.pDev)
        return;

    __try {
        IDirect3DDevice9* pDev = bk.pDev;
        for (int i = 0; i < kSnapshotSavedRSCount; ++i)
            ForceRwAndD3DRenderState(pDev, kSnapshotSavedRS[i], bk.origRS[i]);
        ForceRwAndD3DRenderState(pDev, D3DRS_ALPHABLENDENABLE, bk.origAlphaBlend);
        ForceRwAndD3DRenderState(pDev, D3DRS_SRCBLEND,         bk.origSrcBlend);
        ForceRwAndD3DRenderState(pDev, D3DRS_DESTBLEND,        bk.origDestBlend);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLOROP,               bk.origTss0ColorOp);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLORARG1,             bk.origTss0ColorArg1);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_COLORARG2,             bk.origTss0ColorArg2);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAOP,               bk.origTss0AlphaOp);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAARG1,             bk.origTss0AlphaArg1);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_ALPHAARG2,             bk.origTss0AlphaArg2);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_TEXCOORDINDEX,         bk.origTss0TexCoordIdx);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, bk.origTss0TexXform);
        ForceRwAndD3DTSS(pDev, 0, D3DTSS_RESULTARG,             bk.origTss0ResultArg);
        ForceRwAndD3DTSS(pDev, 1, D3DTSS_COLOROP,               bk.origTss1ColorOp);
        ForceRwAndD3DTSS(pDev, 1, D3DTSS_ALPHAOP,               bk.origTss1AlphaOp);
        pDev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE,           bk.origSamp0Srgb);

        for (DWORD s = 0; s < 4; ++s)
        {
            pDev->SetTexture(s, bk.origTex[s]);
            if (bk.origTex[s])
            {
                bk.origTex[s]->Release();
                bk.origTex[s] = nullptr;
            }
        }

        pDev->SetVertexShader(bk.origVS);
        pDev->SetPixelShader(bk.origPS);
        if (bk.origVS) { bk.origVS->Release(); bk.origVS = nullptr; }
        if (bk.origPS) { bk.origPS->Release(); bk.origPS = nullptr; }

        InvalidateRwD3D9ShaderCache();
        *reinterpret_cast<void**>(0x00C9A508) = nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    bk.active = false;
}

static bool IsEntityDefaultPipeline(void* cEntity)
{
    if (!cEntity || !IsLikelyUserPtr(cEntity))
        return false;
    __try {
        uint8_t* rwObj = *reinterpret_cast<uint8_t**>(reinterpret_cast<uint8_t*>(cEntity) + 0x18);
        if (!rwObj || !IsLikelyUserPtr(rwObj))
            return false;
        // RwObject::type == 1 (rpATOMIC)
        if (rwObj[0] != 1)
            return false;
        void* pipe = *reinterpret_cast<void**>(rwObj + 0x6C); // RpAtomic::pipeline
        return (pipe == nullptr);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* __cdecl Hook_RwCameraBeginUpdate(void* cam)
{
    RwCameraUpdateFn origFn = reinterpret_cast<RwCameraUpdateFn>(g_origRwCameraBeginUpdate);
    if (!g_bFixPreviewModels || !origFn)
        return origFn ? origFn(cam) : nullptr;

    void* mainCam = *reinterpret_cast<void**>(0x00C1703C); // Scene.m_pRwCamera
    // Self-heal if a prior snapshot camera never received RwCameraEndUpdate
    if (cam == mainCam && s_nSnapshotDepth > 0)
    {
        Log("[SampFixes] Warning: clearing stuck snapshot state (depth=%d, cam=%p)\n",
            s_nSnapshotDepth, s_pActiveSnapshotCam);
        s_nSnapshotDepth = 0;
        s_pActiveSnapshotCam = nullptr;
        ReleaseSnapshotSavedComState();
    }

    bool isSnap = IsNonPSOffscreenCamera(cam);
    bool capturedSnapshotState = false;
    if (isSnap && s_nSnapshotDepth == 0)
    {
        __try {
            IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
            if (pDev && IsLikelyUserPtr(pDev))
            {
                ReleaseSnapshotSavedComState();
                pDev->GetVertexShader(&s_pSnapshotOrigVS);
                pDev->GetPixelShader(&s_pSnapshotOrigPS);

                for (DWORD i = 0; i < 3; ++i)
                {
                    s_pSnapshotOrigMRT[i] = nullptr;
                    if (FAILED(pDev->GetRenderTarget(i + 1, &s_pSnapshotOrigMRT[i])))
                        s_pSnapshotOrigMRT[i] = nullptr;
                }

                for (int i = 0; i < kSnapshotSavedRSCount; ++i)
                    pDev->GetRenderState(kSnapshotSavedRS[i], &s_savedRS[i]);
                pDev->GetTextureStageState(0, D3DTSS_TEXCOORDINDEX, &s_savedTSS0TexCoordIdx);
                pDev->GetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, &s_savedTSS0TexXform);
                pDev->GetTextureStageState(0, D3DTSS_RESULTARG, &s_savedTSS0ResultArg);
                pDev->GetSamplerState(0, D3DSAMP_SRGBTEXTURE, &s_savedSamp0Srgb);
                s_hasSavedRS = true;
                capturedSnapshotState = true;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            ReleaseSnapshotSavedComState();
        }
    }

    void* ret = origFn(cam);

    if (isSnap)
    {
        if (!ret)
        {
            // RwCameraBeginUpdate failed — SA-MP will NOT call EndUpdate, so unwind immediately.
            if (capturedSnapshotState)
                ReleaseSnapshotSavedComState();
            return nullptr;
        }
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
                        for (int i = 0; i < kSnapshotSavedRSCount; ++i)
                            ForceRwAndD3DRenderState(pDev, kSnapshotSavedRS[i], s_savedRS[i]);
                        ForceRwAndD3DTSS(pDev, 0, D3DTSS_TEXCOORDINDEX, s_savedTSS0TexCoordIdx);
                        ForceRwAndD3DTSS(pDev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, s_savedTSS0TexXform);
                        ForceRwAndD3DTSS(pDev, 0, D3DTSS_RESULTARG, s_savedTSS0ResultArg);
                        pDev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, s_savedSamp0Srgb);
                        s_hasSavedRS = false;
                    }

                    pDev->SetVertexShader(s_pSnapshotOrigVS);
                    pDev->SetPixelShader(s_pSnapshotOrigPS);
                    ReleaseSnapshotSavedComState();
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
            Log("[SampFixes] Snapshot MapCB #%d: obj=%p flags=0x%X meshes=%d tex=%p col=0x%08X vAlpha=%d light=%u amb=0x%08X tci=%u xform=%u srgb=%u\n",
                s_logMapCount, object, flags, numMeshes, matTex, matCol, vAlpha, rwLight, rwAmb,
                static_cast<unsigned>(s_savedTSS0TexCoordIdx),
                static_cast<unsigned>(s_savedTSS0TexXform),
                static_cast<unsigned>(s_savedSamp0Srgb));
        }
        PrepareVanillaDrawState(false);
        const bool ok = CallVanillaRenderCBSafe(
            reinterpret_cast<RwD3D9RenderCBFn>(0x00756DF0), repEntry, object, type, flags, "SnapshotMapCB");
        if (loggedThis)
            Log("[SampFixes] Snapshot MapCB #%d done (ok=%d)\n", s_logMapCount, ok ? 1 : 0);
        return;
    }

    if (!g_origPSMapRenderCB)
        return;

    // Catch ALL SA-MP custom-material / MaterialText objects here too — including vehicle-attached
    // objects that samp.dll renders directly via RpClumpRender (bypassing CObject::Render 0x0059F180).
    // Also disable Proper Shaders' BatchMapDraws for this single draw so deferred batching never
    // executes AFTER samp.dll PostRender / RestoreMaterialTextSlots restores dummyD3D & base RpMaterials.
    SavedRasterSlot saved[16] = {};
    int             savedCount = 0;
    bool            isSampObj  = false;
    bool            didBypassBatch = false;
    uint8_t         origBatchMap = 0;

    if (BeginSampObjectRender(saved, savedCount, isSampObj, "MapCB"))
    {
        g_bMapCBHitInCurrentObject = true;

        // If this SA-MP MaterialText object ONLY executes in Forward Pass 0 (e.g. DRAW_LAST
        // SAMP.ide Plane002 19476 RO badge / server signs rendered in RenderAttachedAlpha, never
        // visited in G-buffer pass 1), Proper Shaders' deferred MapRenderCB skips or draws it as
        // a flat untextured grey silhouette. Render it cleanly via vanilla rxD3D9DefaultRenderCallback!
        const int32_t curPass = g_pPSRenderPass ? *g_pPSRenderPass : -1;
        const bool isDeferredOn = (g_pbPSDeferredEnabled != nullptr && *g_pbPSDeferredEnabled != 0);
        const bool notInPass1 = HasAnyActiveMaterialTextNotInPass1();
        if (g_bFixMaterialText &&
            g_activeTextCount > 0 &&
            isDeferredOn &&
            curPass == 0 &&
            !IsProperShadersAuxPass() &&
            notInPass1 &&
            repEntry && IsLikelyUserPtr(repEntry))
        {
            static int s_loggedPass0Vanilla = 0;
            if (s_loggedPass0Vanilla < 12)
            {
                ++s_loggedPass0Vanilla;
                Log("[SampFixes] MapCB Pass-0 MaterialText -> vanilla rxD3D9DefaultRenderCallback (obj=%p slots=%d alpha=%d)\n",
                    object, g_activeTextCount, HasAnyActiveTransparentMaterialText() ? 1 : 0);
            }
            LocalVanillaStateBackup bk = {};
            CaptureAndPrepareLocalVanillaState(bk, HasAnyActiveTransparentMaterialText());
            __try
            {
                CallVanillaRenderCBSafe(
                    reinterpret_cast<RwD3D9RenderCBFn>(0x00756DF0), repEntry, object, type, flags, "SampPass0MapCB");
            }
            __finally
            {
                RestoreLocalVanillaState(bk);
                RestoreMaterialTextSlots(saved, savedCount, isSampObj);
            }
            return;
        }

        if (g_pbPSBatchMap && IsLikelyUserPtr(g_pbPSBatchMap))
        {
            origBatchMap = *g_pbPSBatchMap;
            if (origBatchMap != 0)
            {
                *g_pbPSBatchMap = 0;
                didBypassBatch = true;
            }
        }
    }

    __try
    {
        reinterpret_cast<RwD3D9RenderCBFn>(g_origPSMapRenderCB)(repEntry, object, type, flags);
    }
    __finally
    {
        if (didBypassBatch && g_pbPSBatchMap && IsLikelyUserPtr(g_pbPSBatchMap))
            *g_pbPSBatchMap = origBatchMap;
        RestoreMaterialTextSlots(saved, savedCount, isSampObj);
    }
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
// CObject::Render (0x0059F180) & MapRenderCB Shared MaterialText D3D9 Bridge
// ----------------------------------------------------------------------------
static inline bool IsBlankTexture(const RwTexturePartial* tex)
{
    if (!IsLikelyUserPtr(tex)) return false;
    if (g_ppBlankTex && IsLikelyUserPtr(g_ppBlankTex) && *g_ppBlankTex && tex == *g_ppBlankTex)
        return true;
    return strncmp(tex->name, "blanktex", 8) == 0;
}

static bool IsActiveMaterialText(const RwTexturePartial* tex, bool* outIsTransparent = nullptr)
{
    if (!tex || g_activeTextCount <= 0) return false;
    for (int i = 0; i < g_activeTextCount; ++i)
    {
        if (g_activeTextSlots[i].rwTex == tex)
        {
            if (outIsTransparent)
                *outIsTransparent = g_activeTextSlots[i].isTransparent;
            return true;
        }
    }
    return false;
}

static bool IsActiveTransparentMaterialText(const RwTexturePartial* tex)
{
    bool isTrans = false;
    return IsActiveMaterialText(tex, &isTrans) && isTrans;
}

static bool BeginSampObjectRender(SavedRasterSlot* saved, int& savedCount, bool& outIsSampObj, const char* sourceTag)
{
    savedCount = 0;
    outIsSampObj = false;

    __try {
        outIsSampObj = (g_pbIsRenderingSampObject != nullptr &&
                        g_ppCurrentRenderingSampObject != nullptr &&
                        *g_pbIsRenderingSampObject != 0 &&
                        *g_ppCurrentRenderingSampObject != nullptr);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        outIsSampObj = false;
    }

    if (!outIsSampObj)
        return false;

    ++g_sampObjRenderDepth;
    if (g_sampObjRenderDepth > 1)
        return true; // Outer frame (CObject::Render) already swapped MaterialText slots

    g_activeTextCount = 0;
    g_bCurSampObjHasBlankTex = false;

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
                if (!rwTex || !IsLikelyUserPtr(rwTex))
                    continue;

                if (IsBlankTexture(rwTex))
                    g_bCurSampObjHasBlankTex = true;

                if (!g_bFixMaterialText)
                    continue;

                IDirect3DTexture9* dummyD3D = dummyArr[slot];
                IDirect3DTexture9* realD3D  = realArr[slot];
                if (!dummyD3D || !realD3D)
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

                // Log first 12 distinct realD3D textures swapped across CObjectRender & MapCB
                static IDirect3DTexture9* s_loggedTex[12] = {};
                static int s_loggedSwapCount = 0;
                if (s_loggedSwapCount < 12)
                {
                    bool seen = false;
                    for (int k = 0; k < s_loggedSwapCount; ++k)
                    {
                        if (s_loggedTex[k] == realD3D) { seen = true; break; }
                    }
                    if (!seen)
                    {
                        s_loggedTex[s_loggedSwapCount++] = realD3D;
                        Log("[SampFixes] Swapped slot %d via %s: obj=%p dummy=%p -> real=%p (%ux%u, fmt=0x%X, alpha=%d, blankSibling=%d, pass=%d)\n",
                            slot, sourceTag, sampObj, dummyD3D, realD3D, desc.Width, desc.Height, desc.Format,
                            isAlpha ? 1 : 0, g_bCurSampObjHasBlankTex ? 1 : 0,
                            g_pPSRenderPass ? *g_pPSRenderPass : -1);
                    }
                }
            }

            if (savedCount > 0)
            {
                // Ensure RW's stage-0 texture cache does not skip binding realD3D if the same RwRaster* was cached
                *reinterpret_cast<void**>(0x00C9A508) = nullptr;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    return true;
}

static void RestoreMaterialTextSlots(SavedRasterSlot* saved, int savedCount, bool isSampObj)
{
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
            // Invalidate RenderWare's cached D3D9 texture, shader & surface-property caches
            InvalidateRwD3D9ShaderCache();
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
            g_bCurSampObjHasBlankTex = false;
            g_bCurMeshUseCutoutAlphaRef = false;
        }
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

    NotifyVideoModeFixedInChatIfPending();

    typedef void(__thiscall* CObjectRenderFn)(void*);
    CObjectRenderFn origFn = reinterpret_cast<CObjectRenderFn>(g_origCObjectRender);

    SavedRasterSlot saved[16] = {};
    int             savedCount = 0;
    bool            isSampObj  = false;
    LocalVanillaStateBackup vanillaBk = {};
    const bool outerObject = (g_sampObjRenderDepth == 0);

    if (outerObject)
        g_bMapCBHitInCurrentObject = false;

    BeginSampObjectRender(saved, savedCount, isSampObj, "CObjectRender");

    // If a SA-MP MaterialText object uses GTA SA's default atomic pipeline (pipeline == nullptr,
    // e.g. SAMP.ide Plane002 19476 with PRELIT=0 & DRAW_LAST), it bypasses Proper Shaders' MapRenderCB
    // and calls rxD3D9DefaultRenderCallback directly — isolate vanilla D3D9 state when in Forward Pass 0
    // so leftover Proper Shaders PS/VS/TSS never flatten it into a solid grey box!
    if (outerObject &&
        isSampObj &&
        savedCount > 0 &&
        g_origPSMapRenderCB != nullptr &&
        !IsProperShadersAuxPass() &&
        (g_pPSRenderPass == nullptr || *g_pPSRenderPass == 0) &&
        IsEntityDefaultPipeline(self))
    {
        static int s_loggedDefaultPipe = 0;
        if (s_loggedDefaultPipe < 12)
        {
            ++s_loggedDefaultPipe;
            Log("[SampFixes] Default-pipe MaterialText in CObject::Render -> isolating vanilla state (self=%p slots=%d alpha=%d pass=%d)\n",
                self, savedCount, HasAnyActiveTransparentMaterialText() ? 1 : 0,
                g_pPSRenderPass ? *g_pPSRenderPass : -1);
        }
        CaptureAndPrepareLocalVanillaState(vanillaBk, HasAnyActiveTransparentMaterialText());
    }

    __try
    {
        origFn(self);
    }
    __finally
    {
        if (vanillaBk.active)
            RestoreLocalVanillaState(vanillaBk);

        if (outerObject && isSampObj && savedCount > 0 && !g_bMapCBHitInCurrentObject && !vanillaBk.active)
        {
            static int s_loggedNoMapCB = 0;
            if (s_loggedNoMapCB < 8)
            {
                ++s_loggedNoMapCB;
                Log("[SampFixes] Note: MaterialText self=%p did NOT hit MapCB (pass=%d, defPipe=%d)\n",
                    self, g_pPSRenderPass ? *g_pPSRenderPass : -1, IsEntityDefaultPipeline(self) ? 1 : 0);
            }
        }

        RestoreMaterialTextSlots(saved, savedCount, isSampObj);
    }
}

// ----------------------------------------------------------------------------
// Proper Shaders Compatibility Wrappers
// ----------------------------------------------------------------------------
static int __cdecl Hook_RwRenderStateSet(int state, uint32_t value)
{
    if (g_bCurMeshUseCutoutAlphaRef &&
        state == RW_RENDERSTATE_ALPHATESTFUNCTIONREF &&
        value > static_cast<uint32_t>(g_nCutoutAlphaRef))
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

    RwTexturePartial* matTex = nullptr;
    bool isCutoutSampSticker = false;
    bool isTransparentText   = false;
    uint8_t origColorA       = 0xFF;
    bool normalizedColorA    = false;

    if (mat && IsLikelyUserPtr(mat))
    {
        __try {
            matTex = mat->texture;
            origColorA = mat->colorA;

            if (g_bHideBlankTex && matTex && IsBlankTexture(matTex))
            {
                static int s_loggedBlanks = 0;
                if (s_loggedBlanks < 5)
                {
                    ++s_loggedBlanks;
                    Log("[SampFixes] Blocked blanktex on material %p (tex=%p name=%.16s pass=%d depth=%d)\n",
                        mat, matTex, matTex->name, g_pPSRenderPass ? *g_pPSRenderPass : -1, g_sampObjRenderDepth);
                }
                if (pOut4) *pOut4 = 0;
                if (pOut5) *pOut5 = 0;
                if (pOut6) *pOut6 = 0;
                return 0;
            }

            if (g_bCutoutTransparent && g_sampObjRenderDepth > 0 && matTex && IsLikelyUserPtr(matTex))
            {
                isTransparentText = IsActiveTransparentMaterialText(matTex);

                // Also detect SA-MP vehicle/world cutout stickers (e.g. heart sticker 2273 with
                // slot 0 = blanktex and slot 1 = CJ_NEON_HEART tinted with ARGB like 0xFD0FFDC8):
                // Proper Shaders disables AlphaCutout whenever mat->colorA != 0xFF, forcing a
                // Forward pass 0 reflective rectangle box around the sticker.
                if (!isTransparentText &&
                    origColorA >= 0x80u &&
                    HasAlphaRasterFormat(matTex) &&
                    (g_bCurSampObjHasBlankTex || _strnicmp(matTex->name, "CJ_NEON_", 8) == 0))
                {
                    isCutoutSampSticker = true;
                }

                // Temporarily normalize near-opaque colorA (e.g. 0xAA/0xF7/0xFC/0xFD/0xFE) to 0xFF
                // during Proper Shaders' alpha classification so AlphaCutout stays enabled.
                if ((isTransparentText || isCutoutSampSticker) && origColorA >= 0x80u && origColorA < 0xFFu)
                {
                    mat->colorA = 0xFFu;
                    normalizedColorA = true;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            matTex = nullptr;
            isTransparentText = false;
            isCutoutSampSticker = false;
            normalizedColorA = false;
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

    if (normalizedColorA && mat && IsLikelyUserPtr(mat))
    {
        __try {
            mat->colorA = origColorA;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    if (retVal != 0 &&
        g_pPSRenderPass != nullptr &&
        *g_pPSRenderPass == 1 &&
        g_sampObjRenderDepth > 0 &&
        matTex != nullptr &&
        IsActiveMaterialText(matTex))
    {
        // Mark ALL MaterialText (both opaque and transparent) drawn in G-buffer pass 1
        // so Pass-0 vanilla fallback only runs for objects truly skipped in pass 1.
        MarkDrawnInPass1(matTex);
    }

    if (retVal != 0 &&
        g_bCutoutTransparent &&
        (isTransparentText || isCutoutSampSticker) &&
        g_pPSRenderPass != nullptr &&
        (g_pbPSDeferredEnabled == nullptr || *g_pbPSDeferredEnabled != 0) &&
        matTex != nullptr)
    {
        __try {
            int32_t pass = *g_pPSRenderPass;
            if (pass == 0)
            {
                // Only suppress Forward pass 0 if this texture ALREADY drew cleanly in G-buffer pass 1
                // this frame — never hide DRAW_LAST / RenderAttachedAlpha objects that only run in pass 0!
                if (WasDrawnInPass1ThisFrame(matTex))
                {
                    static int s_loggedSkip0 = 0;
                    if (s_loggedSkip0 < 8)
                    {
                        ++s_loggedSkip0;
                        Log("[SampFixes] Skipped Forward pass 0 for cutout SA-MP %s tex=%p (%.16s, origA=0x%02X)\n",
                            isTransparentText ? "MaterialText" : "Sticker", matTex, matTex->name, origColorA);
                    }
                    return 0;
                }
                // Drawn only in pass 0 (e.g. DRAW_LAST attached object): keep visible with crisp cutout ref
                g_bCurMeshUseCutoutAlphaRef = true;
            }
            else if (pass == 1)
            {
                MarkDrawnInPass1(matTex);
                g_bCurMeshUseCutoutAlphaRef = true;

                static int s_loggedPass1 = 0;
                if (s_loggedPass1 < 8)
                {
                    ++s_loggedPass1;
                    Log("[SampFixes] Cutout pass 1 (ref=%d) for SA-MP %s tex=%p (%.16s, origA=0x%02X)\n",
                        g_nCutoutAlphaRef, isTransparentText ? "MaterialText" : "Sticker",
                        matTex, matTex->name, origColorA);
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
    __try
    {
        __asm {
            push arg2
            push arg1
            push arg0
            mov edx, edxArg
            mov ecx, ecxArg
            call orig
            add esp, 0Ch
        }
    }
    __finally
    {
        if (swappedRenderState && fpSlot && g_origRwRenderStateSet)
        {
            *fpSlot = g_origRwRenderStateSet;
            VirtualProtect(fpSlot, sizeof(void*), oldProt, &oldProt);
        }

        g_bCurMeshUseCutoutAlphaRef = false;
    }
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

    // 4. Locate and resolve BatchDraws variables in Proper Shaders (BatchMapDraws, BatchVehicleDraws, BatchPedDraws)
    // Primary: anchor on exact "BatchMapDraws" string reference -> sete byte ptr [addr] (avoids UseD3D9Proxy off-by-one).
    static const uint8_t kSetePat[] = { 0x0F, 0x94, 0x05 };
    const uint8_t* batchStr = FindBytesInModule(hPS, reinterpret_cast<const uint8_t*>("BatchMapDraws"), 14);
    if (batchStr)
    {
        uint32_t strVA = reinterpret_cast<uint32_t>(batchStr);
        uint8_t vaBytes[4];
        memcpy(vaBytes, &strVA, 4);
        const uint8_t* strRef = FindPattern(textStart, textSize, vaBytes, "xxxx");
        if (strRef && strRef + 0x50 <= textStart + textSize)
        {
            const uint8_t* seteHit = FindPattern(strRef, 0x48, kSetePat, "xxx");
            if (seteHit)
            {
                uint8_t* addrMap = *reinterpret_cast<uint8_t* const*>(seteHit + 3);
                if (IsLikelyUserPtr(addrMap))
                {
                    g_pbPSBatchMap = addrMap;
                    g_pbPSBatchVeh = addrMap + 1;
                    g_pbPSBatchPed = addrMap + 2;
                    Log("[SampFixes] Resolved ProperShaders batching (exact): Map=0x%p(val=%u), Veh=0x%p, Ped=0x%p\n",
                        g_pbPSBatchMap, static_cast<unsigned>(*g_pbPSBatchMap), g_pbPSBatchVeh, g_pbPSBatchPed);
                }
            }
        }
    }
    if (!g_pbPSBatchMap)
    {
        // Fallback: 4 consecutive sete bytes (UseD3D9Proxy, BatchMapDraws, BatchVehicleDraws, BatchPedDraws)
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
                                const uint8_t* hit4 = FindPattern(hit3 + 7, 120, kSetePat, "xxx");
                                uint8_t* addr4 = hit4 ? *reinterpret_cast<uint8_t* const*>(hit4 + 3) : nullptr;
                                if (addr4 == addr1 + 3)
                                {
                                    // 4-byte block: UseD3D9Proxy, BatchMapDraws, BatchVehicleDraws, BatchPedDraws
                                    g_pbPSBatchMap = addr2;
                                    g_pbPSBatchVeh = addr3;
                                    g_pbPSBatchPed = addr4;
                                }
                                else
                                {
                                    g_pbPSBatchMap = addr1;
                                    g_pbPSBatchVeh = addr2;
                                    g_pbPSBatchPed = addr3;
                                }
                                Log("[SampFixes] Resolved ProperShaders batching (fallback): Map=0x%p(val=%u), Veh=0x%p, Ped=0x%p\n",
                                    g_pbPSBatchMap, static_cast<unsigned>(*g_pbPSBatchMap), g_pbPSBatchVeh, g_pbPSBatchPed);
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
    }

    // 5. Hook Proper Shaders' MapRenderCB (always needed for SA-MP attached object / BatchMapDraws bridge
    //    AND preview models) + Vehicle/Skin RenderCBs & RwCameraBegin/EndUpdate for preview snapshots.
    if (g_bFixPreviewModels || g_bFixMaterialText || g_bHideBlankTex || g_bCutoutTransparent)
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
