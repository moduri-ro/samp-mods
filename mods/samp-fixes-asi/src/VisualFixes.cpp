#include "SampFixesCommon.h"

static void* g_origCHudDrawHelpText = nullptr;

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

    // Only suppress singleplayer tutorial help boxes in SA-MP multiplayer
    // (Singleplayer missions, shops and controls rely on native help boxes).
    static const bool s_isSamp = (GetModuleHandleA("samp.dll") != nullptr);
    if (g_bFixHelpBoxWidth && s_isSamp)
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

void DetectProperShadersBulletHolesConfig(HMODULE hPS)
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
            frontWorld.x + fx * 0.018f,
            frontWorld.y + fy * 0.018f,
            frontWorld.z + fz * 0.018f
        };
        const uint8_t frontAlpha = static_cast<uint8_t>(255.0f * frontVis + 0.5f);
        const float   frontRad   = (spec->fSize * 1.35f) * (0.65f + 0.35f * frontVis);
        fnRegisterCorona(
            baseId + 1u, nullptr, 255, 250, 232, frontAlpha,
            frontCoronaPos, frontRad, 110.0f,
            0, 0, true, false,
            0, 0.0f, false, 0.0f, 0, 120.0f, false, false);

        // Soft front headlight bloom halo when viewed from ahead (flareType=0 so no lens-flare dots across screen)
        const float glareVis = std::clamp((frontDot - 0.10f) / 0.55f, 0.0f, 1.0f);
        if (glareVis > 0.02f)
        {
            const uint8_t glareAlpha = static_cast<uint8_t>(185.0f * glareVis + 0.5f);
            const float   glareRad   = 0.22f * (0.50f + 0.50f * glareVis);
            fnRegisterCorona(
                baseId + 3u, nullptr, 255, 248, 224, glareAlpha,
                frontCoronaPos, glareRad, 110.0f,
                0, 0, true, false,
                0, 0.0f, false, 0.0f, 0, 120.0f, false, false);
        }

        const uint8_t rearBaseAlpha = braking ? 255 : 205;
        const uint8_t rearAlpha = static_cast<uint8_t>(static_cast<float>(rearBaseAlpha) * rearVis + 0.5f);
        fnRegisterCorona(
            baseId + 2u, nullptr, 255, 22, 18, rearAlpha,
            rearWorld, braking ? (spec->rSize * 1.45f) : spec->rSize, 85.0f,
            0, 0, true, false,
            0, 0.0f, false, 0.0f, 0, 120.0f, false, false);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        static bool s_logged = false;
        if (!s_logged) { s_logged = true; Log("[SampFixes] BikeLights corona exception 0x%08X\n", GetExceptionCode()); }
    }

    // 2. Native directional headlight (CPointLights::AddLight type 1 = LIGHT_DIRECTIONAL, same as GTA SA cars/bikes)
    //    Origin placed right in front of the headlamp so Proper Shaders volumetric beams start at the lens.
    if (emitPointLights)
    {
        __try
        {
            const BikeVec3 headLightOrigin = {
                frontWorld.x + fx * 0.24f - ux * 0.02f,
                frontWorld.y + fy * 0.24f - uy * 0.02f,
                frontWorld.z + fz * 0.24f - uz * 0.02f
            };
            const BikeVec3 headDir = { fx, fy, fz - 0.15f };
            if (psDeferred)
            {
                // Proper Shaders deferred + volumetric headlight matching car/Kart intensity
                fnAddLight(1, headLightOrigin, headDir, 13.0f, 0.84f, 0.81f, 0.70f, 0, false, nullptr);
            }
            else
            {
                // Vanilla GTA SA dynamic directional light
                fnAddLight(1, headLightOrigin, headDir, 11.0f, 0.76f, 0.73f, 0.62f, 0, false, nullptr);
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


// ----------------------------------------------------------------------------
// Extended Static Map & Tree Draw Distance (Tree-Focused FPS-Optimized)
//
// Raises GTA SA's hardcoded 300.0m non-LOD cap across CRenderer (SetupEntityVisibility,
// ScanWorld, RequestObjectsInFrustum/Direction), aggressively boosts trees/palms
// (which have no LOD meshes) and LOD buildings while keeping non-LOD buildings modest
// and skipping <80m micro-clutter (saving substantial CPU draw calls), and gently
// extends exterior FarClip/FogStart while preserving Proper Shaders atmospheric fog.
// Smooth 0..100% scale (live-switchable via /mods -> Draw distance or /dd).
// ----------------------------------------------------------------------------
static constexpr int kMaxTrackedDrawModels = 32768;
static float   g_origModelDrawDist[kMaxTrackedDrawModels] = {};
static uint8_t g_origModelDrawKind[kMaxTrackedDrawModels] = {}; // 0=untracked, 1=tree/palm, 2=non-lod map >=80m, 3=lod map
static int     g_drawDistAppliedPct   = -1;
static bool    g_drawDistWorldReady   = false;
static bool    g_drawDistPatched      = false;

static float   g_fDrawDistNonLodCap      = 300.0f;
static float   g_fDrawDistExtraFarClip   = 0.0f;
static float   g_fDrawDistExtraFogStart  = 0.0f;
static void*   g_origCTimeCycleUpdate    = nullptr;

struct DrawDistanceCurve
{
    float nonLodCap;
    float treeMult;
    float treeMinDist;
    float mapObjMult;
    float mapObjCap;
    float lodMult;
    float extraFarClip;
    float extraFogStart;
};

static DrawDistanceCurve EvalDrawDistanceCurve(int percent)
{
    // Non-uniform anchor stops at 0%, 10%, 35%, 65%, 100%:
    // 10% (Default) boosts trees/palms up to ~325m & LODs 1.35x while leaving non-LOD buildings
    // at 1.00x and keeping ScanWorld almost identical to stock 300m -> virtually 0 FPS loss.
    static constexpr int kStopPct[5] = { 0, 10, 35, 65, 100 };
    static constexpr DrawDistanceCurve kStops[5] = {
        // 0%: Off (Stock GTA SA)
        { 300.0f, 1.00f,   0.0f, 1.00f, 300.0f, 1.00f,    0.0f,   0.0f },
        // 10%: Low / Safe default (fuller trees/palms + LODs, ~0 FPS loss)
        { 325.0f, 2.00f, 280.0f, 1.00f, 300.0f, 1.35f,  200.0f,  80.0f },
        // 35%: Balanced (rich distant trees & skyline, light non-LOD building bump)
        { 450.0f, 2.40f, 340.0f, 1.15f, 360.0f, 1.85f,  700.0f, 240.0f },
        // 65%: High (dense forests across rivers/highways, strong city skyline)
        { 580.0f, 2.90f, 440.0f, 1.30f, 420.0f, 2.50f, 1350.0f, 440.0f },
        // 100%: Ultra (max tree/palm & skyline reach without exposing outer flat ocean edge)
        { 750.0f, 3.40f, 560.0f, 1.50f, 490.0f, 3.30f, 2000.0f, 650.0f },
    };

    percent = std::clamp(percent, 0, 100);
    if (percent == 0)   return kStops[0];
    if (percent == 100) return kStops[4];

    int idx = 0;
    while (idx < 3 && percent > kStopPct[idx + 1])
        ++idx;
    const float t = static_cast<float>(percent - kStopPct[idx]) /
                    static_cast<float>(kStopPct[idx + 1] - kStopPct[idx]);
    const DrawDistanceCurve& a = kStops[idx];
    const DrawDistanceCurve& b = kStops[idx + 1];
    auto lerp = [t](float u, float v) { return u + (v - u) * t; };

    return {
        lerp(a.nonLodCap,     b.nonLodCap),
        lerp(a.treeMult,      b.treeMult),
        lerp(a.treeMinDist,   b.treeMinDist),
        lerp(a.mapObjMult,    b.mapObjMult),
        lerp(a.mapObjCap,     b.mapObjCap),
        lerp(a.lodMult,       b.lodMult),
        lerp(a.extraFarClip,  b.extraFarClip),
        lerp(a.extraFogStart, b.extraFogStart),
    };
}

const char* GetDrawDistanceLabel(int percent)
{
    percent = std::clamp(percent, 0, 100);
    if (percent <= 0)  return "Off (Stock)";
    if (percent <= 20) return "Low";
    if (percent <= 50) return "Balanced";
    if (percent <= 80) return "High";
    return "Ultra";
}

static void PatchDrawDistanceRendererCapsOnce()
{
    if (g_drawDistPatched)
        return;

    static constexpr uintptr_t kRenderer300Sites[] = {
        // CRenderer::SetupEntityVisibility (non-LOD 300m cap & fade range)
        0x005545E6u, 0x00554600u, 0x0055462Au,
        // CRenderer::ScanWorld (2D frustum sector scan radius for non-LOD entities)
        0x00555172u, 0x00555198u, 0x005551BBu,
        0x0055522Eu, 0x00555238u, 0x00555242u,
        0x005552F4u, 0x005552FEu, 0x00555308u,
        0x00555362u, 0x0055537Au, 0x00555388u,
        // CRenderer::RequestObjectsInFrustum / RequestObjectsInDirection (streaming radius)
        0x00555A95u, 0x00555AA3u, 0x00555AB1u,
        0x00555AFBu, 0x00555B05u,
        0x00555B1Cu, 0x00555B2Au, 0x00555B38u,
        0x00555B82u, 0x00555B8Cu, 0x00555B9Au,
    };

    const uintptr_t newFloatPtr = reinterpret_cast<uintptr_t>(&g_fDrawDistNonLodCap);
    int patched = 0;

    for (uintptr_t site : kRenderer300Sites)
    {
        uintptr_t* operand = reinterpret_cast<uintptr_t*>(site + 2u);
        if (*operand != 0x00858FD8u)
            continue;

        DWORD oldProt = 0;
        if (VirtualProtect(operand, sizeof(uintptr_t), PAGE_EXECUTE_READWRITE, &oldProt))
        {
            *operand = newFloatPtr;
            VirtualProtect(operand, sizeof(uintptr_t), oldProt, &oldProt);
            ++patched;
        }
    }

    g_drawDistPatched = (patched > 0);
    Log("[SampFixes] DrawDistance: repointed %d/%d CRenderer 300m cap sites.\n",
        patched, static_cast<int>(sizeof(kRenderer300Sites) / sizeof(kRenderer300Sites[0])));
}

static void ApplyModelDrawDistancesInternal(int percent)
{
    percent = std::clamp(percent, 0, 100);
    const DrawDistanceCurve c = EvalDrawDistanceCurve(percent);

    g_fDrawDistNonLodCap     = c.nonLodCap;
    g_fDrawDistExtraFarClip  = c.extraFarClip;
    g_fDrawDistExtraFogStart = c.extraFogStart;

    __try
    {
        uint8_t** modelPtrs = *reinterpret_cast<uint8_t***>(0x0040CD67);
        int modelCount = *reinterpret_cast<const int*>(0x0040CD58);
        if (!IsValidGamePtr(modelPtrs) || modelCount <= 0)
            return;
        if (modelCount > kMaxTrackedDrawModels)
            modelCount = kMaxTrackedDrawModels;

        int updatedTrees = 0;
        int updatedMap   = 0;
        int updatedLod   = 0;

        for (int i = 0; i < modelCount; ++i)
        {
            uint8_t* mi = modelPtrs[i];
            if (!IsValidGamePtr(mi))
                continue;

            uint8_t kind = g_origModelDrawKind[i];
            if (kind == 0)
            {
                void** vtbl = *reinterpret_cast<void***>(mi);
                if (!IsValidGamePtr(vtbl) || !IsValidGamePtr(vtbl[4]))
                    continue;

                using GetModelTypeFn = int8_t(__thiscall*)(void*);
                const int8_t mtype = reinterpret_cast<GetModelTypeFn>(vtbl[4])(mi);
                // Only static map models (ATOMIC=1, TIME=3, LOD=8); never vehicles/peds/weapons/clumps
                if (mtype != 1 && mtype != 3 && mtype != 8)
                    continue;

                const float origDist = *reinterpret_cast<const float*>(mi + 0x18);
                if (!(origDist > 5.0f && origDist < 10000.0f))
                    continue;

                const uint16_t flags = *reinterpret_cast<const uint16_t*>(mi + 0x12);
                const bool isLod = ((flags & 0x0020u) != 0) || (mtype == 8) || (origDist > 300.0f);
                const uint8_t specialType = static_cast<uint8_t>((flags >> 11) & 0x0Fu); // 1=TREE, 2=PALM

                if (isLod)
                    kind = 3;
                else if (specialType == 1 || specialType == 2)
                    kind = 1;
                else if (origDist >= 80.0f)
                    kind = 2; // Skip <80m small props/fences/poles so distant draw calls stay low
                else
                    continue;

                g_origModelDrawDist[i] = origDist;
                g_origModelDrawKind[i] = kind;
            }

            const float orig = g_origModelDrawDist[i];
            float target = orig;

            if (percent > 0)
            {
                if (kind == 1) // Trees & palms (no LOD meshes -> push aggressively)
                {
                    target = (std::max)(orig * c.treeMult, c.treeMinDist);
                    if (target > c.nonLodCap) target = c.nonLodCap;
                    ++updatedTrees;
                }
                else if (kind == 2) // Non-LOD buildings (already have LOD meshes -> keep modest)
                {
                    target = orig * c.mapObjMult;
                    if (target > c.mapObjCap) target = c.mapObjCap;
                    if (target > c.nonLodCap) target = c.nonLodCap;
                    ++updatedMap;
                }
                else if (kind == 3) // LOD buildings & distant mountains (Mount Chiliad, bridges, skyline)
                {
                    target = orig * c.lodMult;
                    if (target > 6000.0f) target = 6000.0f;
                    ++updatedLod;
                }
            }

            *reinterpret_cast<float*>(mi + 0x18) = target;
        }

        g_drawDistAppliedPct = percent;
        Log("[SampFixes] DrawDistance -> %d%% (%s): cap=%.0fm, mapCap=%.0fm, trees=%d, map=%d, lod=%d\n",
            percent, GetDrawDistanceLabel(percent), c.nonLodCap, c.mapObjCap, updatedTrees, updatedMap, updatedLod);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void ApplyDrawDistancePercent(int percent, bool saveToIni)
{
    percent = std::clamp(percent, 0, 100);
    g_nDrawDistance = percent;

    if (saveToIni && g_iniPath[0] != '\0')
    {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d", percent);
        WritePrivateProfileStringA("VisualFix", "DrawDistance", buf, g_iniPath);
    }

    if (g_drawDistWorldReady)
    {
        ApplyModelDrawDistancesInternal(percent);
    }
}

typedef void(__cdecl* CTimeCycleUpdateFn)();
static void __cdecl Hook_CTimeCycle_Update()
{
    if (g_origCTimeCycleUpdate)
        reinterpret_cast<CTimeCycleUpdateFn>(g_origCTimeCycleUpdate)();

    if (!g_drawDistWorldReady)
    {
        const bool gameLoaded = (*reinterpret_cast<const uint8_t*>(0x00BA6831) == 0);
        if (gameLoaded)
        {
            using FindPlayerPedFn = void* (__cdecl*)(int);
            if (reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0) != nullptr)
            {
                g_drawDistWorldReady = true;
                ApplyModelDrawDistancesInternal(g_nDrawDistance);
            }
        }
    }
    else if (g_drawDistAppliedPct != g_nDrawDistance)
    {
        ApplyModelDrawDistancesInternal(g_nDrawDistance);
    }

    // Gently extend exterior FarClip & FogStart while keeping Proper Shaders' atmospheric haze
    if (g_nDrawDistance > 0 && *reinterpret_cast<const int*>(0x00B72914) == 0)
    {
        float& farClip  = *reinterpret_cast<float*>(0x00B7C4F0); // CTimeCycle::m_CurrentColours.m_fFarClip
        float& fogStart = *reinterpret_cast<float*>(0x00B7C4F4); // CTimeCycle::m_CurrentColours.m_fFogStart
        if (farClip > 100.0f && farClip < 3200.0f)
        {
            farClip = (std::min)(farClip + g_fDrawDistExtraFarClip, 3200.0f);
            if (fogStart < farClip * 0.58f)
                fogStart = (std::min)(fogStart + g_fDrawDistExtraFogStart, farClip * 0.58f);
        }
    }
}

void InstallVisualFixes()
{
    // Extended Static Map & Tree Draw Distance (live-switchable via /mods -> Draw distance or /dd)
    PatchDrawDistanceRendererCapsOnce();
    if (PatchRel32Call(reinterpret_cast<void*>(0x0053C0DA), &Hook_CTimeCycle_Update, &g_origCTimeCycleUpdate))
        Log("[SampFixes] Patched CTimeCycle::Update call at 0x0053C0DA -> DrawDistance=%d%% (%s).\n",
            g_nDrawDistance, GetDrawDistanceLabel(g_nDrawDistance));
    else
        Log("[SampFixes] WARN: Could not patch CTimeCycle::Update at 0x0053C0DA.\n");

    // CHud help box & vertical mouse sensitivity fix
    if (InstallJumpHook(reinterpret_cast<void*>(0x0058B6E0), &Hook_CHud_DrawHelpText, &g_origCHudDrawHelpText, 5))
        Log("[SampFixes] Hooked CHud::DrawHelpText at 0x0058B6E0 (tramp=%p).\n", g_origCHudDrawHelpText);

    // Default vehicle radio to Radio Off (13) on enter while allowing manual retuning
    if (g_bDefaultRadioOff)
    {
        if (PatchRel32Call(reinterpret_cast<void*>(0x004EB64D), &Hook_VehicleStartRadio, &g_origVehicleStartRadio))
            Log("[SampFixes] Patched vehicle StartRadio call at 0x004EB64D -> DefaultRadioOff (orig=%p).\n", g_origVehicleStartRadio);
        else
            Log("[SampFixes] WARN: Could not patch vehicle StartRadio at 0x004EB64D.\n");
    }

    // Extended native bullet trace lifetime (CBulletTraces::AddTrace 0x00723750)
    if (g_nBulletTraceLifetimeMs > 0)
    {
        if (InstallJumpHook(reinterpret_cast<void*>(0x00723750), &Hook_CBulletTraces_AddTrace, &g_origAddBulletTrace, 5))
            Log("[SampFixes] Hooked CBulletTraces::AddTrace at 0x00723750 -> %d ms (tramp=%p).\n", g_nBulletTraceLifetimeMs, g_origAddBulletTrace);
        else
            Log("[SampFixes] WARN: Could not hook CBulletTraces::AddTrace at 0x00723750.\n");
    }

    // Standalone fallback bullet holes (auto-yields to Proper Shaders decals when active)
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

    // Auto-enabled bicycle lights (BMX / Bike / Mountain Bike) inside CRenderer::PreRender (0x00553910)
    if (g_bBicycleLights)
    {
        if (InstallJumpHook(reinterpret_cast<void*>(0x00553910), &Hook_PreRender_BikeLights, &g_origPreRenderBikeLights, 5))
            Log("[SampFixes] Hooked CRenderer::PreRender at 0x00553910 -> BicycleLights (tramp=%p).\n", g_origPreRenderBikeLights);
        else
            Log("[SampFixes] WARN: Could not hook CRenderer::PreRender at 0x00553910.\n");
    }
}
