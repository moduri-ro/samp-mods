#include "plugin.h"
#include "Speedometer.h"
#include "Config.h"
#include "SettingsMenu.h"

class SpeedometerPlugin
{
public:
    SpeedometerPlugin()
    {
        plugin::Events::initRwEvent += []() {
            Speedometer::Initialize();
        };

        plugin::Events::processScriptsEvent += []() {
            SettingsMenu::Process();
        };

        plugin::Events::drawAfterFadeEvent += []() {
            Speedometer::Render();
            SettingsMenu::Render();
        };

        plugin::Events::d3dLostEvent += []() {
            Speedometer::OnLostDevice();
        };

        plugin::Events::d3dResetEvent += []() {
            Speedometer::OnResetDevice();
        };
    }

    ~SpeedometerPlugin()
    {
        Speedometer::Shutdown();
    }
} g_speedometerPlugin;
