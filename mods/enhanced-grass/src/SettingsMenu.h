#pragma once
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>

class SettingsMenu
{
public:
    static void Initialize();
    static void Shutdown();
    static void Render();
    static void Render(IDirect3DDevice9* pDevice);
    static void Toggle();
    static void Open(float x = -1.0f, float y = -1.0f);
    static void Close();
    static bool IsOpen();
    static void GetPosition(float& x, float& y);
    static void SetPosition(float x, float y);

    static void OnLostDevice();
    static void OnResetDevice();

private:
    static bool s_isOpen;
    static ID3DXFont* s_pFont;
    static ID3DXFont* s_pTitleFont;
    static ID3DXFont* s_pSmallFont;

    static void Process();
    static void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale);
    static void ReleaseFonts();
    static void DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy);
};
