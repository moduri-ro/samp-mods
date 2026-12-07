#pragma once

// ============================================================================
// ModuriD3D9ResetHook.h — Shared GTA SA 1.0 US D3D9 Lost/Reset Hook Helper
//
// Hooks all 13 RenderWare D3D9 device-lost CALL sites (0x007F7F70) and all 13
// RenderWare D3D9 device-reset CALL sites (0x004CC970) — the exact same 26
// sites used by plugin-sdk's d3dLostEvent / d3dResetEvent.
//
// Every site gets its own independent trampoline & saved original target so
// chaining with plugin-sdk, SAMPFUNCS, SilentPatch, ProperShaders, and other
// MODURI.RO .asi plugins is 100% lossless in any load order.
//
// Usage (in any non-plugin-sdk .asi that creates ID3DXFont / D3DPOOL_DEFAULT):
//   ModuriD3D9Reset::Install(&MyOnLostDevice, &MyOnResetDevice);
//   // In DLL_PROCESS_DETACH:
//   ModuriD3D9Reset::Disable();
// ============================================================================

#include <windows.h>
#include <stdint.h>

namespace ModuriD3D9Reset
{
    using CallbackFn = void(__cdecl*)();

    namespace detail
    {
        static constexpr size_t kSiteCount = 13;

        static constexpr uintptr_t kLostSites[kSiteCount] = {
            0x007F795Bu, 0x007F7A77u, 0x007F817Du, 0x007F831Du,
            0x007F8688u, 0x007F87AAu, 0x007F8B4Au, 0x007F8C60u,
            0x007F9213u, 0x007F932Fu, 0x007F9706u, 0x007F9A0Cu,
            0x007F9B39u
        };

        static constexpr uintptr_t kResetSites[kSiteCount] = {
            0x007F79E1u, 0x007F7BABu, 0x007F8253u, 0x007F83F3u,
            0x007F8714u, 0x007F881Bu, 0x007F8BCAu, 0x007F8CDDu,
            0x007F9299u, 0x007F9463u, 0x007F97DBu, 0x007F9A5Fu,
            0x007F9B8Cu
        };

        inline volatile LONG g_installed = 0;
        inline volatile LONG g_enabled   = 0;
        inline CallbackFn    g_onLost    = nullptr;
        inline CallbackFn    g_onReset   = nullptr;
        inline void*         g_origLost[kSiteCount]  = {};
        inline void*         g_origReset[kSiteCount] = {};

        inline void SafeInvoke(CallbackFn fn)
        {
            if (!fn || !InterlockedCompareExchange(&g_enabled, 1, 1))
                return;
            __try
            {
                fn();
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
        }

        template <size_t Index>
        uint32_t __cdecl LostStub()
        {
            SafeInvoke(g_onLost);
            if (g_origLost[Index])
                return reinterpret_cast<uint32_t(__cdecl*)()>(g_origLost[Index])();
            return 1;
        }

        template <size_t Index>
        uint32_t __cdecl ResetStub()
        {
            uint32_t ret = 1;
            if (g_origReset[Index])
                ret = reinterpret_cast<uint32_t(__cdecl*)()>(g_origReset[Index])();
            SafeInvoke(g_onReset);
            return ret;
        }

        inline bool PatchRel32CallLocked(uintptr_t siteAddr, void* newTarget, void** outOrig)
        {
            uint8_t* p = reinterpret_cast<uint8_t*>(siteAddr);
            DWORD oldProt = 0;
            if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt))
                return false;

            bool ok = false;
            if (p[0] == 0xE8)
            {
                const int32_t oldDisp = *reinterpret_cast<int32_t*>(p + 1);
                if (outOrig)
                    *outOrig = p + 5 + oldDisp;

                const int32_t newDisp = static_cast<int32_t>(
                    reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
                *reinterpret_cast<int32_t*>(p + 1) = newDisp;
                FlushInstructionCache(GetCurrentProcess(), p, 5);
                ok = true;
            }

            VirtualProtect(p, 5, oldProt, &oldProt);
            return ok;
        }
    } // namespace detail

    inline int Install(CallbackFn onLost, CallbackFn onReset)
    {
        if (reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) != 0x00400000u)
            return 0;

        if (InterlockedCompareExchange(&detail::g_installed, 1, 0) != 0)
            return 0;

        detail::g_onLost  = onLost;
        detail::g_onReset = onReset;
        InterlockedExchange(&detail::g_enabled, 1);

        static void* const kLostStubs[detail::kSiteCount] = {
            reinterpret_cast<void*>(&detail::LostStub<0>),
            reinterpret_cast<void*>(&detail::LostStub<1>),
            reinterpret_cast<void*>(&detail::LostStub<2>),
            reinterpret_cast<void*>(&detail::LostStub<3>),
            reinterpret_cast<void*>(&detail::LostStub<4>),
            reinterpret_cast<void*>(&detail::LostStub<5>),
            reinterpret_cast<void*>(&detail::LostStub<6>),
            reinterpret_cast<void*>(&detail::LostStub<7>),
            reinterpret_cast<void*>(&detail::LostStub<8>),
            reinterpret_cast<void*>(&detail::LostStub<9>),
            reinterpret_cast<void*>(&detail::LostStub<10>),
            reinterpret_cast<void*>(&detail::LostStub<11>),
            reinterpret_cast<void*>(&detail::LostStub<12>)
        };

        static void* const kResetStubs[detail::kSiteCount] = {
            reinterpret_cast<void*>(&detail::ResetStub<0>),
            reinterpret_cast<void*>(&detail::ResetStub<1>),
            reinterpret_cast<void*>(&detail::ResetStub<2>),
            reinterpret_cast<void*>(&detail::ResetStub<3>),
            reinterpret_cast<void*>(&detail::ResetStub<4>),
            reinterpret_cast<void*>(&detail::ResetStub<5>),
            reinterpret_cast<void*>(&detail::ResetStub<6>),
            reinterpret_cast<void*>(&detail::ResetStub<7>),
            reinterpret_cast<void*>(&detail::ResetStub<8>),
            reinterpret_cast<void*>(&detail::ResetStub<9>),
            reinterpret_cast<void*>(&detail::ResetStub<10>),
            reinterpret_cast<void*>(&detail::ResetStub<11>),
            reinterpret_cast<void*>(&detail::ResetStub<12>)
        };

        HANDLE hMutex = CreateMutexA(nullptr, FALSE, "Local\\ModuriRo_GtaSaHookPatchMutex");
        if (hMutex)
            WaitForSingleObject(hMutex, 5000);

        int patched = 0;
        for (size_t i = 0; i < detail::kSiteCount; ++i)
        {
            if (onLost && detail::PatchRel32CallLocked(detail::kLostSites[i], kLostStubs[i], &detail::g_origLost[i]))
                ++patched;
            if (onReset && detail::PatchRel32CallLocked(detail::kResetSites[i], kResetStubs[i], &detail::g_origReset[i]))
                ++patched;
        }

        if (hMutex)
        {
            ReleaseMutex(hMutex);
            CloseHandle(hMutex);
        }

        return patched;
    }

    inline void Disable()
    {
        InterlockedExchange(&detail::g_enabled, 0);
    }
} // namespace ModuriD3D9Reset
