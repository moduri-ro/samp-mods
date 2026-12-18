#pragma once
#include <windows.h>

namespace Config
{
    void SetModuleHandle(HMODULE hMod);
    void Load();
    void Save();
    void ResetToDefaults();

    const char* GetModuleDir();
    const char* GetIniPath();
    const char* GetPositionsIniPath();

    bool GetEnableParrot();
    void SetEnableParrot(bool v);

    bool GetParrotWingAnim();
    void SetParrotWingAnim(bool v);

    bool GetParrotEyeBlink();
    void SetParrotEyeBlink(bool v);

    bool GetEnableSantaHat();
    void SetEnableSantaHat(bool v);

    bool GetEnableXmasTree();
    void SetEnableXmasTree(bool v);

    bool GetEnableSnowmen();
    void SetEnableSnowmen(bool v);

    bool GetEnableLog();
    void SetEnableLog(bool v);
}
