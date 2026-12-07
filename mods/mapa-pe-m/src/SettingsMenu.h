#pragma once
#include <d3d9.h>
#include <d3dx9.h>

class SettingsMenu
{
public:
    static void Initialize();
    static void Shutdown();
    static void Process();
    static void Render();
    static void Toggle();
    static void Open(float x = -1.0f, float y = -1.0f);
    static void Close();
    static bool IsOpen();
    static void GetPosition(float& x, float& y);
    static void SetPosition(float x, float y);
    static bool IsKeepMapOpened();

private:
    static bool s_opened;
    static bool s_keepMapOpened;
    static int s_activeCategory;
    static ID3DXFont* s_pFont;
    static ID3DXFont* s_pTitleFont;
    static ID3DXFont* s_pSmallFont;

    static void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale = 1.0f);
    static void DrawFilledRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color);
    static void DrawBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color);
    static void DrawTextString(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD format);
    static void DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy);
    static bool DrawSwitch(IDirect3DDevice9* pDevice, float x, float y, bool state, float mouseX, float mouseY, bool clicked);
    static bool DrawDropdownCompact(IDirect3DDevice9* pDevice, const char* label, float x, float y, float w, float h, bool isOpen, float mouseX, float mouseY, bool clicked);
    static bool DrawSliderCompact(IDirect3DDevice9* pDevice, float x, float y, float minVal, float maxVal, float& val, const char* formatStr, float mouseX, float mouseY, bool lmbDown, int sliderId);
    static bool DrawColorSwatchCompact(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD colVal, const char* name, bool isOpen, float mouseX, float mouseY, bool clicked);
    static void TryRegisterSampCommand();
};
