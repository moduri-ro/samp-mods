#include "PetBridge.h"
#include "Config.h"
#include "SampUtils.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr int kMaxAccessories = 10;

#pragma pack(push, 1)
    struct SampVector
    {
        float x, y, z;
    };

    struct SampAccessory
    {
        int32_t    model;
        int32_t    bone;
        SampVector offset;
        SampVector rotation;
        SampVector scale;
        uint32_t   color1;
        uint32_t   color2;
    };
#pragma pack(pop)

    static_assert(sizeof(SampAccessory) == 52, "SampAccessory size mismatch");

    struct SampOffsets
    {
        uintptr_t netGame;
        uintptr_t getPlayerPool;
        uintptr_t getLocalPlayer;
        uintptr_t getPed;
        uintptr_t addAccessory;
    };

    bool GetSampOffsets(SampVersion ver, SampOffsets& out)
    {
        switch (ver)
        {
        case SampVersion::R1:
            out = { 0x21A0F8u, 0x1160u, 0x1A30u, 0x2D60u, 0xAB3E0u };
            return true;
        case SampVersion::R3:
            out = { 0x26E8DCu, 0x1160u, 0x1A30u, 0x2D50u, 0xB0280u };
            return true;
        case SampVersion::R5:
            out = { 0x26EB94u, 0x1170u, 0x1A40u, 0x2D70u, 0xB0B10u };
            return true;
        case SampVersion::DL:
            out = { 0x2ACA24u, 0x1170u, 0x1A80u, 0x2DA0u, 0xB0710u };
            return true;
        default:
            return false;
        }
    }

    bool IsUserPtr(const void* p)
    {
        uintptr_t v = reinterpret_cast<uintptr_t>(p);
        return (v >= 0x00010000u && v < 0xFFFE0000u);
    }

    uint64_t MakeKey(int skinId, int modelId)
    {
        return (static_cast<uint64_t>(static_cast<uint32_t>(skinId)) << 32) |
               static_cast<uint32_t>(modelId);
    }

    std::unordered_map<uint64_t, PetTransform> g_savedMap;
    bool g_positionsLoaded = false;

    struct SlotTracker
    {
        bool          valid         = false;
        bool          overrideApplied = false;
        int           modelId       = 0;
        int           lastSkinId    = -1;
        SampAccessory serverDefault = {};
        SampAccessory lastApplied   = {};
    };

    SlotTracker g_slotTrackers[kMaxAccessories] = {};
    bool        g_isEditing = false;

    bool NearlyEqual(float a, float b, float eps = 0.0005f)
    {
        return fabsf(a - b) <= eps;
    }

    bool TransformMatches(const SampAccessory& acc, const PetTransform& tx)
    {
        return NearlyEqual(acc.offset.x, tx.offX) &&
               NearlyEqual(acc.offset.y, tx.offY) &&
               NearlyEqual(acc.offset.z, tx.offZ) &&
               NearlyEqual(acc.rotation.x, tx.rotX) &&
               NearlyEqual(acc.rotation.y, tx.rotY) &&
               NearlyEqual(acc.rotation.z, tx.rotZ) &&
               NearlyEqual(acc.scale.x, tx.scaleX) &&
               NearlyEqual(acc.scale.y, tx.scaleY) &&
               NearlyEqual(acc.scale.z, tx.scaleZ);
    }

    bool AccessoryMatches(const SampAccessory& a, const SampAccessory& b)
    {
        return a.model == b.model && a.bone == b.bone &&
               NearlyEqual(a.offset.x, b.offset.x) &&
               NearlyEqual(a.offset.y, b.offset.y) &&
               NearlyEqual(a.offset.z, b.offset.z) &&
               NearlyEqual(a.rotation.x, b.rotation.x) &&
               NearlyEqual(a.rotation.y, b.rotation.y) &&
               NearlyEqual(a.rotation.z, b.rotation.z) &&
               NearlyEqual(a.scale.x, b.scale.x) &&
               NearlyEqual(a.scale.y, b.scale.y) &&
               NearlyEqual(a.scale.z, b.scale.z);
    }

    PetTransform FromAccessory(const SampAccessory& acc)
    {
        PetTransform tx;
        tx.offX = acc.offset.x;
        tx.offY = acc.offset.y;
        tx.offZ = acc.offset.z;
        tx.rotX = acc.rotation.x;
        tx.rotY = acc.rotation.y;
        tx.rotZ = acc.rotation.z;
        tx.scaleX = acc.scale.x;
        tx.scaleY = acc.scale.y;
        tx.scaleZ = acc.scale.z;
        return tx;
    }

    SampAccessory ApplyTransform(const SampAccessory& base, const PetTransform& tx)
    {
        SampAccessory out = base;
        out.offset   = { tx.offX, tx.offY, tx.offZ };
        out.rotation = { tx.rotX, tx.rotY, tx.rotZ };
        out.scale    = { tx.scaleX, tx.scaleY, tx.scaleZ };
        return out;
    }

    void* GetLocalSampPedSafe(uintptr_t& outAddAccessoryAddr, int& outSkinId)
    {
        outAddAccessoryAddr = 0;
        outSkinId = -1;

        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp)
            return nullptr;

        SampOffsets off{};
        if (!GetSampOffsets(SampUtils::GetSampVersion(), off))
            return nullptr;

        __try
        {
            uint8_t* localGtaPed = *reinterpret_cast<uint8_t**>(0x00B6F5F0);
            if (!localGtaPed || !IsUserPtr(localGtaPed))
                return nullptr;

            outSkinId = static_cast<int>(*reinterpret_cast<const int16_t*>(localGtaPed + 0x22));

            const uintptr_t base = reinterpret_cast<uintptr_t>(hSamp);
            void* netGame = *reinterpret_cast<void**>(base + off.netGame);
            if (!netGame || !IsUserPtr(netGame))
                return nullptr;

            using GetPlayerPoolFn  = void* (__thiscall*)(void*);
            using GetLocalPlayerFn = void* (__thiscall*)(void*);
            using GetPedFn         = void* (__thiscall*)(void*);

            void* playerPool = reinterpret_cast<GetPlayerPoolFn>(base + off.getPlayerPool)(netGame);
            if (!playerPool || !IsUserPtr(playerPool))
                return nullptr;

            void* localPlayer = reinterpret_cast<GetLocalPlayerFn>(base + off.getLocalPlayer)(playerPool);
            if (!localPlayer || !IsUserPtr(localPlayer))
                return nullptr;

            void* sampPed = reinterpret_cast<GetPedFn>(base + off.getPed)(localPlayer);
            if (!sampPed || !IsUserPtr(sampPed))
                return nullptr;

            // Crucial runtime layout verification: sampapi::CPed::m_pGamePed at +0x2A4 must match GTA player ped
            void* linkedGtaPed = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(sampPed) + 0x2A4);
            if (linkedGtaPed != localGtaPed)
                return nullptr;

            outAddAccessoryAddr = base + off.addAccessory;
            return sampPed;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return nullptr;
        }
    }

    bool ReadAccessorySlotsSafe(void* sampPed, int32_t outNotEmpty[kMaxAccessories], SampAccessory outInfo[kMaxAccessories])
    {
        __try
        {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(sampPed);
            memcpy(outNotEmpty, p + 0x4C, sizeof(int32_t) * kMaxAccessories);
            memcpy(outInfo, p + 0x74, sizeof(SampAccessory) * kMaxAccessories);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool CallAddAccessorySafe(void* sampPed, uintptr_t fnAddr, int slot, const SampAccessory* acc)
    {
        if (!sampPed || !fnAddr || !acc || slot < 0 || slot >= kMaxAccessories)
            return false;
        __try
        {
            using AddAccessoryFn = void (__thiscall*)(void*, int, const SampAccessory*);
            reinterpret_cast<AddAccessoryFn>(fnAddr)(sampPed, slot, acc);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    void LoadPositionsFromIni()
    {
        g_savedMap.clear();
        const char* ini = Config::GetPositionsIniPath();
        FILE* f = nullptr;
        if (fopen_s(&f, ini, "rb") != 0 || !f)
            return;

        int curSkin = -1;
        int curModel = 0;
        PetTransform curTx;
        bool inSection = false;

        auto commitSection = [&]() {
            if (inSection && curSkin >= 0 && curModel > 0)
            {
                curTx.scaleX = std::clamp(curTx.scaleX, 0.25f, 3.0f);
                curTx.scaleY = std::clamp(curTx.scaleY, 0.25f, 3.0f);
                curTx.scaleZ = std::clamp(curTx.scaleZ, 0.25f, 3.0f);
                g_savedMap[MakeKey(curSkin, curModel)] = curTx;
            }
        };

        char line[256];
        while (fgets(line, sizeof(line), f))
        {
            // Trim whitespace / CR / LF
            char* s = line;
            while (*s == ' ' || *s == '\t') ++s;
            size_t len = strlen(s);
            while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t'))
                s[--len] = '\0';

            if (len == 0 || s[0] == ';' || s[0] == '#')
                continue;

            if (s[0] == '[')
            {
                commitSection();
                inSection = false;
                curSkin = -1;
                curModel = 0;
                curTx = PetTransform{};
                int sid = -1, mid = 0;
                if (sscanf_s(s, "[Skin%d_%d]", &sid, &mid) == 2 && sid >= 0 && mid > 0)
                {
                    curSkin = sid;
                    curModel = mid;
                    inSection = true;
                }
                continue;
            }

            if (!inSection)
                continue;

            char* eq = strchr(s, '=');
            if (!eq) continue;
            *eq = '\0';
            const char* key = s;
            float val = static_cast<float>(atof(eq + 1));

            if (_stricmp(key, "OffsetX") == 0)      curTx.offX   = val;
            else if (_stricmp(key, "OffsetY") == 0) curTx.offY   = val;
            else if (_stricmp(key, "OffsetZ") == 0) curTx.offZ   = val;
            else if (_stricmp(key, "RotX") == 0)    curTx.rotX   = val;
            else if (_stricmp(key, "RotY") == 0)    curTx.rotY   = val;
            else if (_stricmp(key, "RotZ") == 0)    curTx.rotZ   = val;
            else if (_stricmp(key, "ScaleX") == 0)  curTx.scaleX = val;
            else if (_stricmp(key, "ScaleY") == 0)  curTx.scaleY = val;
            else if (_stricmp(key, "ScaleZ") == 0)  curTx.scaleZ = val;
        }
        commitSection();
        fclose(f);
    }

    bool SaveAllPositionsToIni()
    {
        const char* ini = Config::GetPositionsIniPath();
        FILE* f = nullptr;
        if (fopen_s(&f, ini, "wb") != 0 || !f)
            return false;

        std::vector<uint64_t> keys;
        keys.reserve(g_savedMap.size());
        for (const auto& kv : g_savedMap)
            keys.push_back(kv.first);
        std::sort(keys.begin(), keys.end());

        for (uint64_t k : keys)
        {
            const int skinId  = static_cast<int>(static_cast<uint32_t>(k >> 32));
            const int modelId = static_cast<int>(static_cast<uint32_t>(k & 0xFFFFFFFFu));
            const PetTransform& tx = g_savedMap[k];
            fprintf(f, "[Skin%d_%d]\r\n", skinId, modelId);
            fprintf(f, "OffsetX=%.4f\r\nOffsetY=%.4f\r\nOffsetZ=%.4f\r\n", tx.offX, tx.offY, tx.offZ);
            fprintf(f, "RotX=%.4f\r\nRotY=%.4f\r\nRotZ=%.4f\r\n", tx.rotX, tx.rotY, tx.rotZ);
            fprintf(f, "ScaleX=%.4f\r\nScaleY=%.4f\r\nScaleZ=%.4f\r\n\r\n", tx.scaleX, tx.scaleY, tx.scaleZ);
        }
        fflush(f);
        fclose(f);
        return true;
    }

    void WriteSectionToIni(int /*skinId*/, int /*modelId*/, const PetTransform& /*tx*/)
    {
        SaveAllPositionsToIni();
    }

    void DeleteSectionFromIni(int /*skinId*/, int /*modelId*/)
    {
        SaveAllPositionsToIni();
    }
}

namespace PetBridge
{
    void Initialize()
    {
        if (!g_positionsLoaded)
        {
            LoadPositionsFromIni();
            g_positionsLoaded = true;
        }
    }

    bool IsSupportedPetModel(int modelId)
    {
        return (modelId == 19078 || modelId == 19079 ||
                modelId == 19064 || modelId == 19065 || modelId == 19066);
    }

    const char* GetModelLabel(int modelId)
    {
        if (modelId == 19078 || modelId == 19079)
            return "Parrot";
        if (modelId == 19064 || modelId == 19065 || modelId == 19066)
            return "Santa Hat";
        return "Accessory";
    }

    int GetActiveAccessoryCount()
    {
        Initialize();
        uintptr_t addAccAddr = 0;
        int skinId = -1;
        void* sampPed = GetLocalSampPedSafe(addAccAddr, skinId);
        if (!sampPed || skinId < 0)
            return 0;

        int32_t notEmpty[kMaxAccessories] = {};
        SampAccessory info[kMaxAccessories] = {};
        if (!ReadAccessorySlotsSafe(sampPed, notEmpty, info))
            return 0;

        int count = 0;
        for (int s = 0; s < kMaxAccessories; ++s)
        {
            if (notEmpty[s] && IsSupportedPetModel(info[s].model))
                ++count;
        }
        return count;
    }

    bool HasSavedPosition(int skinId, int modelId)
    {
        Initialize();
        return g_savedMap.find(MakeKey(skinId, modelId)) != g_savedMap.end();
    }

    void Process()
    {
        Initialize();
        if (g_isEditing)
            return;

        static DWORD s_lastProcessTick = 0;
        const DWORD now = GetTickCount();
        if (s_lastProcessTick != 0 && (now - s_lastProcessTick) < 250u)
            return;
        s_lastProcessTick = now;

        uintptr_t addAccAddr = 0;
        int skinId = -1;
        void* sampPed = GetLocalSampPedSafe(addAccAddr, skinId);
        if (!sampPed || skinId < 0)
            return;

        int32_t notEmpty[kMaxAccessories] = {};
        SampAccessory info[kMaxAccessories] = {};
        if (!ReadAccessorySlotsSafe(sampPed, notEmpty, info))
            return;

        for (int s = 0; s < kMaxAccessories; ++s)
        {
            SlotTracker& tr = g_slotTrackers[s];
            if (!notEmpty[s] || !IsSupportedPetModel(info[s].model))
            {
                tr.valid = false;
                tr.overrideApplied = false;
                continue;
            }

            // Detect fresh attachment or server RPC updating the accessory transform
            const bool modelChanged = (!tr.valid || tr.modelId != info[s].model);
            const bool externalChange = !modelChanged &&
                !(tr.overrideApplied ? AccessoryMatches(info[s], tr.lastApplied) : AccessoryMatches(info[s], tr.serverDefault));

            if (modelChanged || externalChange)
            {
                tr.valid         = true;
                tr.modelId       = info[s].model;
                tr.serverDefault = info[s];
                tr.lastSkinId    = -1; // trigger evaluation below
                tr.overrideApplied = false;
            }

            if (tr.lastSkinId != skinId)
            {
                tr.lastSkinId = skinId;
                auto it = g_savedMap.find(MakeKey(skinId, tr.modelId));
                if (it != g_savedMap.end())
                {
                    if (!TransformMatches(info[s], it->second))
                    {
                        SampAccessory modified = ApplyTransform(tr.serverDefault, it->second);
                        if (CallAddAccessorySafe(sampPed, addAccAddr, s, &modified))
                        {
                            tr.lastApplied = modified;
                            tr.overrideApplied = true;
                        }
                    }
                    else
                    {
                        tr.lastApplied = info[s];
                        tr.overrideApplied = true;
                    }
                }
                else if (tr.overrideApplied)
                {
                    // Switched to a skin with no saved override -> restore clean server default
                    if (CallAddAccessorySafe(sampPed, addAccAddr, s, &tr.serverDefault))
                    {
                        tr.overrideApplied = false;
                    }
                }
            }
        }
    }

    ActivePetInfo GetActiveLocalPet(int activeIndex)
    {
        Initialize();
        ActivePetInfo res;

        uintptr_t addAccAddr = 0;
        int skinId = -1;
        void* sampPed = GetLocalSampPedSafe(addAccAddr, skinId);
        if (!sampPed || skinId < 0)
            return res;

        int32_t notEmpty[kMaxAccessories] = {};
        SampAccessory info[kMaxAccessories] = {};
        if (!ReadAccessorySlotsSafe(sampPed, notEmpty, info))
            return res;

        int matchIdx = 0;
        for (int s = 0; s < kMaxAccessories; ++s)
        {
            if (notEmpty[s] && IsSupportedPetModel(info[s].model))
            {
                if (matchIdx == activeIndex || !res.found)
                {
                    res.found         = true;
                    res.slot          = s;
                    res.modelId       = info[s].model;
                    res.bone          = info[s].bone;
                    res.skinId        = skinId;
                    res.current       = FromAccessory(info[s]);
                    res.serverDefault = g_slotTrackers[s].valid ? FromAccessory(g_slotTrackers[s].serverDefault) : res.current;
                    res.hasSavedEntry = HasSavedPosition(skinId, info[s].model);
                    if (matchIdx == activeIndex)
                        return res;
                }
                ++matchIdx;
            }
        }
        return res;
    }

    bool BeginEdit(PetTransform& outInitial, ActivePetInfo& outPetInfo, int activeIndex)
    {
        outPetInfo = GetActiveLocalPet(activeIndex);
        if (!outPetInfo.found)
            return false;

        outInitial = outPetInfo.current;
        g_isEditing = true;
        return true;
    }

    void ApplyPreview(int slot, const PetTransform& tx)
    {
        uintptr_t addAccAddr = 0;
        int skinId = -1;
        void* sampPed = GetLocalSampPedSafe(addAccAddr, skinId);
        if (!sampPed || slot < 0 || slot >= kMaxAccessories)
            return;

        int32_t notEmpty[kMaxAccessories] = {};
        SampAccessory info[kMaxAccessories] = {};
        if (!ReadAccessorySlotsSafe(sampPed, notEmpty, info) || !notEmpty[slot] || !IsSupportedPetModel(info[slot].model))
            return;

        SampAccessory base = g_slotTrackers[slot].valid ? g_slotTrackers[slot].serverDefault : info[slot];
        SampAccessory modified = ApplyTransform(base, tx);
        if (CallAddAccessorySafe(sampPed, addAccAddr, slot, &modified))
        {
            g_slotTrackers[slot].lastApplied = modified;
            g_slotTrackers[slot].overrideApplied = true;
        }
    }

    void SaveEdit(int skinId, int modelId, const PetTransform& tx)
    {
        Initialize();
        if (skinId >= 0 && modelId > 0)
        {
            g_savedMap[MakeKey(skinId, modelId)] = tx;
            WriteSectionToIni(skinId, modelId, tx);
            for (int s = 0; s < kMaxAccessories; ++s)
            {
                if (g_slotTrackers[s].valid && g_slotTrackers[s].modelId == modelId)
                {
                    g_slotTrackers[s].lastSkinId = skinId;
                    g_slotTrackers[s].overrideApplied = true;
                    g_slotTrackers[s].lastApplied = ApplyTransform(g_slotTrackers[s].serverDefault, tx);
                }
            }
        }
        g_isEditing = false;
    }

    void ResetSkinPosition(int slot, int skinId, int modelId)
    {
        Initialize();
        g_savedMap.erase(MakeKey(skinId, modelId));
        DeleteSectionFromIni(skinId, modelId);

        uintptr_t addAccAddr = 0;
        int curSkin = -1;
        void* sampPed = GetLocalSampPedSafe(addAccAddr, curSkin);
        if (sampPed && slot >= 0 && slot < kMaxAccessories && g_slotTrackers[slot].valid)
        {
            CallAddAccessorySafe(sampPed, addAccAddr, slot, &g_slotTrackers[slot].serverDefault);
            g_slotTrackers[slot].overrideApplied = false;
            g_slotTrackers[slot].lastSkinId = curSkin;
        }
        g_isEditing = false;
    }

    void CancelEdit(int slot, const PetTransform& prior)
    {
        uintptr_t addAccAddr = 0;
        int curSkin = -1;
        void* sampPed = GetLocalSampPedSafe(addAccAddr, curSkin);
        if (sampPed && slot >= 0 && slot < kMaxAccessories && g_slotTrackers[slot].valid)
        {
            auto it = g_savedMap.find(MakeKey(curSkin, g_slotTrackers[slot].modelId));
            if (it != g_savedMap.end())
            {
                SampAccessory mod = ApplyTransform(g_slotTrackers[slot].serverDefault, prior);
                CallAddAccessorySafe(sampPed, addAccAddr, slot, &mod);
                g_slotTrackers[slot].overrideApplied = true;
                g_slotTrackers[slot].lastApplied = mod;
            }
            else
            {
                CallAddAccessorySafe(sampPed, addAccAddr, slot, &g_slotTrackers[slot].serverDefault);
                g_slotTrackers[slot].overrideApplied = false;
            }
        }
        g_isEditing = false;
    }
}
