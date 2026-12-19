#pragma once
#include <d3d9.h>
#include <string>

namespace SettingsMenu
{
    void Open(float x = -1.0f, float y = -1.0f);
    void Close();
    bool IsOpen();
    void Toggle();
    void ShowToast(const std::string& text, DWORD durationMs = 1000);
    void OnLostDevice();
    void OnResetDevice();
    void Render(IDirect3DDevice9* pDevice);
    void Indicator(IDirect3DDevice9*,const char*);
    void RenderToastOnly(IDirect3DDevice9* pDevice);
}
