#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <string>
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "../../../shared/ModuriD3D9ResetHook.h"
#include "../../card-hud/src/EmbeddedFpsFont.h"

// ============================================================================
// DamageInformer.asi by moduri.ro
//
// Standalone SA-MP Damage Informer (MODURI.RO Dark OLED style):
//   - Shows live dealt (give) & received (take) damage with weapon name.
//   - STRICTLY respects server nametag visibility rules:
//       * CNetGame::m_pSettings->m_bNameTags != 0
//       * CRemotePlayer::m_bShowNameTag != 0  (Hunger Games, Hitman undercover,
//         admin invisibility, ShowPlayerNameTagForPlayer(..., 0))
//       * 3D distance <= CNetGame::m_pSettings->m_fNameTagsDistance (50m on Bugged)
//     If ANY check fails, the player's name & ID are NEVER shown!
//   - Optional subtle crosshair hitmarker & GTA frontend hit tick sound.
//   - Toggle in-game via /dmginf (auto-saved to DamageInformer.ini).
// ============================================================================

#pragma comment(linker, "/EXPORT:damage_informer_info=_damage_informer_info@0")

extern "C" __declspec(dllexport) const char* __stdcall damage_informer_info()
{
    return "DamageInformer.asi v1.0 by moduri.ro - Server-Safe SA-MP Damage Informer";
}

namespace
{
    // ------------------------------------------------------------------------
    // Config & Paths
    // ------------------------------------------------------------------------
    HMODULE g_hSelf = nullptr;
    HANDLE  g_hInitThread = nullptr;
    volatile LONG g_bShuttingDown = 0;

    char g_moduleDir[MAX_PATH] = {};
    char g_iniPath[MAX_PATH]   = {};

    bool  g_bEnabled        = true;
    bool  g_bShowGive       = true;
    bool  g_bShowTake       = true;
    bool  g_bHitSound       = false;
    bool  g_bHitmarker      = true;
    bool  g_bTotalArrows    = true;
    int   g_nFontStyle      = 0; // 0=Inter, 1=Saira, 2=Bahnschrift, 3=Segoe UI, 4=Arial, 5=Consolas
    int   g_nDurationMs     = 3200;
    float g_fOffsetX        = 28.0f;
    float g_fOffsetY        = 40.0f;
    float g_fScale          = 1.0f;

    // ------------------------------------------------------------------------
    // SA-MP Version & Offsets (0.3.7-R1, R2, R3, R4, R5 & 0.3.DL)
    // ------------------------------------------------------------------------
    SampVersion g_sampVer  = SampVersion::Unknown;
    uint8_t*    g_sampBase = nullptr;

    inline bool IsLikelyUserPtr(const void* ptr)
    {
        uintptr_t a = reinterpret_cast<uintptr_t>(ptr);
        return a >= 0x10000u && a <= 0x7FFF0000u;
    }

    void InitPaths()
    {
        char path[MAX_PATH] = {};
        if (GetModuleFileNameA(g_hSelf, path, MAX_PATH))
        {
            char* slash = strrchr(path, '\\');
            if (slash)
            {
                size_t len = static_cast<size_t>(slash - path);
                if (len < sizeof(g_moduleDir))
                {
                    memcpy(g_moduleDir, path, len);
                    g_moduleDir[len] = '\0';
                }
            }
        }
        if (!g_moduleDir[0]) strcpy_s(g_moduleDir, ".");
        snprintf(g_iniPath, sizeof(g_iniPath), "%s\\DamageInformer.ini", g_moduleDir);
    }

    void SaveConfig()
    {
        char buf[32];
        WritePrivateProfileStringA("Settings", "Enabled",        g_bEnabled   ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Settings", "ShowGiveDamage", g_bShowGive  ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Settings", "ShowTakeDamage", g_bShowTake  ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Settings", "HitSound",       g_bHitSound  ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Settings", "Hitmarker",      g_bHitmarker ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Settings", "TotalArrows",    g_bTotalArrows ? "1" : "0", g_iniPath);
        snprintf(buf, sizeof(buf), "%d", g_nFontStyle);
        WritePrivateProfileStringA("Settings", "FontStyle", buf, g_iniPath);
        snprintf(buf, sizeof(buf), "%d", g_nDurationMs);
        WritePrivateProfileStringA("Settings", "DurationMs", buf, g_iniPath);
        snprintf(buf, sizeof(buf), "%.0f", g_fOffsetX);
        WritePrivateProfileStringA("Settings", "OffsetX", buf, g_iniPath);
        snprintf(buf, sizeof(buf), "%.0f", g_fOffsetY);
        WritePrivateProfileStringA("Settings", "OffsetY", buf, g_iniPath);
        snprintf(buf, sizeof(buf), "%.2f", g_fScale);
        WritePrivateProfileStringA("Settings", "Scale", buf, g_iniPath);
    }

    void LoadConfig()
    {
        const bool exists = (GetFileAttributesA(g_iniPath) != INVALID_FILE_ATTRIBUTES);
        g_bEnabled    = GetPrivateProfileIntA("Settings", "Enabled", 1, g_iniPath) != 0;
        g_bShowGive   = GetPrivateProfileIntA("Settings", "ShowGiveDamage", 1, g_iniPath) != 0;
        g_bShowTake   = GetPrivateProfileIntA("Settings", "ShowTakeDamage", 1, g_iniPath) != 0;
        g_bHitSound   = GetPrivateProfileIntA("Settings", "HitSound", 0, g_iniPath) != 0;
        g_bHitmarker  = GetPrivateProfileIntA("Settings", "Hitmarker", 1, g_iniPath) != 0;
        g_bTotalArrows = GetPrivateProfileIntA("Settings", "TotalArrows", 1, g_iniPath) != 0;
        g_nFontStyle  = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "FontStyle", 0, g_iniPath)), 0, 5);
        g_nDurationMs = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "DurationMs", 3200, g_iniPath)), 800, 8000);
        char buf[32] = {};
        GetPrivateProfileStringA("Settings", "OffsetX", "28", buf, sizeof(buf), g_iniPath);
        g_fOffsetX = static_cast<float>(atof(buf));
        GetPrivateProfileStringA("Settings", "OffsetY", "40", buf, sizeof(buf), g_iniPath);
        g_fOffsetY = static_cast<float>(atof(buf));
        GetPrivateProfileStringA("Settings", "Scale", "1.0", buf, sizeof(buf), g_iniPath);
        g_fScale = std::clamp(static_cast<float>(atof(buf)), 0.7f, 1.8f);
        if (!exists)
            SaveConfig();
    }

    // ------------------------------------------------------------------------
    // Weapon Name & Default SA-MP Damage Helpers
    // ------------------------------------------------------------------------
    const char* GetWeaponName(uint32_t id)
    {
        switch (id)
        {
        case 0:  return "Fist";
        case 1:  return "Brass Knuckles";
        case 2:  return "Golf Club";
        case 3:  return "Nightstick";
        case 4:  return "Knife";
        case 5:  return "Bat";
        case 6:  return "Shovel";
        case 7:  return "Pool Cue";
        case 8:  return "Katana";
        case 9:  return "Chainsaw";
        case 16: return "Grenade";
        case 18: return "Molotov";
        case 22: return "Colt 45";
        case 23: return "Silenced";
        case 24: return "Deagle";
        case 25: return "Shotgun";
        case 26: return "Sawn-Off";
        case 27: return "Combat";
        case 28: return "UZI";
        case 29: return "MP5";
        case 30: return "AK-47";
        case 31: return "M4";
        case 32: return "Tec-9";
        case 33: return "Rifle";
        case 34: return "Sniper";
        case 35: return "RPG";
        case 37: return "Flamethrower";
        case 38: return "Minigun";
        default: return "Weapon";
        }
    }

    float EstimateWeaponDamage(uint32_t id)
    {
        switch (id)
        {
        case 0:  return 2.64f;  // Fist
        case 1:  return 5.28f;  // Brass Knuckles
        case 2:
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
        case 8:  return 4.62f;  // Melee weapons
        case 9:  return 13.20f; // Chainsaw
        case 16: return 75.00f; // Grenade
        case 18: return 5.00f;  // Molotov
        case 22: return 8.25f;
        case 23: return 13.20f;
        case 24: return 46.20f;
        case 25: return 24.75f;
        case 26: return 24.75f;
        case 27: return 24.75f;
        case 28: return 6.60f;
        case 29: return 8.25f;
        case 30: return 9.90f;
        case 31: return 9.90f;
        case 32: return 6.60f;
        case 33: return 24.75f;
        case 34: return 41.25f;
        case 35: return 75.00f; // RPG
        case 37: return 5.00f;  // Flamethrower
        case 38: return 46.20f;
        default: return 5.0f;
        }
    }

    void PlayHitTickSound()
    {
        if (!g_bHitSound) return;
        __try {
            // CAudioEngine::ReportFrontendAudioEvent(int eventId, float volumeChange, float speed)
            // Event 3 = AE_FRONTEND_HIGHLIGHT (crisp subtle tick, 100% audible in GTA SA)
            using ReportFn = void(__thiscall*)(void*, int, float, float);
            reinterpret_cast<ReportFn>(0x00506EA0)(reinterpret_cast<void*>(0x00B6BC90), 3, 0.0f, 1.25f);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // ------------------------------------------------------------------------
    // SA-MP Player Pool & Strict Server Nametag Visibility Check
    // ------------------------------------------------------------------------
    struct RemotePlayerMatch
    {
        uint16_t playerId;
        bool     canShowName;
        bool     isAfk;
        char     name[32];
        float    hpArmour;
    };

    bool ReadMsvcString(const void* strAddr, char* outBuf, size_t outSize)
    {
        if (!strAddr || !IsLikelyUserPtr(strAddr)) return false;
        struct MsvcStr {
            union { char smallBuf[16]; char* heapPtr; };
            uint32_t len;
            uint32_t cap;
        };
        const MsvcStr* s = reinterpret_cast<const MsvcStr*>(strAddr);
        if (s->len == 0 || s->len > 24 || s->len >= outSize) return false;
        const char* src = (s->cap < 16) ? s->smallBuf : s->heapPtr;
        if (!src || !IsLikelyUserPtr(src)) return false;
        memcpy(outBuf, src, s->len);
        outBuf[s->len] = '\0';
        return true;
    }

    bool GetEntityPos(const void* ent, float& ox, float& oy, float& oz)
    {
        if (!ent || !IsLikelyUserPtr(ent)) return false;
        const uint8_t* e = reinterpret_cast<const uint8_t*>(ent);
        const uint8_t* mat = *reinterpret_cast<const uint8_t* const*>(e + 0x14);
        if (mat && IsLikelyUserPtr(mat))
        {
            ox = *reinterpret_cast<const float*>(mat + 0x30);
            oy = *reinterpret_cast<const float*>(mat + 0x34);
            oz = *reinterpret_cast<const float*>(mat + 0x38);
            return true;
        }
        ox = *reinterpret_cast<const float*>(e + 0x04);
        oy = *reinterpret_cast<const float*>(e + 0x08);
        oz = *reinterpret_cast<const float*>(e + 0x0C);
        return true;
    }

    bool LookupRemotePlayerByGtaPed(const void* targetGtaPed, RemotePlayerMatch& out)
    {
        out = {};
        out.playerId = 0xFFFF;
        if (!g_sampBase || g_sampVer == SampVersion::Unknown || !targetGtaPed || !IsLikelyUserPtr(targetGtaPed))
            return false;

        __try {
            const bool isR1Layout = (g_sampVer == SampVersion::R1 || g_sampVer == SampVersion::R2);
            const bool isR5Layout = (g_sampVer == SampVersion::R5);
            uintptr_t offNetGame = 0;
            uintptr_t offPPlPool = 0;
            switch (g_sampVer)
            {
            case SampVersion::R1: offNetGame = 0x21A0F8u; offPPlPool = 0x18u; break;
            case SampVersion::R2: offNetGame = 0x21A100u; offPPlPool = 0x18u; break;
            case SampVersion::R3: offNetGame = 0x26E8DCu; offPPlPool = 0x08u; break;
            case SampVersion::R4: offNetGame = 0x26EA1Cu; offPPlPool = 0x08u; break;
            case SampVersion::R5: offNetGame = 0x26EB94u; offPPlPool = 0x04u; break;
            case SampVersion::DL: offNetGame = 0x2ACA24u; offPPlPool = 0x08u; break;
            default: return false;
            }
            const uintptr_t offSettings = isR1Layout ? 0x3C5u  : 0x3D5u;
            const uintptr_t offPools    = isR1Layout ? 0x3CDu  : 0x3DEu;
            const uintptr_t offListed   = isR1Layout ? 0xFDEu  : (isR5Layout ? 0x2Au   : 0xFB4u);
            const uintptr_t offRemArr   = isR1Layout ? 0x2Eu   : (isR5Layout ? 0x1F8Au : 0x4u);
            const uintptr_t offRemData  = isR5Layout ? 0x10u   : 0x00u;
            const uintptr_t offNick     = isR5Layout ? 0x18u   : 0x0Cu;
            const uintptr_t offSampPed  = isR5Layout ? 0x1DDu  : 0x00u;
            const uintptr_t offHp       = isR1Layout ? 0x1BCu  : 0x1B0u;
            const uintptr_t offArm      = isR1Layout ? 0x1B8u  : 0x1ACu;
            const uintptr_t offShowTag  = isR1Layout ? 0xB3u   : (isR5Layout ? 0x04u   : 0x17Bu);
            const uintptr_t offStatus   = isR1Layout ? 0x1D1u  : (isR5Layout ? 0x1C5u  : 0u);

            uint8_t* ng = *reinterpret_cast<uint8_t**>(g_sampBase + offNetGame);
            if (!ng || !IsLikelyUserPtr(ng)) return false;

            // Read server's live nametag settings (m_bNameTags @ +0x38, m_fNameTagsDistance @ +0x27)
            bool  globalNameTags = true;
            float maxTagDist     = 50.0f;
            uint8_t* settings = *reinterpret_cast<uint8_t**>(ng + offSettings);
            if (settings && IsLikelyUserPtr(settings))
            {
                globalNameTags = (settings[0x38] != 0);
                float d = *reinterpret_cast<const float*>(settings + 0x27);
                if (d > 0.5f && d < 500.0f)
                    maxTagDist = d;
            }

            uint8_t* pools = *reinterpret_cast<uint8_t**>(ng + offPools);
            if (!pools || !IsLikelyUserPtr(pools)) return false;
            uint8_t* pPool = *reinterpret_cast<uint8_t**>(pools + offPPlPool);
            if (!pPool || !IsLikelyUserPtr(pPool)) return false;

            const int*   listed  = reinterpret_cast<const int*>(pPool + offListed);
            void* const* remInfo = reinterpret_cast<void* const*>(pPool + offRemArr);

            using FindPlayerPedFn = void* (__cdecl*)(int);
            void* localPed = reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0);
            float lx = 0.0f, ly = 0.0f, lz = 0.0f;
            const bool hasLocalPos = GetEntityPos(localPed, lx, ly, lz);

            for (int id = 0; id < 1004; ++id)
            {
                if (listed[id] != 1) continue;
                uint8_t* info = reinterpret_cast<uint8_t*>(remInfo[id]);
                if (!info || !IsLikelyUserPtr(info)) continue;

                uint8_t* remData = *reinterpret_cast<uint8_t**>(info + offRemData);
                if (!remData || !IsLikelyUserPtr(remData)) continue;

                uint8_t* sampPed = *reinterpret_cast<uint8_t**>(remData + offSampPed);
                if (!sampPed || !IsLikelyUserPtr(sampPed)) continue;

                void* gtaPed = *reinterpret_cast<void**>(sampPed + 0x2A4);
                if (gtaPed != targetGtaPed) continue;

                out.playerId = static_cast<uint16_t>(id);
                out.hpArmour = *reinterpret_cast<const float*>(remData + offHp)
                             + *reinterpret_cast<const float*>(remData + offArm);
                out.isAfk    = (offStatus != 0)
                             ? (*reinterpret_cast<const int32_t*>(remData + offStatus) == 2)
                             : false;

                // Strict 3-part server nametag privacy check:
                // 1) Global ShowNameTags(1)
                // 2) Per-player ShowPlayerNameTagForPlayer == 1 (blocks Hunger Games, Hitman undercover, hidden staff!)
                // 3) 3D distance <= server SetNameTagDrawDistance (50.0m on Bugged) measured from BOTH
                //    TheCamera.m_vecGameCamPos (0x00B6F930 — what SA-MP uses!) and localPed, with a -2m safety margin.
                bool showTag = globalNameTags && (*reinterpret_cast<const int32_t*>(remData + offShowTag) != 0);
                if (showTag && hasLocalPos)
                {
                    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
                    if (GetEntityPos(gtaPed, tx, ty, tz))
                    {
                        const float effMax = (std::max)(1.0f, maxTagDist - 2.0f);
                        const float effMaxSq = effMax * effMax;

                        const float pdx = tx - lx, pdy = ty - ly, pdz = tz - lz;
                        const float pedDistSq = pdx * pdx + pdy * pdy + pdz * pdz;

                        const float* camPos = reinterpret_cast<const float*>(0x00B6F930); // TheCamera.m_vecGameCamPos
                        const float cdx = tx - camPos[0], cdy = ty - camPos[1], cdz = tz - camPos[2];
                        const float camDistSq = cdx * cdx + cdy * cdy + cdz * cdz;

                        if (pedDistSq > effMaxSq || camDistSq > effMaxSq)
                            showTag = false;
                    }
                    else
                    {
                        showTag = false;
                    }
                }

                out.canShowName = showTag && ReadMsvcString(info + offNick, out.name, sizeof(out.name));
                return true;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
        return false;
    }

    // ------------------------------------------------------------------------
    // Dual-Column Per-Hit Combat Feed (Left = Taken Red, Right = Given Mint)
    // Matches the clean crosshair-flanking big-total + per-hit dissolve style.
    // ------------------------------------------------------------------------
    struct HitLine
    {
        bool  active;
        bool  isAfk;
        DWORD hitTick;
        int   dmgInt;
        float smoothY;
        bool  hasSmoothY;
        char  dmgText[16];  // "+46", "-46", or "AFK"
        char  nameText[36]; // "nightmare" / "Dexie" (empty if hidden by server)
    };

    constexpr int kMaxLinesPerSide = 6;
    struct SideState
    {
        HitLine lines[kMaxLinesPerSide];
        int     comboTotal;
        DWORD   lastHitTick;
    };

    SideState g_giveSide = {};
    SideState g_takeSide = {};
    DWORD     g_lastHitmarkerTick = 0;
    bool      g_lastEventIsGive = true;
    DWORD     g_lastEventTick   = 0;

    void PushDamageEvent(bool isGive, uint16_t /*playerId*/, bool showName, const char* name, const char* /*weap*/, float dmg, bool isAfk = false)
    {
        if (!g_bEnabled || (!isAfk && dmg < 0.5f)) return;
        if (isGive && !g_bShowGive) return;
        if (!isGive && !g_bShowTake) return;

        const int dmgInt = isAfk ? 0 : (std::max)(1, static_cast<int>(roundf(dmg)));
        const DWORD now = GetTickCount();
        if (isGive && !isAfk)
        {
            g_lastHitmarkerTick = now;
            PlayHitTickSound();
        }

        SideState& side = isGive ? g_giveSide : g_takeSide;
        const DWORD comboDur = static_cast<DWORD>(g_nDurationMs) + 400u;
        if (side.lastHitTick == 0 || (now - side.lastHitTick) >= comboDur)
            side.comboTotal = 0;
        if (!isAfk)
            side.comboTotal += dmgInt;
        side.lastHitTick = now;
        g_lastEventIsGive = isGive;
        g_lastEventTick   = now;

        for (int i = kMaxLinesPerSide - 1; i > 0; --i)
            side.lines[i] = side.lines[i - 1];

        HitLine& e = side.lines[0];
        e = {};
        e.active     = true;
        e.isAfk      = isAfk;
        e.hitTick    = now;
        e.dmgInt     = dmgInt;
        e.smoothY    = -6.0f;
        e.hasSmoothY = false;

        if (isAfk)
            strcpy_s(e.dmgText, "AFK");
        else
            snprintf(e.dmgText, sizeof(e.dmgText), "%s%d", isGive ? "+" : "-", dmgInt);
        if (showName && name && name[0])
            strncpy_s(e.nameText, name, _TRUNCATE);
        else
            e.nameText[0] = '\0';
    }

    // ------------------------------------------------------------------------
    // Hooks: CWeapon::DoBulletImpact + CPedDamageResponseCalculator::ComputeDamageResponse
    //   - DoBulletImpact catches instant-hit bullets (Deagle, M4, AK, Rifle, etc.)
    //   - ComputeDamageResponse catches Sniper (34), Melee, Explosives, and any
    //     other weapon that bypasses DoBulletImpact (deduplicated within 25ms).
    // ------------------------------------------------------------------------
    void* g_origDoBulletImpact   = nullptr;
    void* g_origComputeDmgResp   = nullptr;
    void* g_origDrawAfterFade    = reinterpret_cast<void*>(0x0058D490);

    uint16_t g_lastTakeAttackerId = 0xFFFF;
    uint32_t g_lastTakeWeapId     = 0xFFFF;
    DWORD    g_lastTakeTick       = 0;

    uint16_t g_lastGiveCdrVictimId = 0xFFFF;
    uint32_t g_lastGiveCdrWeapId   = 0xFFFF;
    DWORD    g_lastGiveCdrTick     = 0;

    typedef void(__thiscall* DoBulletImpactFn)(void*, void*, void*, void*, void*, void*, int);
    void __fastcall Hook_CWeapon_DoBulletImpact(
        void* weapon, void* /*edx*/, void* owner, void* victim, void* startPt, void* endPt, void* colPoint, int incHit)
    {
        if (g_origDoBulletImpact)
            reinterpret_cast<DoBulletImpactFn>(g_origDoBulletImpact)(weapon, owner, victim, startPt, endPt, colPoint, incHit);

        if (!g_bEnabled || !g_bShowGive || !victim || !IsLikelyUserPtr(victim))
            return;

        __try {
            using FindPlayerPedFn = void* (__cdecl*)(int);
            void* localPed = reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0);
            if (!localPed || owner != localPed || victim == localPed)
                return;

            // Check entity type == ENTITY_TYPE_PED (3)
            const uint8_t entType = (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(victim) + 0x36)) & 0x07u;
            if (entType != 3)
                return;

            uint32_t weapId = 0;
            if (weapon && IsLikelyUserPtr(weapon))
                weapId = *reinterpret_cast<const uint32_t*>(weapon);

            RemotePlayerMatch match = {};
            if (LookupRemotePlayerByGtaPed(victim, match))
            {
                if (match.hpArmour <= 0.0f)
                    return; // Target is already at 0 HP / dead
                const float estDmg = EstimateWeaponDamage(weapId);
                PushDamageEvent(true, match.playerId, match.canShowName, match.name, GetWeaponName(weapId), estDmg, match.isAfk);
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    typedef void(__thiscall* ComputeDmgRespFn)(void*, void*, void*, bool);
    void __fastcall Hook_ComputeDamageResponse(
        void* calc, void* /*edx*/, void* victimPed, void* dmgResp, bool bSpeak)
    {
        // Snapshot calculator inputs BEFORE calling original (in case SA-MP's hook alters them)
        const void* damager = nullptr;
        float       dmgFact = 0.0f;
        uint32_t    weapId  = 0;
        bool        haveCalc = false;

        const bool wantGive = g_bEnabled && g_bShowGive;
        const bool wantTake = g_bEnabled && g_bShowTake;

        if ((wantGive || wantTake) && calc && victimPed && IsLikelyUserPtr(calc) && IsLikelyUserPtr(victimPed))
        {
            __try {
                const uint8_t* c = reinterpret_cast<const uint8_t*>(calc);
                damager  = *reinterpret_cast<const void* const*>(c + 0x00);
                dmgFact  = *reinterpret_cast<const float*>(c + 0x04);
                weapId   = *reinterpret_cast<const uint32_t*>(c + 0x0C);
                haveCalc = true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        }

        if (g_origComputeDmgResp)
            reinterpret_cast<ComputeDmgRespFn>(g_origComputeDmgResp)(calc, victimPed, dmgResp, bSpeak);

        if (!haveCalc)
            return;

        __try {
            using FindPlayerPedFn = void* (__cdecl*)(int);
            void* localPed = reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0);
            if (!localPed)
                return;

            // Helper: resolve damager entity (ped directly OR vehicle's driver ped)
            const void* attackerPed = damager;
            if (attackerPed && IsLikelyUserPtr(attackerPed))
            {
                const uint8_t entType = (*reinterpret_cast<const uint8_t*>(reinterpret_cast<const uint8_t*>(attackerPed) + 0x36)) & 0x07u;
                if (entType == 2) // ENTITY_TYPE_VEHICLE -> resolve driver
                {
                    attackerPed = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(attackerPed) + 0x460);
                }
            }

            // Read exact computed GTA damage response (0 when godmode / proof / blocked)
            float respSum = 0.0f;
            if (dmgResp && IsLikelyUserPtr(dmgResp))
            {
                const float respHp  = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(dmgResp) + 0x00);
                const float respArm = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(dmgResp) + 0x04);
                respSum = (std::max)(0.0f, respHp) + (std::max)(0.0f, respArm);
            }

            // CASE A: INCOMING DAMAGE (a remote player hit US)
            // Naturally ignores connect/spawn -100, hunger -1 ticks, and /flymode ground-hit -20 spam!
            if (victimPed == localPed)
            {
                if (!wantTake || !attackerPed || attackerPed == localPed)
                    return;
                // Ignore if godmode / invulnerable (ComputeDamageResponse computed 0 actual damage)
                if (respSum < 0.5f || respSum > 200.0f)
                    return;

                RemotePlayerMatch match = {};
                if (!LookupRemotePlayerByGtaPed(attackerPed, match))
                    return;

                // GTA SA calls ComputeDamageResponse twice per hit (AffectsPed + AffectPed): dedup within 85ms!
                const DWORD now = GetTickCount();
                if (match.playerId == g_lastTakeAttackerId &&
                    weapId == g_lastTakeWeapId &&
                    (now - g_lastTakeTick) < 85u)
                {
                    return;
                }
                g_lastTakeAttackerId = match.playerId;
                g_lastTakeWeapId     = weapId;
                g_lastTakeTick       = now;

                PushDamageEvent(false, match.playerId, match.canShowName, match.name, GetWeaponName(weapId), respSum);
                return;
            }

            // CASE B: OUTGOING DAMAGE (WE hit a remote player)
            // Instant-hit bullet weapons (22..33, 38) are already handled cleanly by DoBulletImpact!
            // Here we only handle Sniper (34), Fist (0), Melee (1..15), Explosives/Fire, and Car Ram.
            if (!wantGive || attackerPed != localPed)
                return;
            if ((weapId >= 22u && weapId <= 33u) || weapId == 38u)
                return;

            RemotePlayerMatch match = {};
            if (!LookupRemotePlayerByGtaPed(victimPed, match))
                return;
            if (match.hpArmour <= 0.0f)
                return; // Target is already at 0 HP / dead

            // Dedup GTA SA's double ComputeDamageResponse call (AffectsPed + AffectPed) within 85ms!
            const DWORD now = GetTickCount();
            if (match.playerId == g_lastGiveCdrVictimId &&
                weapId == g_lastGiveCdrWeapId &&
                (now - g_lastGiveCdrTick) < 85u)
            {
                return;
            }
            g_lastGiveCdrVictimId = match.playerId;
            g_lastGiveCdrWeapId   = weapId;
            g_lastGiveCdrTick     = now;

            float dmg = (respSum >= 0.5f && respSum <= 200.0f) ? respSum : 0.0f;
            if (dmg < 0.5f)
            {
                dmg = EstimateWeaponDamage(weapId);
                if (weapId <= 18u || weapId >= 35u)
                {
                    const float scaled = dmgFact * 0.33f;
                    if (scaled >= 0.5f && scaled <= 200.0f)
                        dmg = scaled;
                }
            }
            PushDamageEvent(true, match.playerId, match.canShowName, match.name, GetWeaponName(weapId), dmg, match.isAfk);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // Incoming player damage is handled directly inside Hook_ComputeDamageResponse (victimPed == localPed).

    // ------------------------------------------------------------------------
    // D3D9 Clean Text-Only Renderer (Inter Bold / Arial Bold, Zero Boxes)
    // ------------------------------------------------------------------------
    ID3DXFont*        g_pFontBig  = nullptr;
    ID3DXFont*        g_pFontLine = nullptr;
    IDirect3DDevice9* g_fontDev   = nullptr;
    int               g_curFontH  = 0;
    int               g_curFontStyle = -1;
    bool              g_interReg  = false;
    bool              g_sairaReg  = false;

    const char* GetFontStyleName(int style)
    {
        switch (style)
        {
        case 1:  return "Saira";
        case 2:  return "Bahnschrift";
        case 3:  return "Segoe UI";
        case 4:  return "Arial";
        case 5:  return "Consolas";
        default: return "Inter";
        }
    }

    void ReleaseFonts()
    {
        if (g_pFontBig)  { g_pFontBig->Release();  g_pFontBig  = nullptr; }
        if (g_pFontLine) { g_pFontLine->Release(); g_pFontLine = nullptr; }
        g_fontDev      = nullptr;
        g_curFontH     = 0;
        g_curFontStyle = -1;
    }

    void EnsureFont(IDirect3DDevice9* pDev, float uiScale)
    {
        if (!g_interReg)
            g_interReg = ModuriFont::EnsureInterLoaded();
        if (!g_sairaReg)
            g_sairaReg = ModuriFpsFont::EnsureSairaLoaded();
        int lineH = (std::max)(16, static_cast<int>(roundf(20.0f * uiScale)));
        int bigH  = (std::max)(28, static_cast<int>(roundf(36.0f * uiScale)));
        if (g_pFontBig && g_pFontLine && g_fontDev == pDev && g_curFontH == lineH && g_curFontStyle == g_nFontStyle)
            return;
        ReleaseFonts();
        g_fontDev      = pDev;
        g_curFontH     = lineH;
        g_curFontStyle = g_nFontStyle;
        const char* face = GetFontStyleName(g_nFontStyle);
        if (g_nFontStyle == 0 && !g_interReg) face = "Arial";
        if (g_nFontStyle == 1 && !g_sairaReg) face = "Arial";
        auto makeFont = [&](int h, UINT w, ID3DXFont** out) {
            D3DXCreateFontA(pDev, h, 0, w, 1, FALSE, DEFAULT_CHARSET,
                            OUT_TT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, out);
            if (!*out)
                D3DXCreateFontA(pDev, h, 0, w, 1, FALSE, DEFAULT_CHARSET,
                                OUT_TT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Arial", out);
        };
        makeFont(bigH,  FW_BOLD, &g_pFontBig);
        makeFont(lineH, FW_BOLD, &g_pFontLine);
    }

    struct Vtx2D { float x, y, z, rhw; D3DCOLOR col; };
    constexpr DWORD kFvf2D = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

    void DrawLine2D(IDirect3DDevice9* pDev, float x1, float y1, float x2, float y2, D3DCOLOR col)
    {
        Vtx2D v[2] = { { x1, y1, 0.0f, 1.0f, col }, { x2, y2, 0.0f, 1.0f, col } };
        pDev->SetTexture(0, nullptr);
        pDev->SetFVF(kFvf2D);
        pDev->DrawPrimitiveUP(D3DPT_LINELIST, 1, v, sizeof(Vtx2D));
    }

    void InvalidateRwCache()
    {
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    }

    DWORD g_lastRenderTick = 0;

    float MeasureTextW(ID3DXFont* font, const char* s)
    {
        if (!font || !s || !s[0]) return 0.0f;
        RECT rc = {};
        font->DrawTextA(nullptr, s, -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        return static_cast<float>(rc.right - rc.left);
    }

    void DrawShadowText(ID3DXFont* font, const char* s, float x, float y, D3DCOLOR col, uint8_t shdAlpha)
    {
        if (!font || !s || !s[0]) return;
        const LONG ix = static_cast<LONG>(roundf(x));
        const LONG iy = static_cast<LONG>(roundf(y));
        RECT rs = { ix + 1, iy + 1, ix + 500, iy + 60 };
        RECT rf = { ix,     iy,     ix + 500, iy + 60 };
        font->DrawTextA(nullptr, s, -1, &rs, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP, D3DCOLOR_ARGB(shdAlpha, 0, 0, 0));
        font->DrawTextA(nullptr, s, -1, &rf, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP, col);
    }

    void RenderSideColumn(
        SideState& side, bool isGive, float anchorX, float anchorY,
        float uiScale, DWORD now, float lerpK)
    {
        const DWORD lineDur   = static_cast<DWORD>(g_nDurationMs);
        const DWORD lineFade  = (lineDur > 600u) ? (lineDur - 600u) : 0u;
        const DWORD comboDur  = lineDur + 400u;
        const DWORD comboFade = (comboDur > 600u) ? (comboDur - 600u) : 0u;

        // Expire old individual hit lines without reducing comboTotal
        bool hasActiveLine = false;
        for (int i = 0; i < kMaxLinesPerSide; ++i)
        {
            if (side.lines[i].active)
            {
                if ((now - side.lines[i].hitTick) >= lineDur)
                    side.lines[i].active = false;
                else
                    hasActiveLine = true;
            }
        }

        // Check if the running combo total itself has expired
        if (side.lastHitTick == 0 || (side.comboTotal <= 0 && !hasActiveLine))
            return;
        const DWORD comboAge = now - side.lastHitTick;
        if (comboAge >= comboDur)
        {
            side.comboTotal  = 0;
            side.lastHitTick = 0;
            if (!hasActiveLine) return;
        }

        if (side.comboTotal > 0 && comboAge < comboDur)
        {
            float topAlpha = 1.0f;
            if (comboAge < 80u)
            {
                const float p = static_cast<float>(comboAge) / 80.0f;
                topAlpha = 1.0f - (1.0f - p) * (1.0f - p);
            }
            else if (comboAge > comboFade)
            {
                const float f = 1.0f - static_cast<float>(comboAge - comboFade) / 600.0f;
                topAlpha = std::clamp(f * f, 0.0f, 1.0f);
            }

            // 1. Big bold running combo total on top (stays steady until burst ends, then fades & resets)
            char totalBuf[16];
            snprintf(totalBuf, sizeof(totalBuf), "%d", side.comboTotal);
            const float totalW = MeasureTextW(g_pFontBig, totalBuf);
            const float totalX = isGive ? anchorX : (anchorX - totalW);
            const uint8_t aTop  = static_cast<uint8_t>(255.0f * topAlpha);
            const uint8_t aShdT = static_cast<uint8_t>(170.0f * topAlpha);
            const D3DCOLOR accentTop = isGive
                ? D3DCOLOR_ARGB(aTop, 74, 222, 128) // Emerald green (#4ADE80)
                : D3DCOLOR_ARGB(aTop, 239, 68, 68); // Crimson red (#EF4444)
            DrawShadowText(g_pFontBig, totalBuf, totalX, anchorY, accentTop, aShdT);
            if (g_bTotalArrows && g_lastEventTick != 0 && (g_lastEventIsGive == isGive))
            {
                IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
                if (pDev)
                {
                    const float cyArr = anchorY + 18.0f * uiScale;
                    const float aw = 7.0f * uiScale;
                    const float ah = 6.0f * uiScale;
                    const float t  = (std::max)(2.4f, 2.8f * uiScale);
                    const D3DCOLOR shdCol = D3DCOLOR_ARGB(aShdT, 0, 0, 0);

                    auto drawChevron = [&](float tipX, float tailX, float ox, float oy, D3DCOLOR col) {
                        const float dir = (tailX > tipX) ? 1.0f : -1.0f;
                        const float innerTipX = tipX + dir * t;
                        Vtx2D tris[12] = {
                            // Top arm
                            { tailX + ox,     cyArr - ah + oy,     0.0f, 1.0f, col },
                            { tipX + ox,      cyArr + oy,          0.0f, 1.0f, col },
                            { innerTipX + ox, cyArr + oy,          0.0f, 1.0f, col },
                            { tailX + ox,     cyArr - ah + oy,     0.0f, 1.0f, col },
                            { innerTipX + ox, cyArr + oy,          0.0f, 1.0f, col },
                            { tailX + ox,     cyArr - ah + t + oy, 0.0f, 1.0f, col },
                            // Bottom arm
                            { tailX + ox,     cyArr + ah - t + oy, 0.0f, 1.0f, col },
                            { innerTipX + ox, cyArr + oy,          0.0f, 1.0f, col },
                            { tipX + ox,      cyArr + oy,          0.0f, 1.0f, col },
                            { tailX + ox,     cyArr + ah - t + oy, 0.0f, 1.0f, col },
                            { tipX + ox,      cyArr + oy,          0.0f, 1.0f, col },
                            { tailX + ox,     cyArr + ah + oy,     0.0f, 1.0f, col },
                        };
                        pDev->SetTexture(0, nullptr);
                        pDev->SetFVF(kFvf2D);
                        pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 4, tris, sizeof(Vtx2D));
                    };

                    if (isGive)
                    {
                        const float tipX = totalX + totalW + 8.0f * uiScale;
                        drawChevron(tipX, tipX + aw, 1.0f, 1.0f, shdCol);
                        drawChevron(tipX, tipX + aw, 0.0f, 0.0f, accentTop);
                    }
                    else
                    {
                        const float tipX = totalX - 8.0f * uiScale;
                        drawChevron(tipX, tipX - aw, 1.0f, 1.0f, shdCol);
                        drawChevron(tipX, tipX - aw, 0.0f, 0.0f, accentTop);
                    }
                }
            }
        }

        // 2. Per-hit animated lines right below the big total
        const float listTopY = anchorY + 35.0f * uiScale;
        const float lineStep = 21.5f * uiScale;
        const float gapPx    = 7.0f * uiScale;
        int visibleIdx = 0;

        for (int i = 0; i < kMaxLinesPerSide; ++i)
        {
            HitLine& e = side.lines[i];
            if (!e.active) continue;

            const DWORD age = now - e.hitTick;
            float alphaF = 1.0f;
            if (age < 90u)
            {
                const float p = static_cast<float>(age) / 90.0f;
                alphaF = 1.0f - (1.0f - p) * (1.0f - p);
            }
            else if (age > lineFade)
            {
                const float f = 1.0f - static_cast<float>(age - lineFade) / 600.0f;
                alphaF = std::clamp(f * f, 0.0f, 1.0f);
            }
            // Subtle progressive dim on older stacked lines for depth
            const float depthFade = (visibleIdx == 0) ? 1.0f : (std::max)(0.42f, 1.0f - 0.14f * static_cast<float>(visibleIdx));
            alphaF *= depthFade;

            const float targetY = static_cast<float>(visibleIdx) * lineStep;
            if (!e.hasSmoothY)
            {
                e.smoothY = targetY - 6.0f * uiScale;
                e.hasSmoothY = true;
            }
            else
            {
                e.smoothY += (targetY - e.smoothY) * lerpK;
            }
            ++visibleIdx;

            const uint8_t aFg  = static_cast<uint8_t>(255.0f * alphaF);
            const uint8_t aShd = static_cast<uint8_t>(165.0f * alphaF);
            const D3DCOLOR colDmg  = e.isAfk
                ? D3DCOLOR_ARGB(aFg, 192, 132, 252) // Violet (#C084FC) for AFK target
                : (isGive
                    ? D3DCOLOR_ARGB(aFg, 74, 222, 128) // Emerald green (#4ADE80)
                    : D3DCOLOR_ARGB(aFg, 239, 68, 68)); // Crimson red (#EF4444)
            const D3DCOLOR colName = D3DCOLOR_ARGB(aFg, 242, 244, 248);

            const float y = listTopY + e.smoothY;
            const float wDmg  = MeasureTextW(g_pFontLine, e.dmgText);
            const float wName = e.nameText[0] ? MeasureTextW(g_pFontLine, e.nameText) : 0.0f;

            if (isGive)
            {
                // RIGHT of crosshair, left-aligned: "+46 nightmare" (or "+46")
                DrawShadowText(g_pFontLine, e.dmgText, anchorX, y, colDmg, aShd);
                if (wName > 0.0f)
                    DrawShadowText(g_pFontLine, e.nameText, anchorX + wDmg + gapPx, y, colName, aShd);
            }
            else
            {
                // LEFT of crosshair, right-aligned: "Dexie -46" (or "-46")
                const float dmgX = anchorX - wDmg;
                DrawShadowText(g_pFontLine, e.dmgText, dmgX, y, colDmg, aShd);
                if (wName > 0.0f)
                    DrawShadowText(g_pFontLine, e.nameText, dmgX - gapPx - wName, y, colName, aShd);
            }
        }
    }

    // ------------------------------------------------------------------------
    // MODURI.RO Dark OLED Settings Menu (/dmginf & /mods -> More settings)
    // ------------------------------------------------------------------------
    bool              g_menuOpen       = false;
    ID3DXFont*        g_pMenuFont      = nullptr;
    ID3DXFont*        g_pMenuTitleFont = nullptr;
    ID3DXFont*        g_pMenuSmallFont = nullptr;
    IDirect3DDevice9* g_menuFontDev    = nullptr;
    int               g_curMenuFontH   = 0;
    bool              g_menuDragging   = false;
    float             g_menuDragOffX   = 0.0f;
    float             g_menuDragOffY   = 0.0f;
    float             g_menuWinX       = -1.0f;
    float             g_menuWinY       = -1.0f;
    DWORD             g_menuOpenTick   = 0;
    bool              g_menuPrevLmb    = true;
    std::string       g_toastText;
    DWORD             g_toastTick      = 0;
    int               g_activeSlider   = 0;

    void ShowToast(const char* text)
    {
        g_toastText = text ? text : "";
        g_toastTick = GetTickCount();
    }

    void ReleaseMenuFonts()
    {
        if (g_pMenuFont)      { g_pMenuFont->Release();      g_pMenuFont      = nullptr; }
        if (g_pMenuTitleFont) { g_pMenuTitleFont->Release(); g_pMenuTitleFont = nullptr; }
        if (g_pMenuSmallFont) { g_pMenuSmallFont->Release(); g_pMenuSmallFont = nullptr; }
        g_menuFontDev  = nullptr;
        g_curMenuFontH = 0;
    }

    void EnsureMenuFonts(IDirect3DDevice9* pDev, float uiScale)
    {
        const int mainH  = std::clamp(static_cast<int>(21.0f * uiScale + 0.5f), 13, 70);
        const int titleH = std::clamp(static_cast<int>(24.0f * uiScale + 0.5f), 15, 80);
        const int smallH = std::clamp(static_cast<int>(17.0f * uiScale + 0.5f), 11, 60);
        if (g_pMenuFont && g_pMenuTitleFont && g_pMenuSmallFont && g_menuFontDev == pDev && g_curMenuFontH == mainH)
            return;
        ReleaseMenuFonts();
        g_menuFontDev  = pDev;
        g_curMenuFontH = mainH;
        const char* face = g_interReg ? "Inter" : "Segoe UI";
        auto mk = [&](int h, UINT w, ID3DXFont** out) {
            D3DXCreateFontA(pDev, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, out);
            if (!*out)
                D3DXCreateFontA(pDev, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", out);
        };
        mk(mainH,  FW_NORMAL,   &g_pMenuFont);
        mk(titleH, FW_SEMIBOLD, &g_pMenuTitleFont);
        mk(smallH, FW_NORMAL,   &g_pMenuSmallFont);
    }

    void CloseSettingsMenu()
    {
        if (!g_menuOpen) return;
        g_menuOpen     = false;
        g_menuDragging = false;
        g_activeSlider = 0;
        SampUtils::ToggleCursor(false);
        SampUtils::FreezeGameControls(false);
        ReleaseMenuFonts();
    }

    void OpenSettingsMenu(float x = -1.0f, float y = -1.0f)
    {
        ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::DamageInformer);
        if (x >= 0.0f && y >= 0.0f)
        {
            g_menuWinX = x;
            g_menuWinY = y;
        }
        g_menuOpen     = true;
        g_menuOpenTick = GetTickCount();
        g_menuPrevLmb  = true; // Swallow the click that opened us from another /mods tab!
        g_activeSlider = 0;
        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
    }

    void DrawModIconByType(IDirect3DDevice9* pDevice, int iconType, float cx, float cy, DWORD col)
    {
        if (iconType == 0)       MenuIcons::DrawIconHUD(pDevice, cx, cy, col);
        else if (iconType == 1)  MenuIcons::DrawIconGauge(pDevice, cx, cy, col);
        else if (iconType == 2)  MenuIcons::DrawIconMap(pDevice, cx, cy, col);
        else if (iconType == 3)  MenuIcons::DrawIconCrosshair(pDevice, cx, cy, col);
        else if (iconType == 4)  MenuIcons::DrawIconRadar(pDevice, cx, cy, col);
        else if (iconType == 5)  MenuIcons::DrawIconDialogs(pDevice, cx, cy, col);
        else if (iconType == 6)  MenuIcons::DrawIconGrass(pDevice, cx, cy, col);
        else if (iconType == 7)  MenuIcons::DrawIconFixes(pDevice, cx, cy, col);
        else if (iconType == 8)  MenuIcons::DrawIconModManager(pDevice, cx, cy, col);
        else if (iconType == 9)  MenuIcons::DrawIconNeon(pDevice, cx, cy, col);
        else if (iconType == 10) MenuIcons::DrawIconBorderless(pDevice, cx, cy, col);
    }

    bool DrawMenuToggle(IDirect3DDevice9* pDev, ID3DXFont* font, const char* label, bool val,
                        float x, float y, float w, float h,
                        float mx, float my, bool down, bool clicked, float sc)
    {
        const bool hov = (mx >= x && mx <= x + w && my >= y && my <= y + h);
        const DWORD bg  = (hov && down) ? 0xFF1A1A26 : (hov ? 0xFF15151F : 0xFF050509);
        const DWORD bor = hov ? 0xFF34364A : 0xFF23232F;
        DrawUtils::DrawRoundedRect(pDev, x, y, w, h, 3.0f * sc, bg);
        DrawUtils::DrawRoundedBorder(pDev, x, y, w, h, 3.0f * sc, 1.0f * sc, bor);
        if (font)
        {
            RECT rc = { static_cast<LONG>(x + 12.0f * sc), static_cast<LONG>(y), static_cast<LONG>(x + w - 58.0f * sc), static_cast<LONG>(y + h) };
            font->DrawTextA(nullptr, label, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hov ? 0xFFE8E8F0 : 0xFFC5CBDA);
        }
        const float swW = 36.0f * sc, swH = 18.0f * sc;
        const float swX = x + w - swW - 12.0f * sc, swY = y + (h - swH) * 0.5f;
        DrawUtils::DrawRoundedRect(pDev, swX, swY, swW, swH, swH * 0.5f, val ? 0xFF8B5CF6 : 0xFF1C1C28);
        DrawUtils::DrawRoundedBorder(pDev, swX, swY, swW, swH, swH * 0.5f, 1.0f * sc, val ? 0xFFA78BFA : 0xFF2F2F42);
        const float knobD = swH - 4.0f * sc;
        const float knobX = val ? (swX + swW - knobD - 2.0f * sc) : (swX + 2.0f * sc);
        DrawUtils::DrawRoundedRect(pDev, knobX, swY + 2.0f * sc, knobD, knobD, knobD * 0.5f, 0xFFE8E8F0);
        return hov && clicked;
    }

    bool DrawMenuButton(IDirect3DDevice9* pDev, ID3DXFont* font, const char* label,
                        float x, float y, float w, float h,
                        float mx, float my, bool down, bool clicked, float sc, bool dangerHover = false)
    {
        const bool hov = (mx >= x && mx <= x + w && my >= y && my <= y + h);
        const DWORD bg  = (hov && down) ? 0xFF1A1A26 : (hov ? (dangerHover ? 0xFF281318 : 0xFF15151F) : 0xFF050509);
        const DWORD bor = hov ? (dangerHover ? 0xFFEF4444 : 0xFF8B5CF6) : 0xFF23232F;
        DrawUtils::DrawRoundedRect(pDev, x, y, w, h, 3.0f * sc, bg);
        DrawUtils::DrawRoundedBorder(pDev, x, y, w, h, 3.0f * sc, 1.0f * sc, bor);
        if (font)
        {
            RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            font->DrawTextA(nullptr, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                            hov ? (dangerHover ? 0xFFFCA5A5 : 0xFFE8E8F0) : 0xFFC5CBDA);
        }
        return hov && clicked;
    }

    bool DrawMenuSlider(IDirect3DDevice9* pDev, ID3DXFont* font, ID3DXFont* smallFont,
                        int sliderId, const char* label, float& ioVal, float minV, float maxV, const char* valText,
                        float x, float y, float w, float h,
                        float mx, float my, bool down, bool clicked, float sc)
    {
        const float labelW = 120.0f * sc;
        const float trX = x + labelW;
        const float trW = (std::max)(40.0f * sc, w - labelW);
        const bool hov = (mx >= trX && mx <= trX + trW && my >= y && my <= y + h);

        if (clicked && hov) g_activeSlider = sliderId;
        if (!down && g_activeSlider == sliderId) g_activeSlider = 0;

        bool changed = false;
        if (g_activeSlider == sliderId && down)
        {
            const float rel = std::clamp((mx - trX) / trW, 0.0f, 1.0f);
            const float nv = minV + rel * (maxV - minV);
            if (fabsf(nv - ioVal) > 0.0001f) { ioVal = nv; changed = true; }
        }

        if (font)
        {
            RECT rcL = { static_cast<LONG>(x + 2.0f * sc), static_cast<LONG>(y), static_cast<LONG>(trX - 6.0f * sc), static_cast<LONG>(y + h) };
            font->DrawTextA(nullptr, label, -1, &rcL, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFC5CBDA);
        }

        const float pct = std::clamp((ioVal - minV) / (std::max)(0.0001f, maxV - minV), 0.0f, 1.0f);
        const bool active = (g_activeSlider == sliderId);
        DrawUtils::DrawRoundedRect(pDev, trX, y, trW, h, 3.0f * sc, 0xFF050509);
        DrawUtils::DrawRoundedBorder(pDev, trX, y, trW, h, 3.0f * sc, 1.0f * sc, (hov || active) ? 0xFF8B5CF6 : 0xFF23232F);

        const float fillW = trW * pct;
        if (fillW > 2.0f)
            DrawUtils::DrawRoundedRect(pDev, trX + 1.0f, y + 1.0f, fillW - 2.0f, h - 2.0f, 2.0f * sc, 0x458B5CF6);

        const float thumbW = 34.0f * sc;
        const float thumbX = trX + pct * (trW - thumbW);
        DrawUtils::DrawRoundedRect(pDev, thumbX, y + 2.0f * sc, thumbW, h - 4.0f * sc, 2.0f * sc, active ? 0xFF8B5CF6 : 0xFF3B3B5E);

        if (smallFont)
        {
            RECT rcV = { static_cast<LONG>(trX), static_cast<LONG>(y), static_cast<LONG>(trX + trW), static_cast<LONG>(y + h) };
            smallFont->DrawTextA(nullptr, valText, -1, &rcV, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFE8E8F0);
        }
        return changed;
    }

    void RenderSettingsMenu(IDirect3DDevice9* pDev, const D3DVIEWPORT9& vp, DWORD now)
    {
        const float screenW = static_cast<float>(vp.Width);
        const float screenH = static_cast<float>(vp.Height);
        const float uiScale = std::clamp(screenH / 1080.0f, 0.65f, 3.5f);

        // Render bottom toast even if menu just closed
        if (!g_toastText.empty() && (now - g_toastTick) < 1000u)
        {
            EnsureMenuFonts(pDev, uiScale);
            if (g_pMenuSmallFont)
            {
                RECT rcCalc = {};
                g_pMenuSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
                const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
                const float toastW = (std::max)(120.0f * uiScale, textW + 36.0f * uiScale);
                const float toastH = 34.0f * uiScale;
                const float toastX = (screenW - toastW) * 0.5f;
                const float toastY = screenH - 60.0f * uiScale;
                DrawUtils::DrawRoundedRect(pDev, toastX, toastY, toastW, toastH, 4.0f * uiScale, 0xFF15151F);
                DrawUtils::DrawRoundedBorder(pDev, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, 0xFF8B5CF6);
                RECT rcT = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
                g_pMenuSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcT, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFE8E8F0);
            }
        }

        if (!g_menuOpen) return;

        if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_menuOpenTick > 220u))
        {
            CloseSettingsMenu();
            return;
        }
        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        EnsureMenuFonts(pDev, uiScale);

        POINT pt = {};
        GetCursorPos(&pt);
        HWND hWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (!hWnd) hWnd = GetActiveWindow();
        if (hWnd) ScreenToClient(hWnd, &pt);
        const float mouseX = static_cast<float>(pt.x);
        const float mouseY = static_cast<float>(pt.y);

        const bool lmbDown     = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool lmbClicked  = lmbDown && !g_menuPrevLmb && (now - g_menuOpenTick > 160u);
        const bool lmbReleased = !lmbDown && g_menuPrevLmb;
        g_menuPrevLmb = lmbDown;

        static int   s_resizingEdge = 0;
        static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
        bool  railCollapsed = ModuriNav::IsRailCollapsed();
        float colFactor     = ModuriNav::GetColWidthFactor();
        const float padX     = 14.0f * uiScale;
        const float splitGap = 14.0f * uiScale;
        const float colGap   = 12.0f * uiScale;
        const float baseColW = 314.0f;
        float railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
        float colW  = baseColW * colFactor * uiScale;
        float rightAreaOffX = padX + railW + splitGap * 2.0f;
        float rightAreaW    = colW * 2.0f + colGap;
        float winW          = rightAreaOffX + rightAreaW + padX;
        const float btnH    = 42.0f * uiScale;
        const float gap     = 9.0f * uiScale;
        const float titleH  = 48.0f * uiScale;

        const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::DamageInformer, 6);
        const float winH  = titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

        if (g_menuWinX < 0.0f || g_menuWinY < 0.0f || g_menuWinX > screenW - 80.0f || g_menuWinY > screenH - 80.0f)
        {
            g_menuWinX = (screenW - winW) * 0.5f;
            g_menuWinY = (screenH - winH) * 0.5f;
        }

        bool resizeHover = false;
        ModuriNav::UpdateWindowResize(
            mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, false,
            padX, splitGap, colGap, baseColW, titleH, uiScale,
            g_menuWinX, g_menuWinY, winW, winH,
            railCollapsed, colFactor,
            s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
            resizeHover);
        if (s_resizingEdge != 0)
        {
            railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
            colW  = baseColW * colFactor * uiScale;
            rightAreaOffX = padX + railW + splitGap * 2.0f;
            rightAreaW    = colW * 2.0f + colGap;
            winW          = rightAreaOffX + rightAreaW + padX;
        }

        const float closeAreaW = 42.0f * uiScale;
        const bool inTitleBar = (mouseX >= g_menuWinX && mouseX <= g_menuWinX + winW - closeAreaW &&
                                 mouseY >= g_menuWinY && mouseY <= g_menuWinY + titleH);
        if (lmbClicked && inTitleBar && s_resizingEdge == 0)
        {
            g_menuDragging = true;
            g_menuDragOffX = mouseX - g_menuWinX;
            g_menuDragOffY = mouseY - g_menuWinY;
        }
        if (lmbReleased) g_menuDragging = false;
        if (g_menuDragging && lmbDown)
        {
            g_menuWinX = mouseX - g_menuDragOffX;
            g_menuWinY = mouseY - g_menuDragOffY;
        }
        g_menuWinX = std::clamp(g_menuWinX, 4.0f, (std::max)(4.0f, screenW - winW - 4.0f));
        g_menuWinY = std::clamp(g_menuWinY, 4.0f, (std::max)(4.0f, screenH - winH - 4.0f));

        const float winX = g_menuWinX;
        const float winY = g_menuWinY;
        const bool uiClicked = lmbClicked && !g_menuDragging && (s_resizingEdge == 0);
        const bool uiDown    = lmbDown && !g_menuDragging && (s_resizingEdge == 0);

        // Window frame (MODURI.RO Dark OLED)
        DrawUtils::DrawRoundedRect(pDev, winX + 4.0f * uiScale, winY + 6.0f * uiScale, winW, winH, 6.0f * uiScale, D3DCOLOR_ARGB(120, 0, 0, 0));
        DrawUtils::DrawRoundedRect(pDev, winX, winY, winW, winH, 6.0f * uiScale, 0xFF0B0B12);
        DrawUtils::DrawRoundedBorder(pDev, winX, winY, winW, winH, 6.0f * uiScale, 1.0f * uiScale, 0xFF23232F);
        DrawUtils::DrawFilledBox(pDev, winX + 4.0f * uiScale, winY, winW - 8.0f * uiScale, 2.0f * uiScale, 0xFF8B5CF6);

        if (g_pMenuTitleFont)
        {
            RECT rcT = { static_cast<LONG>(winX + 16.0f * uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
            g_pMenuTitleFont->DrawTextA(nullptr, "Settings - Damage Informer", -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFE8E8F0);
        }

        const float closeAreaX = winX + winW - closeAreaW;
        const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
        DrawUtils::DrawIconCross(pDev, closeAreaX + closeAreaW * 0.5f, winY + titleH * 0.5f, 6.0f * uiScale, 1.8f * uiScale, closeHover ? 0xFFFFFFFF : 0xFF9A9AB0);
        if (closeHover && uiClicked)
        {
            CloseSettingsMenu();
            return;
        }

        DrawUtils::DrawFilledBox(pDev, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, 0xFF23232F);
        const float sepX = winX + padX + railW + splitGap;
        DrawUtils::DrawFilledBox(pDev, sepX, winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, 0xFF23232F);

        const float secLabelY = winY + titleH + 8.0f * uiScale;
        const float rowsTopY  = secLabelY + 22.0f * uiScale;
        const float rx        = winX + padX;
        const float col1X     = winX + rightAreaOffX;
        const float col2X     = col1X + colW + colGap;

        bool railToggled = false, railBtnHovered = false;
        ModuriNav::DrawRailHeader(pDev, g_pMenuSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, uiScale, railToggled, railBtnHovered);

        if (g_pMenuSmallFont)
        {
            RECT rc1 = { static_cast<LONG>(col1X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
            g_pMenuSmallFont->DrawTextA(nullptr, "DISPLAY", -1, &rc1, DT_LEFT | DT_VCENTER | DT_SINGLELINE, 0xFF9A9AB0);
            RECT rc2 = { static_cast<LONG>(col2X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
            g_pMenuSmallFont->DrawTextA(nullptr, "APPEARANCE & SOUND", -1, &rc2, DT_LEFT | DT_VCENTER | DT_SINGLELINE, 0xFF9A9AB0);
        }

        const char* hoveredRailTip = (!g_menuDragging && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredRailTipCy = secLabelY + 9.0f * uiScale;

        if (ModuriNav::DrawLeftRail(
                pDev, g_pMenuFont, g_pMenuSmallFont, ModuriNav::ModuriTab::DamageInformer,
                rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
                mouseX, mouseY, uiDown, uiClicked, uiScale,
                DrawModIconByType, CloseSettingsMenu, g_menuWinX, g_menuWinY,
                hoveredRailTip, hoveredRailTipCy))
        {
            return;
        }

        // Column 1: Toggles + Test Preview
        float c1y = rowsTopY;
        if (DrawMenuToggle(pDev, g_pMenuFont, "Damage Informer", g_bEnabled, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_bEnabled = !g_bEnabled; SaveConfig(); ShowToast("Saved");
        }
        c1y += btnH + gap;
        if (DrawMenuToggle(pDev, g_pMenuFont, "Show Damage Dealt", g_bShowGive, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_bShowGive = !g_bShowGive; SaveConfig(); ShowToast("Saved");
        }
        c1y += btnH + gap;
        if (DrawMenuToggle(pDev, g_pMenuFont, "Show Damage Taken", g_bShowTake, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_bShowTake = !g_bShowTake; SaveConfig(); ShowToast("Saved");
        }
        c1y += btnH + gap;
        if (DrawMenuToggle(pDev, g_pMenuFont, "Crosshair Hitmarker", g_bHitmarker, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_bHitmarker = !g_bHitmarker; SaveConfig(); ShowToast("Saved");
        }
        c1y += btnH + gap;
        if (DrawMenuToggle(pDev, g_pMenuFont, "Last Hit Arrow (< >)", g_bTotalArrows, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_bTotalArrows = !g_bTotalArrows; SaveConfig(); ShowToast("Saved");
        }
        c1y += btnH + gap;
        if (DrawMenuButton(pDev, g_pMenuFont, "Test Hit Preview", col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            PushDamageEvent(false, 2, true, "Enemy", "M4", 10.0f);
            PushDamageEvent(true, 1, true, "Player", "Deagle", 46.2f);
            ShowToast("Preview triggered");
        }

        // Column 2: Hit Sound + Sliders
        float c2y = rowsTopY;
        if (DrawMenuToggle(pDev, g_pMenuFont, "Hit Sound (Tick)", g_bHitSound, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_bHitSound = !g_bHitSound;
            SaveConfig();
            if (g_bHitSound) PlayHitTickSound();
            ShowToast("Saved");
        }
        c2y += btnH + gap;

        char vBuf[32];
        float durSec = static_cast<float>(g_nDurationMs) / 1000.0f;
        snprintf(vBuf, sizeof(vBuf), "%.1fs", durSec);
        if (DrawMenuSlider(pDev, g_pMenuFont, g_pMenuSmallFont, 1, "Duration", durSec, 1.5f, 6.0f, vBuf, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_nDurationMs = static_cast<int>(roundf(durSec * 10.0f)) * 100;
            SaveConfig();
        }
        c2y += btnH + gap;

        snprintf(vBuf, sizeof(vBuf), "%.2fx", g_fScale);
        if (DrawMenuSlider(pDev, g_pMenuFont, g_pMenuSmallFont, 2, "Text Scale", g_fScale, 0.70f, 1.60f, vBuf, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            SaveConfig();
        }
        c2y += btnH + gap;

        snprintf(vBuf, sizeof(vBuf), "%.0fpx", g_fOffsetX);
        if (DrawMenuSlider(pDev, g_pMenuFont, g_pMenuSmallFont, 3, "Crosshair Gap", g_fOffsetX, 0.0f, 80.0f, vBuf, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            SaveConfig();
        }
        c2y += btnH + gap;

        snprintf(vBuf, sizeof(vBuf), "%.0fpx", g_fOffsetY);
        if (DrawMenuSlider(pDev, g_pMenuFont, g_pMenuSmallFont, 4, "Vertical Pos", g_fOffsetY, 0.0f, 80.0f, vBuf, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            SaveConfig();
        }
        c2y += btnH + gap;
        char fontBtnLabel[64];
        snprintf(fontBtnLabel, sizeof(fontBtnLabel), "Font: %s", GetFontStyleName(g_nFontStyle));
        if (DrawMenuButton(pDev, g_pMenuFont, fontBtnLabel, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_nFontStyle = (g_nFontStyle + 1) % 6;
            SaveConfig();
            ShowToast(GetFontStyleName(g_nFontStyle));
        }

        // Bottom Action Row: Reset to Defaults | Close
        const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
        if (DrawMenuButton(pDev, g_pMenuFont, "Reset to Defaults", col1X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale, true))
        {
            g_bEnabled = true; g_bShowGive = true; g_bShowTake = true;
            g_bHitSound = false; g_bHitmarker = true; g_bTotalArrows = true; g_nFontStyle = 0;
            g_nDurationMs = 3200; g_fOffsetX = 28.0f; g_fOffsetY = 40.0f; g_fScale = 1.0f;
            SaveConfig();
            ShowToast("Reset!");
        }
        if (DrawMenuButton(pDev, g_pMenuFont, "Close", col2X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            CloseSettingsMenu();
            return;
        }

        // Centered muted footer
        if (g_pMenuSmallFont)
        {
            RECT rcF = { static_cast<LONG>(col1X), static_cast<LONG>(winY + winH - 28.0f * uiScale), static_cast<LONG>(col2X + colW), static_cast<LONG>(winY + winH - 4.0f * uiScale) };
            g_pMenuSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /dmginf  /mods", -1, &rcF, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFF9A9AB0);
        }

        ModuriNav::DrawResizeGripAndTooltip(pDev, g_pMenuSmallFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 10.0f * uiScale, hoveredRailTipCy, uiScale);
        DrawUtils::DrawCursor(pDev, mouseX, mouseY, uiScale);
    }

    IDirect3DStateBlock9* g_pOverlaySB = nullptr;
    IDirect3DDevice9*     g_overlaySbDev = nullptr;
    bool                  g_d3dIsLost = false;

    using ResetFn = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
    ResetFn g_origDeviceReset = nullptr;
    void**  g_hookedVtable = nullptr;

    void ReleaseOverlayStateBlock()
    {
        if (g_pOverlaySB) { g_pOverlaySB->Release(); g_pOverlaySB = nullptr; }
        g_overlaySbDev = nullptr;
    }

    void __cdecl OnD3D9Lost();
    void __cdecl OnD3D9Reset();

    HRESULT WINAPI Hook_DeviceReset(IDirect3DDevice9* pDev, D3DPRESENT_PARAMETERS* pPP)
    {
        if (!g_d3dIsLost)
            OnD3D9Lost();
        HRESULT hr = g_origDeviceReset ? g_origDeviceReset(pDev, pPP) : D3DERR_INVALIDCALL;
        if (SUCCEEDED(hr) && g_d3dIsLost)
            OnD3D9Reset();
        return hr;
    }

    void EnsureDeviceResetHook(IDirect3DDevice9* pDev)
    {
        if (!pDev || g_origDeviceReset) return;
        void** vtbl = *reinterpret_cast<void***>(pDev);
        if (!vtbl || !IsLikelyUserPtr(vtbl)) return;
        DWORD oldProt = 0;
        if (VirtualProtect(&vtbl[16], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt))
        {
            g_origDeviceReset = reinterpret_cast<ResetFn>(vtbl[16]);
            vtbl[16] = reinterpret_cast<void*>(&Hook_DeviceReset);
            g_hookedVtable = vtbl;
            VirtualProtect(&vtbl[16], sizeof(void*), oldProt, &oldProt);
        }
    }

    void RenderOverlay()
    {
        if (*reinterpret_cast<const uint8_t*>(0x00BA67A4) != 0) return;

        const DWORD now = GetTickCount();
        const float dt = (g_lastRenderTick == 0)
            ? 0.016f
            : std::clamp(static_cast<float>(now - g_lastRenderTick) * 0.001f, 0.001f, 0.05f);
        g_lastRenderTick = now;

        const bool hasToast = (!g_toastText.empty() && (now - g_toastTick) < 1000u);
        const bool anyDamage = g_bEnabled && (
            (g_bHitmarker && g_lastHitmarkerTick != 0 && (now - g_lastHitmarkerTick) < 160u) ||
            (g_giveSide.lastHitTick != 0) ||
            (g_takeSide.lastHitTick != 0));
        if (!anyDamage && !g_menuOpen && !hasToast) return;

        __try {
            IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
            if (!pDev || !IsLikelyUserPtr(pDev)) return;
            EnsureDeviceResetHook(pDev);

            D3DVIEWPORT9 vp = {};
            if (FAILED(pDev->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240) return;
            HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
            if ((hGameWnd && IsIconic(hGameWnd)) || pDev->TestCooperativeLevel() != D3D_OK) return;

            if (anyDamage)
                EnsureFont(pDev, (static_cast<float>(vp.Height) / 1080.0f) * g_fScale);
            if (g_menuOpen || hasToast)
                EnsureMenuFonts(pDev, std::clamp(static_cast<float>(vp.Height) / 1080.0f, 0.65f, 3.5f));

            IDirect3DStateBlock9* pOverlaySB = nullptr;
            if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &pOverlaySB)) || !pOverlaySB)
                return;

            D3DMATRIX matWorld{}, matView{}, matProj{};
            pDev->GetTransform(D3DTS_WORLD, &matWorld);
            pDev->GetTransform(D3DTS_VIEW, &matView);
            pDev->GetTransform(D3DTS_PROJECTION, &matProj);

            DrawUtils::Setup2DRenderState(pDev);

            if (anyDamage)
            {
                const float uiScale = (static_cast<float>(vp.Height) / 1080.0f) * g_fScale;
                EnsureFont(pDev, uiScale);
                if (g_pFontBig && g_pFontLine)
                {
                    float chMultX = *reinterpret_cast<const float*>(0x00B6EC14);
                    float chMultY = *reinterpret_cast<const float*>(0x00B6EC10);
                    if (!(chMultX >= 0.35f && chMultX <= 0.65f)) chMultX = 0.53f;
                    if (!(chMultY >= 0.25f && chMultY <= 0.65f)) chMultY = 0.40f;

                    const float cx = static_cast<float>(vp.Width)  * chMultX;
                    const float cy = static_cast<float>(vp.Height) * chMultY;

                    if (g_bHitmarker && g_lastHitmarkerTick != 0 && (now - g_lastHitmarkerTick) < 160u)
                    {
                        const float t = 1.0f - static_cast<float>(now - g_lastHitmarkerTick) / 160.0f;
                        const uint8_t a = static_cast<uint8_t>(std::clamp(t * 230.0f, 0.0f, 230.0f));
                        const D3DCOLOR col = D3DCOLOR_ARGB(a, 248, 250, 252);
                        const float g0 = 5.0f * uiScale;
                        const float g1 = 10.5f * uiScale;
                        DrawLine2D(pDev, cx - g1, cy - g1, cx - g0, cy - g0, col);
                        DrawLine2D(pDev, cx + g0, cy - g0, cx + g1, cy - g1, col);
                        DrawLine2D(pDev, cx - g1, cy + g1, cx - g0, cy + g0, col);
                        DrawLine2D(pDev, cx + g0, cy + g0, cx + g1, cy + g1, col);
                    }

                    const float sideGap = (26.0f + g_fOffsetX) * uiScale;
                    const float topY    = cy - (28.0f - g_fOffsetY * 0.25f) * uiScale;
                    const float lerpK   = 1.0f - expf(-20.0f * dt);

                    RenderSideColumn(g_takeSide, false, cx - sideGap, topY, uiScale, now, lerpK);
                    RenderSideColumn(g_giveSide, true,  cx + sideGap, topY, uiScale, now, lerpK);
                }
            }

            if (g_menuOpen || hasToast)
                RenderSettingsMenu(pDev, vp, now);

            pOverlaySB->Apply();
            pOverlaySB->Release();
            pDev->SetTransform(D3DTS_WORLD, &matWorld);
            pDev->SetTransform(D3DTS_VIEW, &matView);
            pDev->SetTransform(D3DTS_PROJECTION, &matProj);
            pDev->SetViewport(&vp);
            InvalidateRwCache();
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    void __cdecl Hook_DrawAfterFade()
    {
        if (g_origDrawAfterFade)
            reinterpret_cast<void(__cdecl*)()>(g_origDrawAfterFade)();
        ModuriWelcome::Update(g_iniPath);
        RenderOverlay();
    }

    void __cdecl OnD3D9Lost()
    {
        if (g_d3dIsLost) return;
        g_d3dIsLost = true;
        ReleaseOverlayStateBlock();
        if (g_pFontBig)       g_pFontBig->OnLostDevice();
        if (g_pFontLine)      g_pFontLine->OnLostDevice();
        if (g_pMenuFont)      g_pMenuFont->OnLostDevice();
        if (g_pMenuTitleFont) g_pMenuTitleFont->OnLostDevice();
        if (g_pMenuSmallFont) g_pMenuSmallFont->OnLostDevice();
    }

    void __cdecl OnD3D9Reset()
    {
        if (!g_d3dIsLost) return;
        g_d3dIsLost = false;
        if (g_pFontBig)       g_pFontBig->OnResetDevice();
        if (g_pFontLine)      g_pFontLine->OnResetDevice();
        if (g_pMenuFont)      g_pMenuFont->OnResetDevice();
        if (g_pMenuTitleFont) g_pMenuTitleFont->OnResetDevice();
        if (g_pMenuSmallFont) g_pMenuSmallFont->OnResetDevice();
    }

    // ------------------------------------------------------------------------
    // Hook Helpers & /dmginf Chat Command
    // ------------------------------------------------------------------------
    bool PatchRel32Call(void* callSite, void* newTarget, void** outOrig)
    {
        uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
        if (p[0] != 0xE8) return false;
        DWORD oldProt = 0;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        int32_t oldDisp = *reinterpret_cast<int32_t*>(p + 1);
        if (outOrig) *outOrig = p + 5 + oldDisp;
        *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        VirtualProtect(p, 5, oldProt, &oldProt);
        return true;
    }

    bool InstallJumpHook(void* targetAddr, void* detourAddr, void** outOrig, size_t copyLen)
    {
        uint8_t* target = reinterpret_cast<uint8_t*>(targetAddr);
        DWORD oldProt = 0;
        if (!VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        if (target[0] == 0xE9)
        {
            uint8_t* prev = target + 5 + *reinterpret_cast<int32_t*>(target + 1);
            uint8_t* tramp = reinterpret_cast<uint8_t*>(VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            if (!tramp) { VirtualProtect(target, 16, oldProt, &oldProt); return false; }
            tramp[0] = 0xE9;
            *reinterpret_cast<int32_t*>(tramp + 1) = static_cast<int32_t>(prev - (tramp + 5));
            DWORD trampProt = 0;
            if (!VirtualProtect(tramp, 16, PAGE_EXECUTE_READ, &trampProt))
            {
                VirtualFree(tramp, 0, MEM_RELEASE);
                VirtualProtect(target, 16, oldProt, &oldProt);
                return false;
            }
            FlushInstructionCache(GetCurrentProcess(), tramp, 5);
            *outOrig = tramp;
            *reinterpret_cast<int32_t*>(target + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
            FlushInstructionCache(GetCurrentProcess(), target, 5);
            VirtualProtect(target, 16, oldProt, &oldProt);
            return true;
        }
        uint8_t* tramp = reinterpret_cast<uint8_t*>(VirtualAlloc(nullptr, copyLen + 16, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!tramp) { VirtualProtect(target, 16, oldProt, &oldProt); return false; }
        memcpy(tramp, target, copyLen);
        tramp[copyLen] = 0xE9;
        *reinterpret_cast<int32_t*>(tramp + copyLen + 1) = static_cast<int32_t>((target + copyLen) - (tramp + copyLen + 5));
        DWORD trampProt = 0;
        if (!VirtualProtect(tramp, copyLen + 16, PAGE_EXECUTE_READ, &trampProt))
        {
            VirtualFree(tramp, 0, MEM_RELEASE);
            VirtualProtect(target, 16, oldProt, &oldProt);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), tramp, copyLen + 5);
        *outOrig = tramp;
        target[0] = 0xE9;
        *reinterpret_cast<int32_t*>(target + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
        for (size_t i = 5; i < copyLen; ++i) target[i] = 0x90;
        FlushInstructionCache(GetCurrentProcess(), target, copyLen);
        VirtualProtect(target, 16, oldProt, &oldProt);
        return true;
    }

    void PrintChat(const char* text)
    {
        SampUtils::AddChatMessage(text, 0xFFE8E8F0);
    }

    void __cdecl Cmd_DmgInf(const char*)
    {
        if (g_menuOpen)
            CloseSettingsMenu();
        else
            OpenSettingsMenu();
    }

    DWORD WINAPI InitThread(LPVOID)
    {
        HMODULE hSamp = nullptr;
        for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
        {
            hSamp = GetModuleHandleA("samp.dll");
            if (hSamp) break;
            Sleep(50);
        }
        if (!hSamp || g_bShuttingDown) return 0;

        Sleep(250);
        if (g_bShuttingDown) return 0;

        g_sampBase = reinterpret_cast<uint8_t*>(hSamp);
        g_sampVer  = SampUtils::GetSampVersion();

        // Hook rendering and all 13 RenderWare D3D9 Lost/Reset sites immediately (works on all SA-MP versions)
        PatchRel32Call(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origDrawAfterFade);
        ModuriD3D9Reset::Install(&OnD3D9Lost, &OnD3D9Reset);

        // Wait until SA-MP CInput is ready (meaning samp.dll has finished installing all its own
        // game hooks) before chaining DoBulletImpact & ComputeDamageResponse so samp.dll never
        // overwrites our hooks!
        if (g_sampVer != SampVersion::Unknown)
        {
            for (int i = 0; i < 120 && !g_bShuttingDown; ++i)
            {
                if (SampUtils::RegisterChatCommand("dmginf", &Cmd_DmgInf))
                    break;
                Sleep(100);
            }
        }

        if (!g_bShuttingDown)
        {
            InstallJumpHook(reinterpret_cast<void*>(0x0073B550), &Hook_CWeapon_DoBulletImpact, &g_origDoBulletImpact, 7);
            InstallJumpHook(reinterpret_cast<void*>(0x004B5AC0), &Hook_ComputeDamageResponse,  &g_origComputeDmgResp, 6);
        }
        return 0;
    }
}

extern "C" __declspec(dllexport) void Moduri_OpenDamageInformerSettings(float x, float y)
{
    OpenSettingsMenu(x, y);
}

extern "C" __declspec(dllexport) bool Moduri_IsDamageInformerSettingsOpen()
{
    return g_menuOpen;
}

extern "C" __declspec(dllexport) void Moduri_CloseDamageInformerSettings()
{
    CloseSettingsMenu();
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hMod;
        DisableThreadLibraryCalls(hMod);
        // Pin DLL in memory so ModLoader's gta3.std.asi FreeLibrary on shutdown
        // can NEVER unmap our code while InitThread or GTA hooks are still alive.
        HMODULE hPin = nullptr;
        GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCSTR>(&DllMain),
            &hPin);
        InitPaths();
        LoadConfig();
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        ModuriD3D9Reset::Disable();
        ReleaseOverlayStateBlock();
        ReleaseFonts();
        if (g_hInitThread) { CloseHandle(g_hInitThread); g_hInitThread = nullptr; }
    }
    return TRUE;
}
