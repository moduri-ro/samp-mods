#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include "SettingsMenu.h"
#include "Config.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    constexpr DWORD COL_WIN_BG    = D3DCOLOR_ARGB(255, 11, 11, 18);    // #0B0B12 Outer window
    constexpr DWORD COL_PANEL     = D3DCOLOR_ARGB(255, 14, 14, 22);    // #0E0E16 Inner panels / cards
    constexpr DWORD COL_BORDER    = D3DCOLOR_ARGB(255, 35, 35, 47);    // #23232F Window/card borders
    constexpr DWORD COL_BTN       = D3DCOLOR_ARGB(255, 5, 5, 9);       // #050509 Control fill
    constexpr DWORD COL_BTN_H     = D3DCOLOR_ARGB(255, 21, 21, 31);    // #15151F Button hover
    constexpr DWORD COL_BTN_ACT   = D3DCOLOR_ARGB(255, 26, 26, 38);    // #1A1A26 Button active
    constexpr DWORD COL_ROW_SEL   = D3DCOLOR_ARGB(255, 21, 21, 29);    // #15151D Selected row
    constexpr DWORD COL_PURPLE    = D3DCOLOR_ARGB(255, 255, 99, 109);  // #8B5CF6 Purple accent
    constexpr DWORD COL_TEXT      = D3DCOLOR_ARGB(255, 232, 232, 240); // #E8E8F0 Primary text
    constexpr DWORD COL_TEXT2     = D3DCOLOR_ARGB(255, 197, 203, 218); // #C5CBDA Secondary text
    constexpr DWORD COL_MUTED     = D3DCOLOR_ARGB(255, 154, 154, 176); // #9A9AB0 Muted labels
    constexpr DWORD COL_THUMB     = D3DCOLOR_ARGB(255, 59, 59, 94);    // #3B3B5E Slider thumb
    constexpr DWORD COL_THUMB_H   = D3DCOLOR_ARGB(255, 78, 78, 122);   // #4E4E7A Slider thumb hover
    constexpr DWORD COL_GREEN     = D3DCOLOR_ARGB(255, 34, 197, 94);   // #22C55E Success/active
    constexpr DWORD COL_RED       = D3DCOLOR_ARGB(255, 239, 68, 68);   // #EF4444 Close hover
    constexpr DWORD COL_SHADOW    = D3DCOLOR_ARGB(120, 0, 0, 0);

    bool g_isOpen = false;
    ID3DXFont* g_pFont = nullptr;
    ID3DXFont* g_pTitleFont = nullptr;
    ID3DXFont* g_pSmallFont = nullptr;
    IDirect3DDevice9* g_fontDevice = nullptr;
    int g_curFontH = 0;

    bool g_fontRegistered = false;
    bool g_sampCmdRegistered = false;

    DWORD g_openTick = 0;
    DWORD g_lastActionTick = 0;
    DWORD g_suppressEscUntilTick = 0;

    bool g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;
    float g_winPosX = -1.0f;
    float g_winPosY = -1.0f;

    std::string g_toastText;
    DWORD g_toastTick = 0;

    bool sliderDirty = false;

    bool FlushSliderSettings()
    {
        if (!sliderDirty) return false;
        Config::Save();
        sliderDirty = false;
        return true;
    }

    void ShowToast(const char* text)
    {
        g_toastText = text ? text : "";
        g_toastTick = GetTickCount();
    }

    void ReleaseFonts()
    {
        if (g_pFont)      { g_pFont->Release();      g_pFont = nullptr; }
        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }
        g_fontDevice = nullptr;
        g_curFontH = 0;
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (!pDevice) return;

        if (!g_fontRegistered)
        {
            g_fontRegistered = ModuriFont::EnsureInterLoaded();
        }

        const int targetMainH  = std::clamp(static_cast<int>(ModuriNav::MainFont * uiScale + 0.5f), 13, 70);
        const int targetTitleH = std::clamp(static_cast<int>(ModuriNav::HeadingFont * uiScale + 0.5f), 15, 80);
        const int targetSmallH = std::clamp(static_cast<int>(ModuriNav::CaptionFont * uiScale + 0.5f), 11, 60);

        if ((g_pFont && g_curFontH != targetMainH) || (g_fontDevice && g_fontDevice != pDevice))
            ReleaseFonts();

        g_fontDevice = pDevice;
        g_curFontH = targetMainH;

        const char* face = g_fontRegistered ? "Inter" : "Segoe UI";
        auto mkFont = [&](int h, UINT w, ID3DXFont** out) {
            if (*out) return;
            D3DXCreateFontA(pDevice, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, out);
            if (!*out)
                D3DXCreateFontA(pDevice, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", out);
        };

        mkFont(targetMainH, FW_NORMAL, &g_pFont);
        mkFont(targetTitleH, FW_SEMIBOLD, &g_pTitleFont);
        mkFont(targetSmallH, FW_NORMAL, &g_pSmallFont);
    }

    void DrawModIconByType(IDirect3DDevice9* pDevice, int iconType, float cx, float cy, DWORD col)
    {
        if (iconType == 0)      MenuIcons::DrawIconHUD(pDevice, cx, cy, col);
        else if (iconType == 1) MenuIcons::DrawIconGauge(pDevice, cx, cy, col);
        else if (iconType == 2) MenuIcons::DrawIconMap(pDevice, cx, cy, col);
        else if (iconType == 3) MenuIcons::DrawIconCrosshair(pDevice, cx, cy, col);
        else if (iconType == 4) MenuIcons::DrawIconRadar(pDevice, cx, cy, col);
        else if (iconType == 5) MenuIcons::DrawIconDialogs(pDevice, cx, cy, col);
        else if (iconType == 6) MenuIcons::DrawIconGrass(pDevice, cx, cy, col);
        else if (iconType == 7) MenuIcons::DrawIconFixes(pDevice, cx, cy, col);
        else if (iconType == 8) MenuIcons::DrawIconModManager(pDevice, cx, cy, col);
        else if (iconType == 9) MenuIcons::DrawIconNeon(pDevice, cx, cy, col);
        else if (iconType == 10) MenuIcons::DrawIconBorderless(pDevice, cx, cy, col);
    }

    bool DrawSnowyToggle(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name, bool enabled,
                         float x, float y, float w, float h, float mouseX, float mouseY,
                         bool lmbDown, bool uiClicked, float uiScale)
    {
        return ModuriNav::SettingsRows::option(pDevice,pFont,name,enabled,x,y,w,h,mouseX,mouseY,uiClicked);
    }

    bool DrawSnowySliderFloat(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name,
                              float x, float y, float w, float h, float minVal, float maxVal, float& val,
                              const char* fmtMode, float mouseX, float mouseY, bool lmbDown, bool lmbClicked,
                              int sliderId, float uiScale)
    {
        static int s_activeSlider=0;
        char valBuf[32];
        if (fmtMode && strcmp(fmtMode, "%") == 0)
        sprintf_s(valBuf, "%d%%", static_cast<int>(val * 100.0f + 0.5f));
        else if (fmtMode && strcmp(fmtMode, "x") == 0)
        sprintf_s(valBuf, "%.2fx", val);
        else if (fmtMode && strcmp(fmtMode, "m") == 0)
        sprintf_s(valBuf, "%.1fm", val);
        else
        sprintf_s(valBuf, "%.2f", val);
        const float t = float(val-minVal)/float(maxVal-minVal);
        float next = ModuriNav::SettingsRows::slider(pDevice,pFont,name,valBuf,x,y,w,h,t,mouseX,mouseY,lmbDown,lmbClicked,s_activeSlider,sliderId);
        if(next==t) return false;
        sliderDirty = true;
        val = minVal+next*(maxVal-minVal);
        return true;
    }

    bool DrawPillButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text, bool active,
                        float x, float y, float w, float h, float mouseX, float mouseY,
                        bool lmbDown, bool uiClicked, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = active ? COL_ROW_SEL : ((hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN));
        const DWORD borCol = active ? COL_PURPLE : (hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER);
        const float rad = 3.0f * uiScale;

        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hovered);

        if (active)
            DrawUtils::DrawRoundedRect(pDevice, x + 3.0f * uiScale, y + 5.0f * uiScale, 3.0f * uiScale, h - 10.0f * uiScale, 1.5f * uiScale, COL_PURPLE);

        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        if (pFont && text)
            ModuriNav::Text(pFont,nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, active ? COL_TEXT : COL_MUTED);

        return hovered && uiClicked;
    }

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text,
                         float x, float y, float w, float h, float mouseX, float mouseY,
                         bool lmbDown, bool uiClicked, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;

        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hovered);

        if (pFont && text)
        {
            RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            ModuriNav::Text(pFont,nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hovered ? COL_TEXT : COL_TEXT2);
        }
        return hovered && uiClicked;
    }

    void CmdNeon(const char*)
    {
        if (SettingsMenu::IsOpen())
        {
            SettingsMenu::Close();
        }
        else
        {
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Neon);
            SettingsMenu::Open();
        }
    }

    void CmdMods(const char*)
    {
        if (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen(ModuriNav::ModuriTab::Neon))
        {
            SettingsMenu::Close();
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Neon);
        }
        else
        {
            if (HMODULE hMM = GetModuleHandleA("ModManager.asi"))
            {
                using OpenFn = void(*)(float, float);
                if (auto openMM = reinterpret_cast<OpenFn>(ModuriNav::ResumeEntry(hMM)))
                {
                    openMM(-1.0f, -1.0f);
                    return;
                }
            }
            SettingsMenu::Open();
        }
    }

    void TryRegisterSampCommand()
    {
        if (g_sampCmdRegistered || !SampUtils::IsSampAvailable())
            return;

        if (SampUtils::RegisterChatCommand("modneon", CmdNeon))
        {
            SampUtils::RegisterChatCommand("modneons", CmdNeon);
            SampUtils::RegisterChatCommand("neonmod", CmdNeon);
            SampUtils::RegisterChatCommand("mods", CmdMods);
            SampUtils::RegisterChatCommand("moduri", CmdMods);
            g_sampCmdRegistered = true;
        }
    }
}

void SettingsMenu::Initialize()
{
    Config::Load();
    TryRegisterSampCommand();
}

void SettingsMenu::Shutdown()
{
    FlushSliderSettings();
    if (g_isOpen)
    {
        SampUtils::ToggleCursor(false);
        SampUtils::FreezeGameControls(false);
    }
    ReleaseFonts();
    g_isOpen = false;
}

static IDirect3DStateBlock9* g_pMenuSB = nullptr;
static IDirect3DDevice9*     g_menuSbDev = nullptr;

void SettingsMenu::OnLostDevice()
{
    if (g_pMenuSB) { g_pMenuSB->Release(); g_pMenuSB = nullptr; }
    g_menuSbDev = nullptr;
    if (g_pFont)      g_pFont->OnLostDevice();
    if (g_pTitleFont) g_pTitleFont->OnLostDevice();
    if (g_pSmallFont) g_pSmallFont->OnLostDevice();
}

void SettingsMenu::OnResetDevice()
{
    if (g_pFont)      g_pFont->OnResetDevice();
    if (g_pTitleFont) g_pTitleFont->OnResetDevice();
    if (g_pSmallFont) g_pSmallFont->OnResetDevice();
}

void SettingsMenu::Toggle()
{
    if (g_isOpen) Close();
    else Open();
}

void SettingsMenu::Open(float x, float y)
{
    g_winPosX = (x >= 0.0f && y >= 0.0f) ? x : -1.0f;
    g_winPosY = (x >= 0.0f && y >= 0.0f) ? y : -1.0f;
    g_openTick = GetTickCount();
    g_isOpen = true;
    g_dragging = false;
    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Close()
{
    FlushSliderSettings();
    if (!g_isOpen)
        return;
    g_isOpen = false;
    g_dragging = false;
    ReleaseFonts();
    SampUtils::ToggleCursor(false);
    SampUtils::FreezeGameControls(false);
    ModuriNav::NotifyMenuClosed();
}

bool SettingsMenu::IsOpen()
{
    return g_isOpen;
}

bool SettingsMenu::ShouldSuppressEscPause()
{
    return GetTickCount() < g_suppressEscUntilTick;
}

void SettingsMenu::GetPosition(float& x, float& y)
{
    x = g_winPosX;
    y = g_winPosY;
}

void SettingsMenu::SetPosition(float x, float y)
{
    g_winPosX = x;
    g_winPosY = y;
}

extern "C" __declspec(dllexport) void Moduri_OpenNeonSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseNeonSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsNeonSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::Process()
{
    TryRegisterSampCommand();
    const DWORD now = GetTickCount();
    if (!g_isOpen)
        return;

    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
    {
        g_lastActionTick = now;
        g_suppressEscUntilTick = now + 260;
        Close();
        return;
    }

    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Render()
{
    Process();
    if (!g_isOpen)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9* (__cdecl*)()>(0x007F9D50)();
    if (pDevice)
        Render(pDevice);
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    Process();
    if (!g_isOpen || !pDevice)
        return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float uiScale = ModuriNav::Scale(screenW,screenH);

    EnsureFonts(pDevice, uiScale);

    if (g_pMenuSB && g_menuSbDev != pDevice)
    {
        g_pMenuSB->Release();
        g_pMenuSB = nullptr;
        g_menuSbDev = nullptr;
    }
    if (!g_pMenuSB)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &g_pMenuSB)) || !g_pMenuSB)
            return;
        g_menuSbDev = pDevice;
    }
    g_pMenuSB->Capture();

    D3DMATRIX matWorld{}, matView{}, matProj{};
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

    auto cleanupAndExit = [&]() {
        g_pMenuSB->Apply();
        pDevice->SetTransform(D3DTS_WORLD, &matWorld);
        pDevice->SetTransform(D3DTS_VIEW, &matView);
        pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
        pDevice->SetViewport(&vp);
        DrawUtils::InvalidateRwCache();
    };

    D3DVIEWPORT9 screenVp = { 0, 0, static_cast<DWORD>(screenW), static_cast<DWORD>(screenH), 0.0f, 1.0f };
    pDevice->SetViewport(&screenVp);
    DrawUtils::Setup2DRenderState(pDevice);

    POINT pt = { 0, 0 };
    GetCursorPos(&pt);
    HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if (!hGameWnd)
        hGameWnd = GetActiveWindow();
    if (hGameWnd)
        ScreenToClient(hGameWnd, &pt);

    RECT clientRect{};
    if (hGameWnd)
        GetClientRect(hGameWnd, &clientRect);
    const float clientW = static_cast<float>(clientRect.right - clientRect.left);
    const float clientH = static_cast<float>(clientRect.bottom - clientRect.top);
    const float mouseX = static_cast<float>(pt.x) * ((clientW > 0.0f) ? (screenW / clientW) : 1.0f);
    const float mouseY = static_cast<float>(pt.y) * ((clientH > 0.0f) ? (screenH / clientH) : 1.0f);

    const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    static bool s_lmbWasDown = true;
    const bool justOpened = (GetTickCount() - g_openTick < 250);
    const bool lmbClicked = lmbDown && !s_lmbWasDown && !justOpened;
    const bool lmbReleased = !lmbDown && s_lmbWasDown;
    s_lmbWasDown = lmbDown;

    struct ModRailEntry { ModuriNav::ModuriTab tab; const char* name; int icon; };
    const ModRailEntry allModEntries[12] = {
        { ModuriNav::ModuriTab::Hud,        "Card HUD",      0 },
        { ModuriNav::ModuriTab::Minimap,    "Minimap (3D)",  4 },
        { ModuriNav::ModuriTab::Speedo,     "Speedometer",   1 },
        { ModuriNav::ModuriTab::Map,        "Map (M)",       2 },
        { ModuriNav::ModuriTab::Overwatch,  "Overwatch",     3 },
        { ModuriNav::ModuriTab::Dialogs,    "Dialogs",       5 },
        { ModuriNav::ModuriTab::Grass,      "3D Grass",      6 },
        { ModuriNav::ModuriTab::Fixes,      "Police Lights", 7 },
        { ModuriNav::ModuriTab::Neon,       "Neon Lights",   9 },
        { ModuriNav::ModuriTab::Borderless, "Borderless",   10 },
        { ModuriNav::ModuriTab::ModManager, "Mod Commands",  8 },
        { ModuriNav::ModuriTab::LowFps,     "LOW FPS?",      1 }
    };
    std::vector<ModRailEntry> availMods;
    for (const auto& m : allModEntries)
    {
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Neon))
            availMods.push_back(m);
    }

    static int s_resizingEdge = 0;
    static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
    bool railCollapsed = ModuriNav::IsRailCollapsed();
    float colFactor = ModuriNav::GetColWidthFactor();
    const float padX = 14.0f * uiScale;
    const float splitGap = 14.0f * uiScale;
    const float colGap = 12.0f * uiScale;
    const float baseColW = 314.0f;
    float railW = ModuriNav::RailWidth * uiScale;
    float colW = baseColW * colFactor * uiScale;
    float rightAreaOffX = padX + railW + splitGap * 2.0f;
    float rightAreaW = colW * 2.0f + colGap;
    float winW = rightAreaOffX + rightAreaW + padX;
    const float btnH = 50.0f * uiScale;
    const float gap = 12.0f * uiScale;
    const float titleH = 48.0f * uiScale;

    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Neon, 6);
    const float winH =  22.f * uiScale + titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

    if (g_winPosX < 0.0f || g_winPosY < 0.0f || g_winPosX > screenW - 80.0f || g_winPosY > screenH - 80.0f)
    {
        g_winPosX = (screenW - winW) * 0.5f;
        g_winPosY = (screenH - winH) * 0.5f;
    }

    bool resizeHover = false;
    ModuriNav::UpdateWindowResize(
        mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, false,
        padX, splitGap, colGap, baseColW, titleH, uiScale,
        g_winPosX, g_winPosY, winW, winH,
        railCollapsed, colFactor,
        s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
        resizeHover);
    if (s_resizingEdge != 0)
    {
        railW = ModuriNav::RailWidth * uiScale;
        colW = baseColW * colFactor * uiScale;
        rightAreaOffX = padX + railW + splitGap * 2.0f;
        rightAreaW = colW * 2.0f + colGap;
        winW = rightAreaOffX + rightAreaW + padX;
    }

    const float closeAreaW = 42.0f * uiScale;
    const bool inTitleBar = (mouseX >= g_winPosX && mouseX <= g_winPosX + winW - closeAreaW &&
                             mouseY >= g_winPosY && mouseY <= g_winPosY + titleH);

    if (lmbClicked && inTitleBar && s_resizingEdge == 0)
    {
        g_dragging = false;
        g_dragOffX = mouseX - g_winPosX;
        g_dragOffY = mouseY - g_winPosY;
    }
    if (lmbReleased) g_dragging = false;
    if (g_dragging && lmbDown)
    {
        g_winPosX = mouseX - g_dragOffX;
        g_winPosY = mouseY - g_dragOffY;
    }
    g_winPosX = 0.f;
    g_winPosY = (std::max)(0.f,(std::min)(38.f*uiScale,screenH-winH));

    const float winX = g_winPosX;
    const float winY = g_winPosY;
    const bool uiClicked = lmbClicked && !g_dragging && (s_resizingEdge == 0);
    const bool uiDown = lmbDown && !g_dragging && (s_resizingEdge == 0);
    if (!lmbDown && FlushSliderSettings()) ShowToast("Saved");

    // Window shadow & Dark OLED background (no background dimming)
    ModuriNav::Background(pDevice,winW,uiScale);



    // Header Title (unified across all /mods plugins)
    RECT rcTitle = {
        static_cast<LONG>(winX + 326.0f * uiScale),
        static_cast<LONG>(winY),
        static_cast<LONG>(winX + winW - closeAreaW),
        static_cast<LONG>(winY + titleH)
    };
    if (g_pTitleFont)
        ModuriNav::Text(g_pTitleFont,nullptr, "Settings - Neon Lights", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    // Close (X) button
    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaW * 0.5f, winY + titleH * 0.5f, 6.0f * uiScale, 1.8f * uiScale, closeHover ? 0xFFFFFFFF : COL_MUTED);
    if (closeHover && uiClicked)
    {
        Close();
        cleanupAndExit();
        return;
    }

    // Dividers

    const float sepX = winX + padX + railW + splitGap;
    DrawUtils::DrawFilledBox(pDevice, sepX, winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

    const float secLabelY = winY + titleH + 8.0f * uiScale;
    const float rowsTopY  = secLabelY + 22.0f * uiScale;
    const float rx        = winX + padX;
    const float rightX    = winX + rightAreaOffX;
    const float col1X     = rightX;
    const float col2X     = rightX + colW + colGap;

    bool railToggled = false;
    bool railBtnHovered = false;
    ModuriNav::DrawRailHeader(pDevice, g_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, uiScale, railToggled, railBtnHovered);

    if (g_pSmallFont)
    {

    }

    const char* hoveredRailTip = (!g_dragging && s_resizingEdge == 0 && railBtnHovered)
        ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
        : nullptr;
    float hoveredRailTipCy = secLabelY + 9.0f * uiScale;

    // =========================================================================
    // 1. Left Permanent Mods Navigation Rail (with collapsible More settings)
    // =========================================================================
    if (ModuriNav::DrawLeftRail(
            pDevice, g_pFont, g_pSmallFont, ModuriNav::ModuriTab::Neon,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mouseX, mouseY, uiDown, uiClicked, uiScale,
            DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
            hoveredRailTip, hoveredRailTipCy))
    {
        cleanupAndExit();
        return;
    }

    // =========================================================================
    // 2. Column 1: Underglow Effects & Style
    // =========================================================================
    const float pageWidth = colW * 2.f + colGap;
        const float pageTop = rowsTopY + 22.f * uiScale;
        if (!ModuriNav::SettingsRows::tabs(pDevice, g_pSmallFont, col1X, secLabelY, pageWidth,
            "UNDERGLOW EFFECTS", "TUNING & DIMENSIONS", mouseX, mouseY, uiClicked, uiScale)) {
        float c1y = pageTop;

    if (DrawSnowyToggle(pDevice, g_pFont, "Modern GTA V Underglow", Config::GetEnabled(),
                        col1X, c1y, pageWidth, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetEnabled(!Config::GetEnabled());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // Glow Style 3-pill selector: GTA V | Side Rails | Soft Pool
    {
        const float pillGap = 6.0f * uiScale;
        const float pillW = (pageWidth - pillGap * 2.0f) / 3.0f;
        const int curStyle = Config::GetGlowStyle();
        const char* styleNames[3] = { "Undercar", "Side Tubes", "4-Side" };
        for (int s = 0; s < 3; ++s)
        {
            if (DrawPillButton(pDevice, g_pFont, styleNames[s], curStyle == s,
                               col1X + static_cast<float>(s) * (pillW + pillGap), c1y, pillW, btnH,
                               mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                Config::SetGlowStyle(s);
                Config::Save();
                ShowToast("Saved");
            }
        }
    }
    c1y += btnH + gap;

    if (DrawSnowyToggle(pDevice, g_pFont, "LED Hot Core Strip", Config::GetHotCore(),
                        col1X, c1y, pageWidth, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetHotCore(!Config::GetHotCore());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    if (DrawSnowyToggle(pDevice, g_pFont, "Daytime Auto-Dimming", Config::GetDaytimeDimming(),
                        col1X, c1y, pageWidth, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetDaytimeDimming(!Config::GetDaytimeDimming());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    if (DrawSnowyToggle(pDevice, g_pFont, "Breathing Pulse", Config::GetBreathingPulse(),
                        col1X, c1y, pageWidth, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetBreathingPulse(!Config::GetBreathingPulse());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    if (DrawSnowyToggle(pDevice, g_pFont, "Subtle Wheel Bounce", Config::GetRimBounce(),
                        col1X, c1y, pageWidth, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetRimBounce(!Config::GetRimBounce());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // =========================================================================
    // 3. Column 2: Tuning & Dimensions Sliders
    // =========================================================================
    } else {
        float c2y = pageTop;

    float bright = Config::GetBrightness();
    if (DrawSnowySliderFloat(pDevice, g_pFont, "Brightness", col1X, c2y, pageWidth, btnH,
                             0.20f, 1.80f, bright, "%", mouseX, mouseY, uiDown, uiClicked, 1, uiScale))
    {
        Config::SetBrightness(bright);
    }
    c2y += btnH + gap;

    float widthSp = Config::GetWidthSpread();
    if (DrawSnowySliderFloat(pDevice, g_pFont, "Width Spread", col1X, c2y, pageWidth, btnH,
                             0.75f, 1.60f, widthSp, "x", mouseX, mouseY, uiDown, uiClicked, 2, uiScale))
    {
        Config::SetWidthSpread(widthSp);
    }
    c2y += btnH + gap;

    float lenSp = Config::GetLengthSpread();
    if (DrawSnowySliderFloat(pDevice, g_pFont, "Length Spread", col1X, c2y, pageWidth, btnH,
                             0.55f, 1.25f, lenSp, "x", mouseX, mouseY, uiDown, uiClicked, 3, uiScale))
    {
        Config::SetLengthSpread(lenSp);
    }
    c2y += btnH + gap;

    float coreInt = Config::GetCoreIntensity();
    if (DrawSnowySliderFloat(pDevice, g_pFont, "Core Glow", col1X, c2y, pageWidth, btnH,
                             0.00f, 1.00f, coreInt, "%", mouseX, mouseY, uiDown, uiClicked, 4, uiScale))
    {
        Config::SetCoreIntensity(coreInt);
    }
    c2y += btnH + gap;

    float projD = Config::GetProjectionDepth();
    if (DrawSnowySliderFloat(pDevice, g_pFont, "Ground Depth", col1X, c2y, pageWidth, btnH,
                             1.00f, 4.50f, projD, "m", mouseX, mouseY, uiDown, uiClicked, 5, uiScale))
    {
        Config::SetProjectionDepth(projD);
    }
    c2y += btnH + gap;

    // Color Palette Pill Selector: Modern LED / Vanilla RGB
    {
        const float labelW = (std::min)(120.0f * uiScale, pageWidth * 0.44f);
        RECT rcOpt = { static_cast<LONG>(col1X + 4.0f * uiScale), static_cast<LONG>(c2y), static_cast<LONG>(col1X + labelW - 4.0f * uiScale), static_cast<LONG>(c2y + btnH) };
        if (g_pFont)
            ModuriNav::Text(g_pFont,nullptr, "Color Tone", -1, &rcOpt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        const float pillsAreaX = col1X + labelW;
        const float pillsAreaW = pageWidth - labelW;
        const float pillBtnW   = (pillsAreaW - 6.0f * uiScale) * 0.5f;
        const int curTone = Config::GetColorMode();

        if (DrawPillButton(pDevice, g_pFont, "Modern LED", curTone == 0,
                           pillsAreaX, c2y, pillBtnW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetColorMode(0);
            Config::Save();
            ShowToast("Saved");
        }
        if (DrawPillButton(pDevice, g_pFont, "Vanilla", curTone == 1,
                           pillsAreaX + pillBtnW + 6.0f * uiScale, c2y, pillBtnW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetColorMode(1);
            Config::Save();
            ShowToast("Saved");
        }
    }
    c2y += btnH + gap;

    // =========================================================================
    // 4. Bottom Action Row (Reset to Defaults & Close) + Footer
    // =========================================================================
    }
        const float actionY = pageTop + static_cast<float>(maxRows) * (btnH + gap);
    if (DrawSnowyButton(pDevice, g_pFont, "Reset to Defaults", col1X, actionY, colW, btnH,
                        mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::ResetToDefaults();
        ShowToast("Reset!");
    }

    if (DrawSnowyButton(pDevice, g_pFont, "Close", col2X, actionY, colW, btnH,
                        mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Close();
        cleanupAndExit();
        return;
    }

    const float footY = winY + winH - 28.0f * uiScale;
    RECT rcFoot = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * uiScale) };
    if (g_pSmallFont)
        ModuriNav::Text(g_pSmallFont,nullptr, "Auto-saved to .ini | /modneon  /modneons  /mods", -1, &rcFoot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

    ModuriNav::DrawResizeGripAndTooltip(pDevice, g_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * uiScale, hoveredRailTipCy, uiScale);

    // =========================================================================
    // 5. Toast Notification (Bottom of Screen, Centered, Auto-Sized)
    // =========================================================================
    if (!g_toastText.empty() && (GetTickCount() - g_toastTick < 1000))
    {
        RECT rcCalc = { 0, 0, 0, 0 };
        if (g_pSmallFont)
            ModuriNav::Text(g_pSmallFont,nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float minW  = 120.0f * uiScale;
        const float toastW = (std::max)(minW, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (screenW - toastW) * 0.5f;
        const float toastY = screenH - 60.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_H);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_PURPLE);

        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (g_pSmallFont)
            ModuriNav::Text(g_pSmallFont,nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
    }

    // Custom Vector Cursor on Top
    DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);

    cleanupAndExit();
}
