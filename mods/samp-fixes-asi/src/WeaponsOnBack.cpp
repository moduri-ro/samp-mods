#include "SampFixesCommon.h"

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


void InstallWeaponsOnBack()
{
    if (!g_bWeaponsOnBack)
        return;
    if (InstallJumpHook(reinterpret_cast<void*>(0x005E7680), &Hook_CPed_Render, &g_origCPedRender, 7))
        Log("[SampFixes] Hooked CPed::Render at 0x005E7680 -> WeaponsOnBack (tramp=%p).\n", g_origCPedRender);
}
