#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>

// ============================================================================
// Checkpoints.asi by moduri.ro
//
// Modern GTA 6-style holographic 3D world checkpoints for GTA SA / SA-MP:
//   - Hooks C3dMarker::Render  (0x007223D0) for MARKER3D_CYLINDER & TUBE
//   - Hooks CCheckpoint::Render (0x00725C00) for SA-MP ground & race checkpoints
//   - Smooth 48-segment vertical gradient light cylinder, crisp neon base ring,
//     soft radial ground halo, animated rising scan-ring, and a crisp shaded
//     3D directional arrow for race checkpoints (Driving School, races, etc.).
//   - Compatible with both vanilla D3D9 and Proper Shaders (auto-skips shadow
//     and envmap passes, respects reversed depth).
// ============================================================================

static HMODULE g_hSelf = nullptr;
static HANDLE  g_hInitThread = nullptr;
static volatile LONG g_bShuttingDown = 0;

static char g_moduleDir[MAX_PATH] = {};
static char g_iniPath[MAX_PATH]   = {};

// Config
static bool g_bEnabled       = true;
static bool g_bShowRaceArrow = true;
static int  g_nColorR        = 139; // MODURI.RO Purple (#8B5CF6)
static int  g_nColorG        = 92;
static int  g_nColorB        = 246;
static bool g_bOverrideRed   = true;

// Proper Shaders pass flags (optional, auto-detected if ProperShaders.asi is loaded)
static const uint8_t* g_pbPSInShadowPass = nullptr;
static const uint8_t* g_pbPSInEnvMapPass = nullptr;

// Trampolines
static void* g_origC3dMarkerRender   = nullptr;
static void* g_origCCheckpointRender = nullptr;

static void InitModulePaths()
{
    char fullPath[MAX_PATH] = {};
    if (GetModuleFileNameA(g_hSelf, fullPath, MAX_PATH))
    {
        char* lastSlash = strrchr(fullPath, '\\');
        if (lastSlash)
            *lastSlash = '\0';
        strncpy(g_moduleDir, fullPath, MAX_PATH - 1);
    }
    snprintf(g_iniPath, sizeof(g_iniPath), "%s\\Checkpoints.ini", g_moduleDir);
}

static void LoadConfig()
{
    const DWORD attr = GetFileAttributesA(g_iniPath);
    if (attr == INVALID_FILE_ATTRIBUTES)
    {
        FILE* f = fopen(g_iniPath, "w");
        if (f)
        {
            fputs(
                "; ==============================================================================\n"
                "; Checkpoints.ini by moduri.ro\n"
                "; Modern GTA 6-style holographic 3D checkpoints for GTA SA / SA-MP\n"
                "; ==============================================================================\n\n"
                "[Checkpoints]\n"
                "Enabled=1\n"
                "ShowRaceArrow=1\n"
                "OverrideRedColor=1\n"
                "ColorR=139\n"
                "ColorG=92\n"
                "ColorB=246\n",
                f);
            fclose(f);
        }
    }

    g_bEnabled       = GetPrivateProfileIntA("Checkpoints", "Enabled", 1, g_iniPath) != 0;
    g_bShowRaceArrow = GetPrivateProfileIntA("Checkpoints", "ShowRaceArrow", 1, g_iniPath) != 0;
    g_bOverrideRed   = GetPrivateProfileIntA("Checkpoints", "OverrideRedColor", 1, g_iniPath) != 0;
    g_nColorR        = std::clamp(static_cast<int>(GetPrivateProfileIntA("Checkpoints", "ColorR", 139, g_iniPath)), 0, 255);
    g_nColorG        = std::clamp(static_cast<int>(GetPrivateProfileIntA("Checkpoints", "ColorG", 92, g_iniPath)), 0, 255);
    g_nColorB        = std::clamp(static_cast<int>(GetPrivateProfileIntA("Checkpoints", "ColorB", 246, g_iniPath)), 0, 255);
}

static void InvalidateRwD3D9Cache()
{
    *reinterpret_cast<unsigned*>(0x008E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x008E2444)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E2448)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E244C)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x008E2450)    = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
}

static bool InstallJumpHook(void* target, void* detour, void** outTrampoline, size_t stealLen)
{
    if (!target || !detour || stealLen < 5)
        return false;

    uint8_t* tramp = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, stealLen + 5, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!tramp)
        return false;

    memcpy(tramp, target, stealLen);
    tramp[stealLen] = 0xE9;
    *reinterpret_cast<int32_t*>(tramp + stealLen + 1) =
        static_cast<int32_t>((reinterpret_cast<uint8_t*>(target) + stealLen) - (tramp + stealLen + 5));

    DWORD trampOldProt = 0;
    if (!VirtualProtect(tramp, stealLen + 5, PAGE_EXECUTE_READ, &trampOldProt))
    {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), tramp, stealLen + 5);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, stealLen, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }

    uint8_t* p = reinterpret_cast<uint8_t*>(target);
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) =
        static_cast<int32_t>(reinterpret_cast<uint8_t*>(detour) - (p + 5));
    for (size_t i = 5; i < stealLen; ++i)
        p[i] = 0x90;

    FlushInstructionCache(GetCurrentProcess(), target, stealLen);
    VirtualProtect(target, stealLen, oldProt, &oldProt);

    *outTrampoline = tramp;
    return true;
}

struct CheckpointVertex
{
    float    x, y, z;
    D3DCOLOR color;
};

static bool RenderEnhancedCheckpoint(
    float cx, float cy, float cz, float diameter,
    uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca,
    bool hasDirection = false, float dirX = 0.0f, float dirY = 0.0f, float dirZ = 0.0f)
{
    IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
    if (!pDev)
        return false;

    if ((g_pbPSInShadowPass && *g_pbPSInShadowPass) ||
        (g_pbPSInEnvMapPass && *g_pbPSInEnvMapPass))
        return true;

    // In GTA SA, m_fSize is the full diameter (cylinder.dff has radius 0.5)
    const float r = std::clamp(diameter * 0.5f, 0.35f, 15.0f);
    const float height = std::clamp(r * 1.45f, 1.85f, 4.2f);
    const float baseZ = cz + 0.035f;

    int rCol = g_nColorR, gCol = g_nColorG, bCol = g_nColorB;
    const bool isVanillaRed = (cr > 140 && cg < 80 && cb < 80);
    if (!g_bOverrideRed || (!isVanillaRed && (cr > 20 || cg > 20 || cb > 20)))
    {
        rCol = cr;
        gCol = cg;
        bCol = cb;
    }
    const float alphaScale = std::clamp(static_cast<float>(ca) / 210.0f, 0.55f, 1.0f);

    const int hiR = (std::min)(255, rCol + 82);
    const int hiG = (std::min)(255, gCol + 122);
    const int hiB = (std::min)(255, bCol + 9);

    const float t = static_cast<float>(GetTickCount() % 600000u) * 0.001f;
    const float pulse = 0.86f + 0.14f * sinf(t * 2.8f);
    const float scanPhase = fmodf(t * 0.52f, 1.0f);
    const float scanEase = 1.0f - (1.0f - scanPhase) * (1.0f - scanPhase);
    const float scanAlpha = sinf(scanPhase * 3.14159265f);

    constexpr int kSegs = 48;
    static float s_cosT[kSegs + 1];
    static float s_sinT[kSegs + 1];
    static bool  s_trigInit = false;
    if (!s_trigInit)
    {
        for (int i = 0; i <= kSegs; ++i)
        {
            const float ang = (static_cast<float>(i) / static_cast<float>(kSegs)) * 6.283185307f;
            s_cosT[i] = cosf(ang);
            s_sinT[i] = sinf(ang);
        }
        s_trigInit = true;
    }

    auto makeCol = [](int a, int rv, int gv, int bv) -> D3DCOLOR {
        return D3DCOLOR_ARGB(std::clamp(a, 0, 255), std::clamp(rv, 0, 255), std::clamp(gv, 0, 255), std::clamp(bv, 0, 255));
    };

    IDirect3DStateBlock9* pSB = nullptr;
    if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &pSB)) || !pSB)
        return false;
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
    pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
    pDev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

    CheckpointVertex strip[(kSegs + 1) * 2];

    // ---- PASS 1: Standard Alpha Blend ----
    {
        CheckpointVertex fan[kSegs + 2];
        const D3DCOLOR colCenter = makeCol(static_cast<int>(28.0f * alphaScale), rCol, gCol, bCol);
        const D3DCOLOR colEdge   = makeCol(static_cast<int>(88.0f * alphaScale * pulse), rCol, gCol, bCol);
        fan[0] = { cx, cy, baseZ, colCenter };
        for (int i = 0; i <= kSegs; ++i)
            fan[i + 1] = { cx + s_cosT[i] * r, cy + s_sinT[i] * r, baseZ, colEdge };
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, kSegs, fan, sizeof(CheckpointVertex));
    }

    // 1b. Smooth vertical gradient cylinder:
    //     - Rich glowing lower body (~0..3m) around the player/car
    //     - Soft, sleek translucent sky-beacon tail extending high (~18-24m) so /find & distant
    //       checkpoints are easy to spot over cars/buildings without blocking the sky like vanilla
    const float beaconH = std::clamp(r * 8.0f, 16.0f, 26.0f);
    static constexpr float kBandZFrac[7] = { 0.00f, 0.04f, 0.11f, 0.22f, 0.45f, 0.75f, 1.00f };
    static constexpr float kBandA[7]     = { 130.0f, 82.0f, 44.0f, 26.0f, 16.0f,  7.0f,  0.0f };
    for (int b = 0; b < 6; ++b)
    {
        const float z0 = baseZ + beaconH * kBandZFrac[b];
        const float z1 = baseZ + beaconH * kBandZFrac[b + 1];
        const D3DCOLOR c0 = makeCol(static_cast<int>(kBandA[b] * alphaScale * pulse), rCol, gCol, bCol);
        const D3DCOLOR c1 = makeCol(static_cast<int>(kBandA[b + 1] * alphaScale * pulse), rCol, gCol, bCol);
        for (int i = 0; i <= kSegs; ++i)
        {
            const float px = cx + s_cosT[i] * r;
            const float py = cy + s_sinT[i] * r;
            strip[i * 2 + 0] = { px, py, z0, c0 };
            strip[i * 2 + 1] = { px, py, z1, c1 };
        }
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, kSegs * 2, strip, sizeof(CheckpointVertex));
    }

    // ---- PASS 2: Additive Holographic Glow ----
    pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);

    const float ringThick = std::clamp(r * 0.075f, 0.07f, 0.24f);
    {
        const float rIn = (std::max)(0.05f, r - ringThick);
        const D3DCOLOR cOut = makeCol(static_cast<int>(225.0f * alphaScale * pulse), hiR, hiG, hiB);
        const D3DCOLOR cIn  = makeCol(static_cast<int>(60.0f * alphaScale * pulse), rCol, gCol, bCol);
        for (int i = 0; i <= kSegs; ++i)
        {
            strip[i * 2 + 0] = { cx + s_cosT[i] * rIn, cy + s_sinT[i] * rIn, baseZ + 0.012f, cIn };
            strip[i * 2 + 1] = { cx + s_cosT[i] * r,   cy + s_sinT[i] * r,   baseZ + 0.012f, cOut };
        }
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, kSegs * 2, strip, sizeof(CheckpointVertex));
    }

    {
        const float rOut = r + std::clamp(r * 0.18f, 0.15f, 0.60f);
        const D3DCOLOR cIn  = makeCol(static_cast<int>(100.0f * alphaScale * pulse), rCol, gCol, bCol);
        const D3DCOLOR cOut = makeCol(0, rCol, gCol, bCol);
        for (int i = 0; i <= kSegs; ++i)
        {
            strip[i * 2 + 0] = { cx + s_cosT[i] * r,    cy + s_sinT[i] * r,    baseZ + 0.006f, cIn };
            strip[i * 2 + 1] = { cx + s_cosT[i] * rOut, cy + s_sinT[i] * rOut, baseZ + 0.006f, cOut };
        }
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, kSegs * 2, strip, sizeof(CheckpointVertex));
    }

    {
        const float lipH = std::clamp(height * 0.075f, 0.12f, 0.28f);
        const D3DCOLOR cBot = makeCol(static_cast<int>(175.0f * alphaScale * pulse), hiR, hiG, hiB);
        const D3DCOLOR cTop = makeCol(0, rCol, gCol, bCol);
        for (int i = 0; i <= kSegs; ++i)
        {
            const float px = cx + s_cosT[i] * r;
            const float py = cy + s_sinT[i] * r;
            strip[i * 2 + 0] = { px, py, baseZ,        cBot };
            strip[i * 2 + 1] = { px, py, baseZ + lipH, cTop };
        }
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, kSegs * 2, strip, sizeof(CheckpointVertex));
    }

    if (scanAlpha > 0.02f)
    {
        const float scanZ = baseZ + height * (0.04f + 0.72f * scanEase);
        const float bandHalf = std::clamp(height * 0.045f, 0.07f, 0.18f);
        const D3DCOLOR cEdge = makeCol(0, rCol, gCol, bCol);
        const D3DCOLOR cMid  = makeCol(static_cast<int>(95.0f * alphaScale * scanAlpha), hiR, hiG, hiB);

        for (int i = 0; i <= kSegs; ++i)
        {
            const float px = cx + s_cosT[i] * (r + 0.01f);
            const float py = cy + s_sinT[i] * (r + 0.01f);
            strip[i * 2 + 0] = { px, py, scanZ - bandHalf, cEdge };
            strip[i * 2 + 1] = { px, py, scanZ,            cMid };
        }
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, kSegs * 2, strip, sizeof(CheckpointVertex));

        for (int i = 0; i <= kSegs; ++i)
        {
            const float px = cx + s_cosT[i] * (r + 0.01f);
            const float py = cy + s_sinT[i] * (r + 0.01f);
            strip[i * 2 + 0] = { px, py, scanZ,            cMid };
            strip[i * 2 + 1] = { px, py, scanZ + bandHalf, cEdge };
        }
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, kSegs * 2, strip, sizeof(CheckpointVertex));
    }

    // ---- PASS 3: Crisp Shaded 3D Race Direction Arrow ----
    if (g_bShowRaceArrow && hasDirection)
    {
        const float dLen = sqrtf(dirX * dirX + dirY * dirY);
        if (dLen > 0.001f)
        {
            pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            pDev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
            pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);

            const float fx = dirX / dLen;
            const float fy = dirY / dLen;
            const float sx = -fy;
            const float sy =  fx;

            const float sc = std::clamp(r * 0.62f, 0.55f, 1.35f);
            const float slide = 0.14f * sc * sinf(t * 3.8f);
            const float ax = cx + fx * slide;
            const float ay = cy + fy * slide;
            const float az = baseZ + std::clamp(height * 0.44f, 1.10f, 1.85f);
            const float hz = sc * 0.09f;

            const D3DCOLOR cTopTip  = D3DCOLOR_ARGB(250, 255, 255, 255);
            const D3DCOLOR cTopTail = D3DCOLOR_ARGB(245, 224, 212, 255);
            const D3DCOLOR cSide    = D3DCOLOR_ARGB(250, 88, 42, 196);
            const D3DCOLOR cBot     = D3DCOLOR_ARGB(245, 36, 18, 88);
            const D3DCOLOR cOutline = D3DCOLOR_ARGB(235, 18, 12, 42);

            static constexpr float kPts[7][2] = {
                {  0.95f,  0.00f },
                {  0.02f, -0.68f },
                {  0.12f, -0.22f },
                { -0.82f, -0.18f },
                { -0.82f,  0.18f },
                {  0.12f,  0.22f },
                {  0.02f,  0.68f },
            };

            float wx[7], wy[7], ox[7], oy[7];
            for (int i = 0; i < 7; ++i)
            {
                wx[i] = ax + fx * (kPts[i][0] * sc) + sx * (kPts[i][1] * sc);
                wy[i] = ay + fy * (kPts[i][0] * sc) + sy * (kPts[i][1] * sc);
                ox[i] = ax + fx * (kPts[i][0] * sc * 1.09f) + sx * (kPts[i][1] * sc * 1.09f);
                oy[i] = ay + fy * (kPts[i][0] * sc * 1.09f) + sy * (kPts[i][1] * sc * 1.09f);
            }

            auto zOff = [&](int idx, float baseHz) -> float {
                return az + baseHz + kPts[idx][0] * sc * 0.16f;
            };

            CheckpointVertex rimTris[9] = {
                { ox[0], oy[0], zOff(0, -hz * 0.15f), cOutline }, { ox[1], oy[1], zOff(1, -hz * 0.15f), cOutline }, { ox[6], oy[6], zOff(6, -hz * 0.15f), cOutline },
                { ox[2], oy[2], zOff(2, -hz * 0.15f), cOutline }, { ox[3], oy[3], zOff(3, -hz * 0.15f), cOutline }, { ox[4], oy[4], zOff(4, -hz * 0.15f), cOutline },
                { ox[2], oy[2], zOff(2, -hz * 0.15f), cOutline }, { ox[4], oy[4], zOff(4, -hz * 0.15f), cOutline }, { ox[5], oy[5], zOff(5, -hz * 0.15f), cOutline },
            };
            pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 3, rimTris, sizeof(CheckpointVertex));

            CheckpointVertex topTris[9] = {
                { wx[0], wy[0], zOff(0, hz), cTopTip  }, { wx[1], wy[1], zOff(1, hz), cTopTail }, { wx[6], wy[6], zOff(6, hz), cTopTail },
                { wx[2], wy[2], zOff(2, hz), cTopTail }, { wx[3], wy[3], zOff(3, hz), cSide    }, { wx[4], wy[4], zOff(4, hz), cSide    },
                { wx[2], wy[2], zOff(2, hz), cTopTail }, { wx[4], wy[4], zOff(4, hz), cSide    }, { wx[5], wy[5], zOff(5, hz), cTopTail },
            };
            pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 3, topTris, sizeof(CheckpointVertex));

            CheckpointVertex botTris[9] = {
                { wx[0], wy[0], zOff(0, -hz), cBot }, { wx[6], wy[6], zOff(6, -hz), cBot }, { wx[1], wy[1], zOff(1, -hz), cBot },
                { wx[2], wy[2], zOff(2, -hz), cBot }, { wx[4], wy[4], zOff(4, -hz), cBot }, { wx[3], wy[3], zOff(3, -hz), cBot },
                { wx[2], wy[2], zOff(2, -hz), cBot }, { wx[5], wy[5], zOff(5, -hz), cBot }, { wx[4], wy[4], zOff(4, -hz), cBot },
            };
            pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 3, botTris, sizeof(CheckpointVertex));

            CheckpointVertex sideTris[7 * 6];
            for (int i = 0; i < 7; ++i)
            {
                const int j = (i + 1) % 7;
                const CheckpointVertex aT = { wx[i], wy[i], zOff(i,  hz), cSide };
                const CheckpointVertex aB = { wx[i], wy[i], zOff(i, -hz), cBot  };
                const CheckpointVertex bT = { wx[j], wy[j], zOff(j,  hz), cSide };
                const CheckpointVertex bB = { wx[j], wy[j], zOff(j, -hz), cBot  };
                sideTris[i * 6 + 0] = aT; sideTris[i * 6 + 1] = aB; sideTris[i * 6 + 2] = bB;
                sideTris[i * 6 + 3] = aT; sideTris[i * 6 + 4] = bB; sideTris[i * 6 + 5] = bT;
            }
            pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 14, sideTris, sizeof(CheckpointVertex));
        }
    }

    pSB->Apply();
    pSB->Release();
    InvalidateRwD3D9Cache();
    return true;
}

static void __fastcall Hook_C3dMarker_Render(uint8_t* pThis, void* /*edx*/)
{
    if (g_bEnabled && pThis)
    {
        __try
        {
            const uint16_t type = *reinterpret_cast<const uint16_t*>(pThis + 0x50);
            const uint8_t isUsed = pThis[0x52];
            if (isUsed && (type == 1 || type == 2))
            {
                const float cx = *reinterpret_cast<const float*>(pThis + 0x30);
                const float cy = *reinterpret_cast<const float*>(pThis + 0x34);
                const float cz = *reinterpret_cast<const float*>(pThis + 0x38);
                float sz = *reinterpret_cast<const float*>(pThis + 0x6C);
                if (sz <= 0.05f)
                    sz = *reinterpret_cast<const float*>(pThis + 0x68);
                const uint8_t cr = pThis[0x58];
                const uint8_t cg = pThis[0x59];
                const uint8_t cb = pThis[0x5A];
                const uint8_t ca = pThis[0x5B];

                if (RenderEnhancedCheckpoint(cx, cy, cz, sz, cr, cg, cb, ca))
                    return;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    typedef void(__thiscall* RenderFn)(void*);
    reinterpret_cast<RenderFn>(g_origC3dMarkerRender)(pThis);
}

static void __fastcall Hook_CCheckpoint_Render(uint8_t* pThis, void* /*edx*/)
{
    if (g_bEnabled && pThis)
    {
        __try
        {
            const uint16_t type  = *reinterpret_cast<const uint16_t*>(pThis + 0x00);
            const uint8_t isUsed = pThis[0x02];
            if (isUsed && type <= 2)
            {
                const uint8_t cr = pThis[0x08];
                const uint8_t cg = pThis[0x09];
                const uint8_t cb = pThis[0x0A];
                const uint8_t ca = pThis[0x0B];
                const float cx   = *reinterpret_cast<const float*>(pThis + 0x10);
                const float cy   = *reinterpret_cast<const float*>(pThis + 0x14);
                const float cz   = *reinterpret_cast<const float*>(pThis + 0x18);
                const float dx   = *reinterpret_cast<const float*>(pThis + 0x1C);
                const float dy   = *reinterpret_cast<const float*>(pThis + 0x20);
                const float dz   = *reinterpret_cast<const float*>(pThis + 0x24);
                const float sz   = *reinterpret_cast<const float*>(pThis + 0x2C);

                if (RenderEnhancedCheckpoint(cx, cy, cz, sz, cr, cg, cb, ca, type == 0, dx, dy, dz))
                    return;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    typedef void(__thiscall* RenderFn)(void*);
    reinterpret_cast<RenderFn>(g_origCCheckpointRender)(pThis);
}

static DWORD WINAPI InitThread(LPVOID /*param*/)
{
    Sleep(150);
    if (g_bShuttingDown || !g_bEnabled)
        return 0;

    InstallJumpHook(reinterpret_cast<void*>(0x007223D0), &Hook_C3dMarker_Render, &g_origC3dMarkerRender, 6);
    InstallJumpHook(reinterpret_cast<void*>(0x00725C00), &Hook_CCheckpoint_Render, &g_origCCheckpointRender, 6);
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
