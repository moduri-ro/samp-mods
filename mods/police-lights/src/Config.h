#pragma once
#include <windows.h>

namespace Config
{
    void Load();
    void Save();
    void ResetToDefaults();
    const char* GetModuleDir();
    const char* GetIniPath();

    bool IsRomanian();
    void SetRomanian(bool ro);

    // EmergencyLights
    bool GetEmergencyLights();
    void SetEmergencyLights(bool v);

    bool GetDynamicPointLights();
    void SetDynamicPointLights(bool v);

    bool GetHighIntensityCoronas();
    void SetHighIntensityCoronas(bool v);

    bool GetHDLightbarTexture();
    void SetHDLightbarTexture(bool v);

    float GetLightRadius();
    void SetLightRadius(float v);

    float GetCoronaRadius();
    void SetCoronaRadius(float v);

    int GetCoronaType();
    void SetCoronaType(int v);

    float GetFlashSpeed();
    void SetFlashSpeed(float v);

    // Diagnostics
    bool GetEnableLog();
    void SetEnableLog(bool v);
}
