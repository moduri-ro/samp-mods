#include "SampFixesCommon.h"

// ----------------------------------------------------------------------------
// SA-MP 100+ FPS Unlock (removes samp.dll's 10ms / ~96 FPS Sleep cap & Sleep(1))
// ----------------------------------------------------------------------------
static uintptr_t g_pSampSleep10Jmp = 0; // byte at +3 inside "cmp esi, 0B; jge +0E; mov edx, 0A; sub edx, esi" (0x7D <-> 0xEB)
static uintptr_t g_pSampSleep1Arg  = 0; // byte at +1 inside "push 1; call [Sleep]; mov edx, 561A80h; jmp edx" (0x01 <-> 0x00)
static bool      g_bWePatchedGtaIdleDelay = false;

void ApplySampFpsUnlock(bool enable)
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

void InstallHighFpsAimWalkFix()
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

// ----------------------------------------------------------------------------
// High-FPS Swinging Chassis & Vehicle Door Wobble Fix (CDoor::Process)
// Vehicles with handling flag 0x10000000 (Premier, Buffalo, Police, Sabre,
// Greenwood, etc.) drive CAutomobile::m_swingingChassis through CDoor::Process.
// Vanilla GTA SA integrates m_fAngVel and applies angular damping (0.98/0.92/0.97)
// without scaling by CTimer::ms_fTimeStep / (50/30), causing rapid rear-end
// wobble/jitter at high FPS (>60 FPS / FPS Unlocker).
// ----------------------------------------------------------------------------
static const float     g_fSwingOne          = 1.0f;
static const float     g_fSwingNormInv      = 30.0f / 50.0f; // 0.6f -> 1.0 at 30 FPS
static const float     g_fSwingLossBoat     = 0.02f;         // 1 - 0.98f
static const float     g_fSwingLossFirela   = 0.08f;         // 1 - 0.92f
static const float     g_fSwingLossStd      = 0.03f;         // 1 - 0.97f (doors & m_swingingChassis)
static const uintptr_t g_jmpSwingRet_6F43D8 = 0x006F43D8;
static const uintptr_t g_jmpSwingRet_6F43A7 = 0x006F43A7;
static const uintptr_t g_jmpSwingRet_6F4427 = 0x006F4427;

__declspec(naked) static void Hook_SwingDamping_Boat()
{
    __asm {
        fld dword ptr ds:[0x00B7CB5C]
        fmul dword ptr [g_fSwingNormInv]
        fmul dword ptr [g_fSwingLossBoat]
        fsubr dword ptr [g_fSwingOne]
        jmp dword ptr [g_jmpSwingRet_6F43D8]
    }
}

__declspec(naked) static void Hook_SwingDamping_Firela()
{
    __asm {
        fld dword ptr ds:[0x00B7CB5C]
        fmul dword ptr [g_fSwingNormInv]
        fmul dword ptr [g_fSwingLossFirela]
        fsubr dword ptr [g_fSwingOne]
        jmp dword ptr [g_jmpSwingRet_6F43A7]
    }
}

__declspec(naked) static void Hook_SwingDamping_Std()
{
    __asm {
        fld dword ptr ds:[0x00B7CB5C]
        fmul dword ptr [g_fSwingNormInv]
        fmul dword ptr [g_fSwingLossStd]
        fsubr dword ptr [g_fSwingOne]
        jmp dword ptr [g_jmpSwingRet_6F43D8]
    }
}

__declspec(naked) static void Hook_SwingCompAdd()
{
    __asm {
        fld dword ptr [esi + 0x14]
        fmul dword ptr ds:[0x00B7CB5C]
        fmul dword ptr [g_fSwingNormInv]
        mov ecx, ebx
        jmp dword ptr [g_jmpSwingRet_6F4427]
    }
}

void InstallSwingingChassisFpsFix()
{
    static const uint8_t kOrigBoat[6]   = { 0xD9, 0x05, 0x10, 0x23, 0x87, 0x00 }; // 0x006F4391
    static const uint8_t kOrigFirela[6] = { 0xD9, 0x05, 0x14, 0x23, 0x87, 0x00 }; // 0x006F43A1
    static const uint8_t kOrigDirn[6]   = { 0xD9, 0x05, 0x18, 0x23, 0x87, 0x00 }; // 0x006F43CA
    static const uint8_t kOrigOther[6]  = { 0xD9, 0x05, 0x0C, 0x23, 0x87, 0x00 }; // 0x006F43D2
    static const uint8_t kOrigAdd[5]    = { 0xD9, 0x46, 0x14, 0x8B, 0xCB };       // 0x006F4422

    if (std::memcmp(reinterpret_cast<const void*>(0x006F4391), kOrigBoat,   6) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(0x006F43A1), kOrigFirela, 6) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(0x006F43CA), kOrigDirn,   6) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(0x006F43D2), kOrigOther,  6) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(0x006F4422), kOrigAdd,    5) != 0)
    {
        Log("[SampFixes] High-FPS Swinging Chassis Fix skipped (CDoor::Process already patched).\n");
        return;
    }

    WriteRel32Jmp(0x006F4391, &Hook_SwingDamping_Boat,   6);
    WriteRel32Jmp(0x006F43A1, &Hook_SwingDamping_Firela, 6);
    WriteRel32Jmp(0x006F43CA, &Hook_SwingDamping_Std,    6);
    WriteRel32Jmp(0x006F43D2, &Hook_SwingDamping_Std,    6);
    WriteRel32Jmp(0x006F4422, &Hook_SwingCompAdd,        5);

    // Also skip the visual SWINGING_CHASSIS (0x10000000) Z-axis body wag setup in
    // CAutomobile::CAutomobile (0x006B0F45: je 0x6B0FA8 -> jmp 0x6B0FA8) so cars
    // like Premier, Buffalo, Police, Sabre, Greenwood keep a rigid chassis without
    // modifying handling.cfg (Firetruck ladder at 0x6B0FA8 stays untouched).
    static const uint8_t kOrigSwingJmp[2]  = { 0x74, 0x61 };
    static const uint8_t kPatchSwingJmp[2] = { 0xEB, 0x61 };
    const bool disabledChassisWag = PatchBytesChecked(0x006B0F45, kOrigSwingJmp, kPatchSwingJmp, 2);

    Log("[SampFixes] High-FPS Swinging Chassis / CDoor::Process fix installed (disableWag=%d).\n",
        disabledChassisWag ? 1 : 0);
}

void InitSampFpsUnlock(HMODULE hSamp)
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

