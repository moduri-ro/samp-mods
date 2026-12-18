#include "plugin.h"
#include "CardHud.h"
#include "Config.h"
#include "SettingsMenu.h"
#include "PerfLog.h"

class CardHUDPlugin
{
public:
    CardHUDPlugin()
    {
        plugin::Events::initRwEvent += []() {
            CardHud::Initialize();
        };

        plugin::Events::gameProcessEvent += []() {
            const LARGE_INTEGER t0 = PerfLog::Now();
            CardHud::Update();
            PerfLog::AddTicks(PerfLog::g_acc.updateFn, t0);
        };

        plugin::Events::drawAfterFadeEvent += []() {
            {
                const LARGE_INTEGER t0 = PerfLog::Now();
                CardHud::Render();
                PerfLog::AddTicks(PerfLog::g_acc.renderTotal, t0);
            }
            {
                const LARGE_INTEGER t0 = PerfLog::Now();
                SettingsMenu::Render();
                PerfLog::AddTicks(PerfLog::g_acc.menuFn, t0);
            }
            PerfLog::TickEndOfFrame();
        };

        plugin::Events::drawFontsEvent += []() {
            CardHud::RecordFpsFrame();
        };

        plugin::Events::d3dLostEvent += []() {
            CardHud::OnLostDevice();
        };

        plugin::Events::d3dResetEvent += []() {
            CardHud::OnResetDevice();
        };
    }

    ~CardHUDPlugin()
    {
        CardHud::Shutdown();
    }
} g_cardHudPlugin;
