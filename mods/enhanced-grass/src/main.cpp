#include "plugin.h"
#include "Config.h"
#include "EnhancedGrass.h"
#include "SettingsMenu.h"
#include "SampUtils.h"

using namespace plugin;

class EnhancedGrassPlugin
{
public:
    EnhancedGrassPlugin()
    {
        Events::initRwEvent += []()
        {
            Config::Load();
            SampUtils::Initialize();
            EnhancedGrass::Initialize();
            SettingsMenu::Initialize();
        };

        Events::gameProcessEvent += []()
        {
            SampUtils::ProcessChatCommands();
            EnhancedGrass::Process();
        };

        Events::drawAfterFadeEvent += []()
        {
            SettingsMenu::Render();
        };

        Events::d3dLostEvent += []()
        {
            EnhancedGrass::OnLostDevice();
            SettingsMenu::OnLostDevice();
        };

        Events::d3dResetEvent += []()
        {
            EnhancedGrass::OnResetDevice();
            SettingsMenu::OnResetDevice();
        };

        Events::shutdownRwEvent += []()
        {
            SettingsMenu::Shutdown();
            EnhancedGrass::Shutdown();
        };
    }

    ~EnhancedGrassPlugin()
    {
        EnhancedGrass::Shutdown();
    }
} g_enhancedGrassPlugin;
