#include "plugin.h"
#include "../../../shared/MapStatus.h"
#include "Config.h"
#include "GpsPath.h"
#include "MapOverlay.h"
#include "SettingsMenu.h"

class MapaPeM
{
public:
    MapaPeM()
    {
        plugin::Events::initRwEvent += []() {
            Config::Load();
            MapStatus::Start(true,Config::GetMapKey());
            GpsPath::InstallPatches();
            MapOverlay::Initialize();
            SettingsMenu::Initialize();
            MapStatus::Stage("waiting-key");
        };

        plugin::Events::processScriptsEvent += []() {
            SettingsMenu::Process();
        };

        plugin::Events::drawAfterFadeEvent += []() {
            MapOverlay::Render();
            SettingsMenu::Render();
        };

        plugin::Events::d3dLostEvent += []() {
            MapOverlay::OnLostDevice();
            SettingsMenu::Shutdown();
        };
    }

    ~MapaPeM()
    {
        MapOverlay::Shutdown();
        SettingsMenu::Shutdown();
    }
} g_mapaPeM;
