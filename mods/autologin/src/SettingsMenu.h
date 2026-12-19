#pragma once
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <string>

namespace SettingsMenu
{
    void Open(float x = -1.0f, float y = -1.0f);
    void OpenTab(int tabIndex);
    void Close();
    bool IsOpen();
    void Toggle();
    void Shutdown();

    void ShowToast(const std::string& text, DWORD durationMs = 1000);
    bool HandleWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void OnLostDevice();
    void OnResetDevice();
    void RenderOverlay(IDirect3DDevice9* pDevice);
}
