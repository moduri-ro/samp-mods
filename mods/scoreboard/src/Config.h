#pragma once
#include <windows.h>

struct ScoreboardConfig
{
    bool  enabled     = true;
    bool  showFps     = true;
    int   sort        = 0;     // 0=id, 1=score
    int   playerColor = 1;     // 0=dot, 1=text, 2=none
    int   maxRows     = 14;    // 8..22
    float scale       = 1.0f;  // 0.75..1.40
    float opacity     = 0.90f; // 0.50..1.00
};

namespace ScoreboardCfg
{
    extern ScoreboardConfig g_cfg;

    void InitPath(HMODULE hSelf);
    const char* GetIniPath();
    void Load();
    void Save();
    void ResetDefaults();
}
