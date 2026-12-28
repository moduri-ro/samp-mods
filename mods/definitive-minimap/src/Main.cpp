/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/Main.cpp
 *  PURPOSE:     Plugin entry point - hooks CHud::DrawRadar and renders 3D minimap
 *
 *****************************************************************************/

#include "pch.h"
#include "../../../shared/MapStatus.h"
#include "Config.h"
#include "Radar.h"
#include "BlipManager.h"
#include "GpsRender.h"
#include "GameState.h"
#include "SettingsMenu.h"
#include "../../../shared/ModuriNav.h"
#include "PerfLog.h"
#include "safetyhook.hpp"
#include "CTimer.h"
#include "CMenuManager.h"

class DefinitiveMinimapPlugin
{
public:
    DefinitiveMinimapPlugin()
    {
        s_self = this;
        GameState::InstallGameplayGuards();

        plugin::Events::initRwEvent += [this]() {
            Config::Load();
            MapStatus::Start(false,Config::GetEnabled());
            GameState::InstallGameplayGuards();
            GpsRenderer::SetPathfindingPatchesEnabled(Config::GetEnabled() && Config::GetGps());

            InstallRadarHook();
            MapStatus::Stage(!m_radarHook ? "hook-failed" : Config::GetEnabled() ? "waiting-draw" : "disabled");
            SettingsMenu::Initialize();
        };

        plugin::Events::shutdownRwEvent += [this]() {
            SettingsMenu::Shutdown();
            Shutdown();
        };

        plugin::Events::d3dLostEvent += [this]() {
            SettingsMenu::OnLostDevice();
            OnDeviceLost();
        };

        plugin::Events::d3dResetEvent += []() {
            SettingsMenu::OnResetDevice();
        };

        plugin::Events::drawAfterFadeEvent += [this]() {
            if (!s_drewInHud && Config::GetEnabled() && !FrontEndMenuManager.m_bMenuActive &&
                (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen(ModuriNav::ModuriTab::Minimap)))
            {
                DrawRadar_Detour();
            }
            s_drewInHud = false;
            SettingsMenu::Render();
        };

        plugin::Events::gameProcessEvent += []() {
        };
    }

    ~DefinitiveMinimapPlugin()
    {
        Shutdown();
        if (s_self == this)
            s_self = nullptr;
    }

private:
    static DefinitiveMinimapPlugin* s_self;
    static inline bool s_drewInHud = false;
    safetyhook::InlineHook m_radarHook;
    Radar m_radar;
    bool m_initFailed = false;

    static LPDIRECT3DDEVICE9 Device()
    {
        return reinterpret_cast<LPDIRECT3DDEVICE9>(RwD3D9GetCurrentD3DDevice());
    }

    bool EnsureRadarGpu()
    {
        if (m_radar.IsInitialized())
            return true;
        if (m_initFailed)
            return false;
        auto* device = Device();
        // Wait until radar draw after startup or device recovery before
        // allocating resources that must be released for Reset().
        if (!device || device->TestCooperativeLevel() != D3D_OK) {
            MapStatus::Stage("waiting-device");
            return false;
        }
        if (!m_radar.Initialize(device))
        {
            MapStatus::Stage("renderer-failed");
            m_initFailed = true;
            return false;
        }
        MapStatus::Stage("ready");
        return true;
    }

    void OnDeviceLost()
    {
        m_initFailed = false;
        m_radar.Shutdown();
    }

    void Shutdown()
    {
        m_initFailed = false;
        m_radarHook.reset();
        m_radar.Shutdown();
        BlipManager::DestroySharedCache();
    }

    static void __cdecl DrawRadar_Detour()
    {
        if (!s_self)
            return;

        s_drewInHud = true;

        // When disabled, fall back seamlessly to GTA SA's stock radar
        if (!Config::GetEnabled())
        {
            const LARGE_INTEGER t0 = MinimapPerfLog::Now();
            s_self->m_radarHook.call<void>();
            MinimapPerfLog::AddTicks(MinimapPerfLog::g_acc.renderTotal, t0);
            MinimapPerfLog::TickEndOfFrame();
            return;
        }

        // Skip radar if user pause or menu is active (ESC pause menu)
        if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive)
            return;

        if (!s_self->EnsureRadarGpu())
        {
            s_self->m_radarHook.call<void>();
            MinimapPerfLog::TickEndOfFrame();
            return;
        }

        const LARGE_INTEGER t0 = MinimapPerfLog::Now();
        s_self->m_radar.Render();
        MinimapPerfLog::AddTicks(MinimapPerfLog::g_acc.renderTotal, t0);
        MinimapPerfLog::TickEndOfFrame();
    }

    void InstallRadarHook()
    {
        constexpr uintptr_t kAddrDrawRadar = 0x58A330;
        if (!m_radarHook)
        {
            m_radarHook = safetyhook::create_inline(
                reinterpret_cast<void*>(kAddrDrawRadar), DrawRadar_Detour);
        }
    }
} gDefinitiveMinimap;

DefinitiveMinimapPlugin* DefinitiveMinimapPlugin::s_self = nullptr;
