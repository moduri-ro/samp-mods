// ==============================================================================
//  PlayerShadows.asi — High Quality Player Dynamic Shadows for SA-MP
//  Developed for moduri.ro
// ==============================================================================

#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

// -----------------------------------------------------------------------------
// Global Configuration
// -----------------------------------------------------------------------------
static struct {
    int   bEnabled;
    int   nResolution;
    int   nBlurResolution;
    int   nBlurPasses;
    int   bWeaponShadow;
    int   bAllPeds;
    int   bAlwaysOn;
    float fMaxDistance;
} g_cfg = { 1, 512, 256, 2, 1, 1, 1, 40.0f };

static void* g_pCurrentShadowOwner = nullptr;

static char g_logPath[MAX_PATH] = { 0 };

static void InitLogPath(HMODULE hMod)
{
    GetModuleFileNameA(hMod, g_logPath, sizeof(g_logPath));
    char* p = strrchr(g_logPath, '\\');
    if (p) {
        strcpy(p + 1, "PlayerShadows.log");
    } else {
        strcpy(g_logPath, "PlayerShadows.log");
    }
}

static void Log(const char* fmt, ...)
{
    char buf[512];
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);

    OutputDebugStringA(buf);

    SYSTEMTIME st;
    GetLocalTime(&st);

    // Write to module directory
    if (g_logPath[0]) {
        FILE* f = fopen(g_logPath, "a");
        if (f) {
            fprintf(f, "[%02d:%02d:%02d.%03d] %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
            fclose(f);
        }
    }
}

static void LoadConfig(HMODULE hMod)
{
    char iniPath[MAX_PATH] = { 0 };
    GetModuleFileNameA(hMod, iniPath, sizeof(iniPath));
    char* p = strrchr(iniPath, '\\');
    if (p) {
        strcpy(p + 1, "PlayerShadows.ini");
    } else {
        strcpy(iniPath, "PlayerShadows.ini");
    }

    if (GetFileAttributesA(iniPath) == INVALID_FILE_ATTRIBUTES) {
        strcpy(iniPath, "PlayerShadows.ini");
    }

    g_cfg.bEnabled = GetPrivateProfileIntA("Settings", "Enabled", 1, iniPath);
    g_cfg.nResolution = GetPrivateProfileIntA("Settings", "Resolution", 512, iniPath);
    g_cfg.nBlurResolution = GetPrivateProfileIntA("Settings", "BlurResolution", 256, iniPath);
    g_cfg.nBlurPasses = GetPrivateProfileIntA("Settings", "BlurPasses", 2, iniPath);
    g_cfg.bWeaponShadow = GetPrivateProfileIntA("Settings", "WeaponShadow", 1, iniPath);
    g_cfg.bAllPeds = GetPrivateProfileIntA("Settings", "AllPedsShadows", 1, iniPath);
    g_cfg.bAlwaysOn = GetPrivateProfileIntA("Settings", "AlwaysEnableOnAnyQuality", 1, iniPath);

    Log("[CONFIG] Resolution=%d, BlurRes=%d, BlurPasses=%d, WeaponShadow=%d, AllPeds=%d, AlwaysOn=%d",
        g_cfg.nResolution, g_cfg.nBlurResolution, g_cfg.nBlurPasses, g_cfg.bWeaponShadow, g_cfg.bAllPeds, g_cfg.bAlwaysOn);
}

// -----------------------------------------------------------------------------
// Safe Memory Patching Helpers
// -----------------------------------------------------------------------------
static bool PatchByte(uintptr_t addr, uint8_t val)
{
    DWORD oldProtect;
    if (!VirtualProtect((void*)addr, 1, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    *(uint8_t*)addr = val;
    VirtualProtect((void*)addr, 1, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, 1);
    return true;
}

static bool PatchNops(uintptr_t addr, size_t count)
{
    DWORD oldProtect;
    if (!VirtualProtect((void*)addr, count, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    memset((void*)addr, 0x90, count);
    VirtualProtect((void*)addr, count, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, count);
    return true;
}

static bool MakeCall(uintptr_t addr, void* target)
{
    DWORD oldProtect;
    if (!VirtualProtect((void*)addr, 5, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    uint8_t* p = (uint8_t*)addr;
    p[0] = 0xE8; // CALL rel32
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)target - (addr + 5));
    VirtualProtect((void*)addr, 5, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, 5);
    return true;
}

static bool MakeJmp(uintptr_t addr, void* target, size_t nopCount = 0)
{
    size_t totalLen = 5 + nopCount;
    DWORD oldProtect;
    if (!VirtualProtect((void*)addr, totalLen, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    uint8_t* p = (uint8_t*)addr;
    p[0] = 0xE9; // JMP rel32
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)target - (addr + 5));
    for (size_t i = 0; i < nopCount; ++i) {
        p[5 + i] = 0x90; // NOP
    }
    VirtualProtect((void*)addr, totalLen, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, totalLen);
    return true;
}

// -----------------------------------------------------------------------------
// Hook 1: CPed::PreRender (0x005E6664)
// Directly requests real-time shadow for any rendered ped when clump exists.
// -----------------------------------------------------------------------------
__declspec(naked) void Trampoline_PedPreRender()
{
    __asm {
        push esi
        mov esi, ecx                 // esi = CPed*
        mov eax, 0x00532B20          // CEntity::PreRender
        call eax

        // Verify ped clump and its RwFrame are valid before requesting shadow
        mov eax, dword ptr [esi + 0x18]
        test eax, eax
        je done
        cmp dword ptr [eax + 4], 0
        je done

        // Call CRealTimeShadowManager::ReturnForThisEntity(ped)
        push esi                     // arg: CPed*
        mov ecx, 0x00C40350          // ecx = &g_realTimeShadowMan
        mov edx, 0x00706BA0          // CRealTimeShadowManager::ReturnForThisEntity
        call edx

    done:
        pop esi
        ret
    }
}

// -----------------------------------------------------------------------------
// Hook 2: CRealTimeShadowManager::RegisterEntity (0x00706987)
// Dedicated Slot 0 allocation strictly for local player (0x00B7CD98);
// slots 1..15 for all other peds and remote SA-MP players.
// -----------------------------------------------------------------------------
__declspec(naked) void Hook_RegisterEntity_PedCheck()
{
    __asm {
        // ebp = pEntity (CPed*)
        // Strictly check if this ped is the local player (CWorld::Players[0].m_pPed):
        // (In SA-MP, remote players also have m_nPedType == 0, so never check +0x598!)
        cmp ebp, dword ptr ds:[0x00B7CD98]
        je is_player

        // Other ped / remote player: dl = 0 -> allocate from slots 1..15
        xor dl, dl
        mov eax, 0x00706996
        jmp eax

    is_player:
        mov dl, 1
        // Jump directly to slot 0 assignment at 0x007069EA
        mov eax, 0x007069EA
        jmp eax
    }
}

// -----------------------------------------------------------------------------
// Hook 3: CRealTimeShadow::Update Safe Wrapper (0x00706B29)
// Prevents crash when entity or clump is null, and records current owner for weapon shadow.
// -----------------------------------------------------------------------------
__declspec(naked) void Trampoline_ShadowUpdate()
{
    __asm {
        // ecx = this (CRealTimeShadow*)
        mov eax, dword ptr [ecx]       // eax = m_pOwner (CEntity*)
        mov g_pCurrentShadowOwner, eax
        test eax, eax
        je skip
        mov eax, dword ptr [eax + 0x18] // eax = m_pOwner->m_pRwClump
        test eax, eax
        je skip
        cmp dword ptr [eax + 4], 0      // clump->object.parent (RwFrame*) != NULL
        je skip

        mov eax, 0x00706600            // CRealTimeShadow::Update
        jmp eax

    skip:
        ret
    }
}

// -----------------------------------------------------------------------------
// Hook 3B: CShadowCamera::UpdateClump Atomic & Weapon Renderer (0x00705C4A)
// Masks geometry flags on all atomics (fixing multi-atomic skins) and renders
// the ped's held weapon clump (m_pWeaponObject at +0x4F4) into the HD shadow map!
// -----------------------------------------------------------------------------
static void* __cdecl ShadowAtomicRenderCB(void* pAtomic, void* pData)
{
    if (!pAtomic) return nullptr;
    void* pFrame = *(void**)((uintptr_t)pAtomic + 4);
    if (pFrame) {
        ((void*(__cdecl*)(void*))0x007F0990)(pFrame); // _rwFrameSyncDirty
    }
    void* pGeom = *(void**)((uintptr_t)pAtomic + 0x18);
    uint32_t origFlags = 0;
    if (pGeom) {
        origFlags = *(uint32_t*)((uintptr_t)pGeom + 8);
        *(uint32_t*)((uintptr_t)pGeom + 8) = origFlags & 0xFFFFFF13u;
    }
    void* ret = ((void*(__cdecl*)(void*, void*))0x00705620)(pAtomic, pData);
    if (pGeom) {
        *(uint32_t*)((uintptr_t)pGeom + 8) = origFlags;
    }
    return ret;
}

static void* __cdecl Hook_UpdateClump_ForAllAtomics(void* pClump, void* /*callback*/, void* pData)
{
    // 1. Render all atomics of the ped/entity clump with pure black silhouette flags
    void* res = ((void*(__cdecl*)(void*, void*, void*))0x00749B70)(pClump, (void*)ShadowAtomicRenderCB, pData);

    // 2. Render held weapon shadow into the shadow camera if owner is a CPed
    if (g_cfg.bWeaponShadow && g_pCurrentShadowOwner) {
        uintptr_t pPed = (uintptr_t)g_pCurrentShadowOwner;
        uint8_t entityType = *(uint8_t*)(pPed + 0x36) & 7;
        if (entityType == 3 && *(void**)(pPed + 0x18) == pClump) {
            void* pWeapClump = *(void**)(pPed + 0x4F4);
            if (pWeapClump && *(uint8_t*)pWeapClump == 2) { // rpCLUMP == 2
                void* pWeapFrame = *(void**)((uintptr_t)pWeapClump + 4);
                void* pHier = ((void*(__cdecl*)(void*))0x00734A40)(pClump); // GetAnimHierarchyFromSkinClump
                if (pWeapFrame && pHier) {
                    int8_t slot = *(int8_t*)(pPed + 0x718);
                    uint32_t weapType = (slot >= 0 && slot < 13)
                        ? *(uint32_t*)(pPed + 0x5A0 + (int)slot * 0x1C)
                        : 0;
                    int boneId = (weapType == 0x2E) ? 3 : 24; // 3 = BONE_SPINE1 (parachute), 24 = BONE_R_HAND
                    int boneIdx = ((int(__cdecl*)(void*, int))0x007C51A0)(pHier, boneId); // RpHAnimIDGetIndex
                    uint8_t* pMatArr = (uint8_t*)((void*(__cdecl*)(void*))0x007C5120)(pHier); // RpHAnimHierarchyGetMatrixArray
                    if (pMatArr && boneIdx >= 0 && boneIdx < 64) {
                        memcpy((uint8_t*)pWeapFrame + 0x10, pMatArr + (boneIdx << 6), 64);
                        ((void(__thiscall*)(void*, int))0x005DF400)((void*)pPed, 0);
                        ((void*(__cdecl*)(void*))0x007F0910)(pWeapFrame); // RwFrameUpdateObjects
                        ((void*(__cdecl*)(void*, void*, void*))0x00749B70)(pWeapClump, (void*)ShadowAtomicRenderCB, pData);
                    }
                }
            }
        }
    }
    return res;
}

// -----------------------------------------------------------------------------
// Hook 4: CPed::GetTransformedBonePosition Safe Wrapper (0x00707CF1)
// Cleanly returns 12 bytes if clump is null; never corrupts the call stack.
// -----------------------------------------------------------------------------
__declspec(naked) void Trampoline_BonePosition()
{
    __asm {
        push ebp
        mov ebp, esp
        mov eax, dword ptr [ecx + 0x18] // ecx = CPed*, check m_pRwClump
        test eax, eax
        je no_clump
        cmp dword ptr [eax + 4], 0      // check RwFrame*
        je no_clump
        mov edx, 0x005E4280             // CPed::GetTransformedBonePosition
        pop ebp
        jmp edx                         // Tail call preserves ecx and all 3 args
    no_clump:
        pop ebp
        ret 0x0C                        // __thiscall cleanup 3 arguments (12 bytes)
    }
}

// -----------------------------------------------------------------------------
// Hook 5: CVehicle::PreRender Safe Wrapper (0x005B1F3C)
// -----------------------------------------------------------------------------
__declspec(naked) void Trampoline_VehicleShadow()
{
    __asm {
        push ebp
        mov ebp, esp
        mov eax, dword ptr [ebp + 8]   // eax = pVehicle
        test eax, eax
        je no_clump
        mov edx, dword ptr [eax + 0x18] // vehicle->m_pRwClump
        test edx, edx
        je no_clump
        cmp dword ptr [edx + 4], 0
        je no_clump
        push eax
        mov eax, 0x00706BA0            // CRealTimeShadowManager::ReturnForThisEntity
        call eax
        pop ebp
        ret 4
    no_clump:
        xor eax, eax
        pop ebp
        ret 4
    }
}

// -----------------------------------------------------------------------------
// Hook 6: Idle() BeforeMainRender (0x0053EA12)
// Restores the call to g_realTimeShadowMan.Update() (0x00706AB0) which
// samp.dll NOPs out at 0x0053EA08! Zero runtime file I/O for maximum FPS.
// -----------------------------------------------------------------------------
void __cdecl Hook_Idle_BeforeMainRender()
{
    // 1. Ensure sunlight shadow strength is visible (matches SA-MP Addon / v3.2)
    int16_t* pSun = (int16_t*)0x00B7C4E8;
    if (*pSun < 144) {
        *pSun = 144;
    }

    // 2. Ensure local player owns Slot 0 and all active shadow slots have valid clumps
    if (*(uint8_t*)0x00C40350) {
        void* pPlayer = *(void**)0x00B7CD98;
        void* pSlot0 = *(void**)(0x00C40350 + 4);

        // Dedicate Slot 0 exclusively to the local player ped
        if (pPlayer && pSlot0) {
            void* pPlayerClump = *(void**)((uintptr_t)pPlayer + 0x18);
            if (pPlayerClump && *(void**)((uintptr_t)pPlayerClump + 4)) {
                void* pPrevOwner = *(void**)pSlot0;
                uint32_t rwType0 = *(uint32_t*)((uintptr_t)pSlot0 + 0x24);
                if (pPrevOwner != pPlayer || (rwType0 != 1 && rwType0 != 2)) {
                    if (pPrevOwner && pPrevOwner != pPlayer) {
                        *(void**)((uintptr_t)pPrevOwner + 0x134) = nullptr;
                    }
                    ((bool(__thiscall*)(void*, void*))0x00706520)(pSlot0, pPlayer);
                }
                *(void**)((uintptr_t)pPlayer + 0x134) = pSlot0;
                *(uint8_t*)((uintptr_t)pSlot0 + 4) = 1;   // m_bActive = 1
                *(uint8_t*)((uintptr_t)pSlot0 + 5) = 100; // m_nIntensity = 100
            }
        }

        for (int i = 0; i < 16; ++i) {
            void* pShadow = *(void**)(0x00C40350 + 4 + i * 4);
            if (!pShadow) continue;
            void* pOwner = *(void**)pShadow;
            if (!pOwner) continue;
            void* pClump = *(void**)((uintptr_t)pOwner + 0x18);
            if (!pClump || !*(void**)((uintptr_t)pClump + 4)) {
                // Owner lost its clump (streamed out), detach safely and clear ped->m_pShadow
                if (*(void**)((uintptr_t)pOwner + 0x134) == pShadow) {
                    *(void**)((uintptr_t)pOwner + 0x134) = nullptr;
                }
                *(void**)pShadow = nullptr;
                *(uint8_t*)((uintptr_t)pShadow + 4) = 0;
                *(uint8_t*)((uintptr_t)pShadow + 5) = 0;
                continue;
            }
            uint32_t rwType = *(uint32_t*)((uintptr_t)pShadow + 0x24);
            if (rwType != 1 && rwType != 2) {
                ((bool(__thiscall*)(void*, void*))0x00706520)(pShadow, pOwner);
            }
        }

        // 3. Call CRealTimeShadowManager::Update (0x00706AB0) — bypassed by samp.dll at 0x0053EA08!
        ((void(__thiscall*)(void*))0x00706AB0)((void*)0x00C40350);
    }

    // 4. Call original CMirrors::BeforeMainRender (0x00727140)
    ((void(__cdecl*)())0x00727140)();
}

// -----------------------------------------------------------------------------
// Initialization & Installation
// -----------------------------------------------------------------------------
static void InstallPlayerShadows()
{
    // Verify GTA SA 1.0 US executable signature
    if (*(uint8_t*)0x00706BA0 != 0x53 || *(uint8_t*)0x00706970 != 0x53) {
        Log("[WARN] GTA SA 1.0 US signature not found. Skipping hooks.");
        return;
    }

    if (!g_cfg.bEnabled) {
        Log("[INFO] PlayerShadows is disabled via PlayerShadows.ini.");
        return;
    }

    Log("[INIT] Installing PlayerShadows v3.5 (SA-MP Addon Style + Zero Runtime Overhead)...");

    // 1. Hook CPed::PreRender (0x005E6664: call 0x532b20) -> Trampoline_PedPreRender
    MakeCall(0x005E6664, (void*)Trampoline_PedPreRender);

    // 2. NOP original 11 bytes in CPed::PreRenderAfterTest (0x005E68A2)
    PatchNops(0x005E68A2, 11);

    // 3. Bypass FX Quality in CRealTimeShadowManager::ReturnForThisEntity (0x00706BCC: je -> jmp)
    PatchByte(0x00706BCC, 0xEB);

    // 4. Bypass FX Quality in CPed::PreRenderAfterTest (0x005E6766: je -> jmp)
    PatchByte(0x005E6766, 0xEB);

    // 5. Bypass FX Quality in CShadows::RenderStoredShadows (0x007113C0 & 0x00711D9D: jl -> 2 NOPs)
    PatchNops(0x007113C0, 2);
    PatchNops(0x00711D9D, 2);

    // 6. Hook CRealTimeShadowManager::RegisterEntity ped check (0x00706987)
    // Dedicated Slot 0 strictly for local player (0x00B7CD98), slots 1..15 for other peds
    MakeJmp(0x00706987, (void*)Hook_RegisterEntity_PedCheck, 10);

    // 7. Initial Shadow Opacity: Set to 100% immediately (0x00706A54)
    PatchByte(0x00706A54, 0x64);

    // 8. Safe CRealTimeShadow::Update Wrapper (0x00706B29)
    MakeCall(0x00706B29, (void*)Trampoline_ShadowUpdate);

    // 8B. Hook CShadowCamera::UpdateClump atomic & weapon renderer (0x00705C4A)
    MakeCall(0x00705C4A, (void*)Hook_UpdateClump_ForAllAtomics);

    // 9. Safe CPed::GetTransformedBonePosition Wrapper (0x00707CF1)
    MakeCall(0x00707CF1, (void*)Trampoline_BonePosition);

    // 10. Safe CVehicle::PreRender Wrapper (0x005B1F3C)
    MakeCall(0x005B1F3C, (void*)Trampoline_VehicleShadow);

    // 11. Restore CRealTimeShadowManager::Update call in Idle() at 0x0053EA12
    // (Right after 0x0053EA08 which samp.dll overwrites with 0x90909090!)
    PatchNops(0x0053EA08, 10);
    MakeCall(0x0053EA12, (void*)Hook_Idle_BeforeMainRender);

    // 12. Natural Soft Shadow Resolution, Blur & Original Vertical Gradient (128 -> 64)
    uint8_t resScale = 9; // 512x512 default
    if (g_cfg.nResolution >= 2048) resScale = 11;
    else if (g_cfg.nResolution >= 1024) resScale = 10;
    else if (g_cfg.nResolution >= 512) resScale = 9;
    else if (g_cfg.nResolution >= 256) resScale = 8;
    else resScale = 7;

    uint8_t blurScale = 8; // 256x256 soft blur default
    if (g_cfg.nBlurResolution >= 2048) blurScale = 11;
    else if (g_cfg.nBlurResolution >= 1024) blurScale = 10;
    else if (g_cfg.nBlurResolution >= 512) blurScale = 9;
    else if (g_cfg.nBlurResolution >= 256) blurScale = 8;
    else blurScale = 7;

    uint8_t blurPasses = (uint8_t)(g_cfg.nBlurPasses >= 0 ? g_cfg.nBlurPasses : 2);

    PatchByte(0x007064C2, resScale);  // m_Camera resolution (2^resScale)
    PatchByte(0x007064F9, blurScale); // m_ResampleCamera resolution (2^blurScale)
    PatchByte(0x00706825, blurScale); // m_BlurCamera resolution (2^blurScale)
    PatchByte(0x00706832, blurScale); // m_GradientCamera resolution (2^blurScale)
    PatchByte(0x00706812, blurPasses);

    // If CRealTimeShadowManager was already initialized before this ASI loaded,
    // re-create all shadow cameras so the resolution & gradient take effect immediately.
    if (*(uint8_t*)0x00C40350 != 0) {
        ((void(__thiscall*)(void*))0x00706A60)((void*)0x00C40350); // Shutdown
        ((void(__thiscall*)(void*))0x007067C0)((void*)0x00C40350); // Init
    }

    Log("[SUCCESS] PlayerShadows v3.5 installed! (Res=%dx%d, BlurRes=%dx%d, BlurPasses=%d, WeaponShadow=%d)",
        (1 << resScale), (1 << resScale), (1 << blurScale), (1 << blurScale), blurPasses, g_cfg.bWeaponShadow);
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        InitLogPath(hinstDLL);
        LoadConfig(hinstDLL);
        InstallPlayerShadows();
    }
    return TRUE;
}
