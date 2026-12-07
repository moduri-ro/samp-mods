#pragma once
#include <windows.h>
#include <d3d9.h>

class SettingsMenu
{
public:
    static void Initialize();
    static void Shutdown();
    static void OnLostDevice();
    static void OnResetDevice();
    static void RecordFpsFrame();
    static void Process();
    static void Render();
    static void Render(IDirect3DDevice9* pDevice);
    static void Toggle();
    static void Open(float x = -1.0f, float y = -1.0f);
    static void Close();
    static bool IsOpen();
    static bool ShouldSuppressEscPause();
    static void GetPosition(float& x, float& y);
    static void SetPosition(float x, float y);
};
