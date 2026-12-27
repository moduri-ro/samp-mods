#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include "SettingsMenu.h"
#include "Borderless.h"
#include "Config.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "SampUtils.h"
#include "d3d9/device_hooks.h"
#include "../../tools/shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    constexpr DWORD COL_WIN_BG  = D3DCOLOR_ARGB(255, 11, 11, 18);    // #0B0B12 Outer window
    constexpr DWORD COL_PANEL   = D3DCOLOR_ARGB(255, 14, 14, 22);    // #0E0E16 Inner panels / cards
    constexpr DWORD COL_BORDER  = D3DCOLOR_ARGB(255, 35, 35, 47);    // #23232F Borders
    constexpr DWORD COL_BTN     = D3DCOLOR_ARGB(255, 5, 5, 9);       // #050509 Control fill
    constexpr DWORD COL_BTN_H   = D3DCOLOR_ARGB(255, 21, 21, 31);    // #15151F Hover
    constexpr DWORD COL_BTN_ACT = D3DCOLOR_ARGB(255, 26, 26, 38);    // #1A1A26 Active
    constexpr DWORD COL_ROW_SEL = D3DCOLOR_ARGB(255, 21, 21, 29);    // #15151D Selected row
    constexpr DWORD COL_PURPLE  = D3DCOLOR_ARGB(255, 255, 99, 109);  // #8B5CF6 Accent
    constexpr DWORD COL_TEXT    = D3DCOLOR_ARGB(255, 232, 232, 240); // #E8E8F0 Primary text
    constexpr DWORD COL_TEXT2   = D3DCOLOR_ARGB(255, 197, 203, 218); // #C5CBDA Secondary text
    constexpr DWORD COL_MUTED   = D3DCOLOR_ARGB(255, 154, 154, 176); // #9A9AB0 Muted
    constexpr DWORD COL_GREEN   = D3DCOLOR_ARGB(255, 34, 197, 94);   // #22C55E Active
    constexpr DWORD COL_AMBER   = D3DCOLOR_ARGB(255, 245, 158, 11);  // #F59E0B Restart required
    constexpr DWORD COL_RED     = D3DCOLOR_ARGB(255, 239, 68, 68);   // #EF4444 Alert
    constexpr DWORD COL_SHADOW  = D3DCOLOR_ARGB(120, 0, 0, 0);

    bool g_isOpen = false;
    ID3DXFont* g_pFont = nullptr;
    ID3DXFont* g_pTitleFont = nullptr;
    ID3DXFont* g_pSmallFont = nullptr;
    IDirect3DDevice9* g_fontDevice = nullptr;
    int g_curFontH = 0;

    bool g_fontRegistered = false;
    bool g_sampCmdRegistered = false;

    DWORD g_openTick = 0;
    DWORD g_suppressEscUntilTick = 0;

    bool g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;
    float g_winPosX = -1.0f;
    float g_winPosY = -1.0f;

    std::string g_toastText;
    DWORD g_toastTick = 0;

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

    std::string TruncateTextToWidth(ID3DXFont* pFont, const std::string& text, float maxW)
    {
        if (!pFont || text.empty() || maxW <= 8.0f)
            return text;

        RECT rc = { 0, 0, 0, 0 };
        ModuriNav::Text(pFont,nullptr, text.c_str(), -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        if (static_cast<float>(rc.right - rc.left) <= maxW)
            return text;

        std::string trimmed = text;
        while (!trimmed.empty())
        {
            trimmed.pop_back();
            std::string candidate = trimmed + "...";
            RECT r2 = { 0, 0, 0, 0 };
            ModuriNav::Text(pFont,nullptr, candidate.c_str(), -1, &r2, DT_CALCRECT | DT_SINGLELINE, 0);
            if (static_cast<float>(r2.right - r2.left) <= maxW)
                return candidate;
        }
        return "...";
    }

    bool DrawSnowyToggle(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name, bool enabled,
                         float x, float y, float w, float h, float mouseX, float mouseY,
                         bool lmbDown, bool uiClicked, float uiScale)
    {
        return ModuriNav::SettingsRows::option(pDevice,pFont,name,enabled,x,y,w,h,mouseX,mouseY,uiClicked);
    }

    bool DrawPillButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text, bool active,
                        float x, float y, float w, float h, float mouseX, float mouseY,
                        bool lmbDown, bool uiClicked, float uiScale, bool disabled = false)
    {
        const bool hovered = !disabled && (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = disabled ? D3DCOLOR_ARGB(255, 9, 9, 14)
                          : (active ? COL_ROW_SEL : ((hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN)));
        const DWORD borCol = disabled ? D3DCOLOR_ARGB(255, 24, 24, 34)
                           : (active ? COL_PURPLE : (hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER));
        const DWORD txtCol = disabled ? D3DCOLOR_ARGB(255, 78, 78, 98)
                           : (active ? COL_TEXT : COL_MUTED);
        const float rad = 3.0f * uiScale;

        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hovered);

        if (active && !disabled)
            DrawUtils::DrawRoundedRect(pDevice, x + 3.0f * uiScale, y + 5.0f * uiScale, 3.0f * uiScale, h - 10.0f * uiScale, 1.5f * uiScale, COL_PURPLE);

        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        if (pFont && text)
            ModuriNav::Text(pFont,nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, txtCol);

        return hovered && uiClicked;
    }

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text,
                         float x, float y, float w, float h, float mouseX, float mouseY,
                         bool lmbDown, bool uiClicked, float uiScale, bool disabled = false)
    {
        const bool hovered = !disabled && (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = disabled ? D3DCOLOR_ARGB(255, 9, 9, 14)
                          : ((hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN));
        const DWORD borCol = disabled ? D3DCOLOR_ARGB(255, 24, 24, 34)
                           : (hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER);
        const DWORD txtCol = disabled ? D3DCOLOR_ARGB(255, 78, 78, 98)
                           : (hovered ? COL_TEXT : COL_TEXT2);
        const float rad = 3.0f * uiScale;

        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hovered);

        if (pFont && text)
        {
            RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            ModuriNav::Text(pFont,nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, txtCol);
        }
        return hovered && uiClicked;
    }

    void CmdBorderless(const char*)
    {
        if (SettingsMenu::IsOpen())
        {
            SettingsMenu::Close();
        }
        else
        {
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Borderless);
            SettingsMenu::Open();
        }
    }

    void CmdMods(const char*)
    {
        if (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen(ModuriNav::ModuriTab::Borderless))
        {
            SettingsMenu::Close();
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Borderless);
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

        if (SampUtils::RegisterChatCommand("borderless", CmdBorderless))
        {
            SampUtils::RegisterChatCommand("windowed", CmdBorderless);
            SampUtils::RegisterChatCommand("windowmode", CmdBorderless);
            SampUtils::RegisterChatCommand("mods", CmdMods);
            SampUtils::RegisterChatCommand("moduri", CmdMods);
            g_sampCmdRegistered = true;
        }
    }
}

void SettingsMenu::Initialize()
{
    TryRegisterSampCommand();
}

void SettingsMenu::Shutdown()
{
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
    if (!g_isOpen)
        return;
    g_isOpen = false;
    g_dragging = false;
    SampUtils::ToggleCursor(false);
    SampUtils::FreezeGameControls(false);
    ModuriNav::NotifyMenuClosed();
}

bool SettingsMenu::IsOpen() { return g_isOpen; }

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

extern "C" __declspec(dllexport) void Moduri_OpenBorderlessSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseBorderlessSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsBorderlessSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::Process()
{
    TryRegisterSampCommand();
    ModuriWelcome::Update(Config::GetIniPath().c_str());

    if (!g_isOpen)
        return;

    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);

    static bool s_escWasDown = false;
    const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (escDown && !s_escWasDown && (GetTickCount() - g_openTick > 180))
    {
        g_suppressEscUntilTick = GetTickCount() + 350;
        Close();
    }
    s_escWasDown = escDown;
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
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Borderless))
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

    const int minRows = (Config::GetMode() == 0) ? 7 : 5;
    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Borderless, minRows);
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

    // Window shadow & Dark OLED background (no background dimming)
    ModuriNav::Background(pDevice,winW,uiScale);



    // Top 2px purple accent bar


    // Header Title
    RECT rcTitle = {
        static_cast<LONG>(winX + 326.0f * uiScale),
        static_cast<LONG>(winY),
        static_cast<LONG>(winX + winW - closeAreaW),
        static_cast<LONG>(winY + titleH)
    };
    if (g_pTitleFont)
        ModuriNav::Text(g_pTitleFont,nullptr, "Settings - Borderless & Windowed", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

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
            pDevice, g_pFont, g_pSmallFont, ModuriNav::ModuriTab::Borderless,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mouseX, mouseY, uiDown, uiClicked, uiScale,
            DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
            hoveredRailTip, hoveredRailTipCy))
    {
        cleanupAndExit();
        return;
    }

    // =========================================================================
    // 2. Column 1: Display Mode, Windowed Size, Monitor & Hotkey
    // =========================================================================
    const float pageWidth = colW * 2.f + colGap;
        const float pageTop = rowsTopY + 22.f * uiScale;
        if (!ModuriNav::SettingsRows::tabs(pDevice, g_pSmallFont, col1X, secLabelY, pageWidth,
            "DISPLAY MODE", "STATUS", mouseX, mouseY, uiClicked, uiScale)) {
        float c1y = pageTop;

    if (g_pSmallFont)
    {
        RECT warning = {
            static_cast<LONG>(col1X + 2.0f * uiScale),
            static_cast<LONG>(c1y + 3.0f * uiScale),
            static_cast<LONG>(col1X + pageWidth),
            static_cast<LONG>(c1y + btnH)
        };
        ModuriNav::Text(g_pSmallFont,nullptr, "Mods can crash in Fullscreen.\nBorderless is more stable.", -1,
                               &warning, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_AMBER);
    }
    c1y += btnH + gap;

    // Display mode selector
    {
        const float pillGap = 6.0f * uiScale;
        const float pillW = (pageWidth - pillGap * 2.0f) / 3.0f;
        const int curMode = Config::GetMode();
        struct ModeOpt { int val; const char* label; };
        const ModeOpt opts[3] = {
            { 1, "Borderless" },
            { 2, "Windowed" },
            { 0, "Fullscreen" }
        };
        for (int i = 0; i < 3; ++i)
        {
            if (DrawPillButton(pDevice, g_pFont, opts[i].label, curMode == opts[i].val,
                               col1X + static_cast<float>(i) * (pillW + pillGap), c1y, pillW, btnH,
                               mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                Config::SetMode(opts[i].val);
                Config::Save();
                if (Borderless::IsRestartRequired())
                {
                    ShowToast("Saved - Restart game");
                }
                else
                {
                    if (!Borderless::IsRestartRequired())
                        Borderless::ApplyLiveWindowPlacement(true);
                    ShowToast("Saved");
                }
            }
        }
    }
    c1y += btnH + gap;

    // Row 2: Windowed Size presets (only enabled when Mode == 2 "Windowed")
    {
        const bool isWindowedMode = (Config::GetMode() == 2);
        const float pillGap = 6.0f * uiScale;
        const float pillW = (pageWidth - pillGap * 2.0f) / 3.0f;
        const int curPreset = Config::GetWindowedPreset();
        const char* sizeLabels[3] = { "1600x900", "1920x1080", "2560x1440" };
        for (int s = 0; s < 3; ++s)
        {
            if (DrawPillButton(pDevice, g_pSmallFont ? g_pSmallFont : g_pFont, sizeLabels[s], curPreset == s,
                               col1X + static_cast<float>(s) * (pillW + pillGap), c1y, pillW, btnH,
                               mouseX, mouseY, uiDown, uiClicked, uiScale, !isWindowedMode))
            {
                Config::SetWindowedPreset(s);
                Config::Save();
                if (!Borderless::IsRestartRequired())
                    Borderless::ApplyLiveWindowPlacement(true);
                ShowToast("Saved");
            }
        }
    }
    c1y += btnH + gap;

    // Row 3: Monitor selector button (disabled when Fullscreen Off)
    {
        const bool isOff = (Config::GetMode() == 0);
        const int monCount = Borderless::GetMonitorCount();
        const int curMon   = std::clamp(Config::GetMonitorIndex(), 0, monCount - 1);
        std::string monLbl = "Display: " + Borderless::GetMonitorLabel(curMon);
        std::string fitMon = TruncateTextToWidth(g_pFont, monLbl, pageWidth - 24.0f * uiScale);
        if (DrawSnowyButton(pDevice, g_pFont, fitMon.c_str(), col1X, c1y, pageWidth, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale, isOff))
        {
            if (monCount > 1)
            {
                const int nextMon = (curMon + 1) % monCount;
                Config::SetMonitorIndex(nextMon);
                Config::Save();
                if (!Borderless::IsRestartRequired())
                    Borderless::ApplyLiveWindowPlacement(true);
                ShowToast("Monitor switched");
            }
            else
            {
                ShowToast("Single monitor detected");
            }
        }
    }
    c1y += btnH + gap;

    if (Config::GetMode() == 2 && g_pFont && g_pSmallFont)
    {
        const float rowH = btnH + gap;
        const float textX = col1X + 184.0f * uiScale;
        auto shortcut = [&](const char* first, const char* second, const char* third,
                            const char* title, const char* detail) {
            float x = col1X + 6.0f * uiScale;
            const float y = c1y + (rowH - 24.0f * uiScale) * 0.5f;
            for (const char* key : {first, second, third})
            {
                if (!key) continue;
                RECT size{};
                ModuriNav::Text(g_pFont, nullptr, key, -1, &size, DT_CALCRECT | DT_SINGLELINE, 0);
                const float w = (std::max)(26.0f * uiScale, size.right - size.left + 14.0f * uiScale);
                const float h = 24.0f * uiScale;
                DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, 3.0f * uiScale, 0xFF181924);
                DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, 3.0f * uiScale, uiScale, 0xFF303244);
                RECT cap{LONG(x), LONG(y), LONG(x + w), LONG(y + h)};
                ModuriNav::Text(g_pFont, nullptr, key, -1, &cap,
                                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, ModuriNav::Accent);
                x += w + 4.0f * uiScale;
            }
            RECT label{LONG((std::max)(textX, x + 6.0f * uiScale)), LONG(c1y + 2.0f * uiScale),
                       LONG(col1X + pageWidth), LONG(c1y + 25.0f * uiScale)};
            RECT hint{label.left, label.bottom, label.right, LONG(c1y + rowH)};
            ModuriNav::Text(g_pFont, nullptr, title, -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
            ModuriNav::Text(g_pSmallFont, nullptr, detail, -1, &hint, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
            c1y += rowH;
            DrawUtils::DrawFilledBox(pDevice, col1X + 4.0f * uiScale, c1y, pageWidth - 8.0f * uiScale, 1.0f, 0xFF1E1E28);
        };
        shortcut("Alt", "Space", nullptr, "Move window", "Press M, move with arrows, then Enter.");
        shortcut("Ctrl", "Left Alt", "U", "Release cursor", "Click inside the game to lock it again.");
        if (Config::GetAltEnterHotkey() && Config::GetStartupMode() != 0 && bm::IsShaderProxyActive())
            shortcut("Alt", "Enter", nullptr, "Switch display mode", "Toggle Windowed and Borderless.");
    }

    // Prominent warning when Fullscreen (Mode=0) is selected
    if (Config::GetMode() == 0)
    {
        const char* warnHdr  = "WARNING: Fullscreen + Proper Shaders";
        const char* warnBody = "The game may stop starting in Fullscreen (known Proper Shaders issue). Restart required to apply.\nIf it stops starting, edit this file and set Mode=1:";
        const char* pathDir  = "modloader\\ASI mods (by moduri.ro)\\Borderless\\";
        const char* pathFile = "Borderless.ini";
        const char* pathVal  = "  ->  Mode=1";

        const float padL = 16.0f * uiScale;
        const float padR = 14.0f * uiScale;
        const float innerW = pageWidth - padL - padR;
        float bodyH = 42.0f * uiScale;
        float dirW = 0.0f, fileW = 0.0f, valW = 0.0f, lineH = 20.0f * uiScale;
        if (g_pSmallFont)
        {
            RECT rcCalc = { 0, 0, static_cast<LONG>(innerW), 0 };
            ModuriNav::Text(g_pSmallFont, nullptr, warnBody, -1, &rcCalc, DT_CALCRECT | DT_LEFT | DT_TOP | DT_WORDBREAK, 0);
            bodyH = static_cast<float>(rcCalc.bottom - rcCalc.top);

            auto measureSingle = [&](const char* s, float& outW) {
                RECT r = { 0, 0, 0, 0 };
                g_pSmallFont->DrawTextA(nullptr, s, -1, &r, DT_CALCRECT | DT_SINGLELINE, 0);
                outW = static_cast<float>(r.right - r.left);
                lineH = (std::max)(lineH, static_cast<float>(r.bottom - r.top));
            };
            measureSingle(pathDir, dirW);
            measureSingle(pathFile, fileW);
            measureSingle(pathVal, valW);
        }

        const float pillPadX = 10.0f * uiScale;
        const float pillPadY = 6.0f * uiScale;
        const bool  twoLinePill = (dirW + fileW + valW > innerW - pillPadX * 2.0f);
        const float pillH = twoLinePill ? (lineH * 2.0f + pillPadY * 2.0f + 2.0f * uiScale)
                                        : (lineH + pillPadY * 2.0f);

        const float hdrH  = 24.0f * uiScale;
        const float cardH = (std::max)(112.0f * uiScale, 10.0f * uiScale + hdrH + 5.0f * uiScale + bodyH + 8.0f * uiScale + pillH + 12.0f * uiScale);
        const float rad   = 3.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, col1X, c1y, pageWidth, cardH, rad, D3DCOLOR_ARGB(220, 38, 16, 18));
        DrawUtils::DrawRoundedBorder(pDevice, col1X, c1y, pageWidth, cardH, rad, 1.0f * uiScale, D3DCOLOR_ARGB(185, 245, 158, 11));
        DrawUtils::DrawFilledBox(pDevice, col1X, c1y + 1.0f, 4.0f * uiScale, cardH - 2.0f, COL_RED);

        if (g_pFont)
        {
            RECT rcHdr = {
                static_cast<LONG>(col1X + padL),
                static_cast<LONG>(c1y + 10.0f * uiScale),
                static_cast<LONG>(col1X + pageWidth - padR),
                static_cast<LONG>(c1y + 10.0f * uiScale + hdrH)
            };
            ModuriNav::Text(g_pFont, nullptr, warnHdr, -1, &rcHdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_AMBER);
        }
        const float bodyY = c1y + 10.0f * uiScale + hdrH + 5.0f * uiScale;
        if (g_pSmallFont)
        {
            RECT rcBody = {
                static_cast<LONG>(col1X + padL),
                static_cast<LONG>(bodyY),
                static_cast<LONG>(col1X + pageWidth - padR),
                static_cast<LONG>(bodyY + bodyH + 4.0f * uiScale)
            };
            ModuriNav::Text(g_pSmallFont, nullptr, warnBody, -1, &rcBody, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT);
        }

        // Highlighted path box with colored filename + Mode=1
        const float pillX = col1X + padL;
        const float pillY = bodyY + bodyH + 8.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, pillX, pillY, innerW, pillH, 3.0f * uiScale, D3DCOLOR_ARGB(225, 12, 13, 20));
        DrawUtils::DrawRoundedBorder(pDevice, pillX, pillY, innerW, pillH, 3.0f * uiScale, 1.0f * uiScale, D3DCOLOR_ARGB(90, 255, 255, 255));

        if (g_pSmallFont)
        {
            const DWORD colFile = D3DCOLOR_ARGB(255, 56, 189, 248);  // #38BDF8 Bright sky blue for Borderless.ini
            const float tx = pillX + pillPadX;
            const float ty1 = pillY + pillPadY;

            RECT rcDir = { static_cast<LONG>(tx), static_cast<LONG>(ty1), static_cast<LONG>(pillX + innerW - pillPadX), static_cast<LONG>(ty1 + lineH) };
            g_pSmallFont->DrawTextA(nullptr, pathDir, -1, &rcDir, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);

            if (!twoLinePill)
            {
                RECT rcFile = { static_cast<LONG>(tx + dirW), static_cast<LONG>(ty1), static_cast<LONG>(pillX + innerW), static_cast<LONG>(ty1 + lineH) };
                g_pSmallFont->DrawTextA(nullptr, pathFile, -1, &rcFile, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, colFile);

                RECT rcVal = { static_cast<LONG>(tx + dirW + fileW), static_cast<LONG>(ty1), static_cast<LONG>(pillX + innerW), static_cast<LONG>(ty1 + lineH) };
                g_pSmallFont->DrawTextA(nullptr, pathVal, -1, &rcVal, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_GREEN);
            }
            else
            {
                const float ty2 = ty1 + lineH + 2.0f * uiScale;
                RECT rcFile = { static_cast<LONG>(tx), static_cast<LONG>(ty2), static_cast<LONG>(pillX + innerW), static_cast<LONG>(ty2 + lineH) };
                g_pSmallFont->DrawTextA(nullptr, pathFile, -1, &rcFile, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, colFile);

                RECT rcVal = { static_cast<LONG>(tx + fileW), static_cast<LONG>(ty2), static_cast<LONG>(pillX + innerW), static_cast<LONG>(ty2 + lineH) };
                g_pSmallFont->DrawTextA(nullptr, pathVal, -1, &rcVal, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_GREEN);
            }
        }
    }

    // =========================================================================
    // 3. Column 2: Status / Restart Notice Card
    //    (UnlockFps & Alt+Enter stay enabled by default via Borderless.ini)
    // =========================================================================
    } else {
        float c2y = pageTop;

    // Status / Restart Notice Card
    {
        const int cardRows = 4;
        const float cardY = c2y;
        const float cardH = static_cast<float>(cardRows) * (btnH + gap) - gap;
        const bool restartReq = Borderless::IsRestartRequired();

        const DWORD cardBg  = restartReq ? D3DCOLOR_ARGB(255, 28, 22, 12) : COL_PANEL;
        const DWORD cardBor = restartReq ? D3DCOLOR_ARGB(195, 245, 158, 11) : COL_BORDER;
        const DWORD hdrCol  = restartReq ? COL_AMBER : COL_GREEN;

        ModuriNav::SettingsRows::line(pDevice,col1X,cardY,pageWidth,cardH);

        DrawUtils::DrawRoundedRect(pDevice, col1X + 14.0f * uiScale, cardY + 16.0f * uiScale,
                                   10.0f * uiScale, 10.0f * uiScale, 5.0f * uiScale, hdrCol);

        int deskW = 1920, deskH = 1080;
        Borderless::GetCurrentDesktopSize(deskW, deskH);

        char hdrBuf[64];
        char bodyBuf[180];
        if (restartReq)
        {
            sprintf_s(hdrBuf, "Game Restart Required");
            sprintf_s(bodyBuf, "Restart GTA SA / SA-MP to apply the selected display mode.");
        }
        else if (Config::GetStartupMode() == 0)
        {
            sprintf_s(hdrBuf, "Exclusive Fullscreen Active");
            sprintf_s(bodyBuf, "Select Borderless or Windowed and restart to switch modes.");
        }
        else
        {
            const bool hasProper = bm::IsShaderProxyActive();
            sprintf_s(hdrBuf, "Active (%dx%d Native)", deskW, deskH);
            sprintf_s(bodyBuf, hasProper
                ? "100%% compatible with Proper Shaders. Borderless <-> Windowed switches apply live."
                : "Standalone mode: changing to Windowed or Fullscreen requires a game restart.");
        }

        if (g_pFont)
        {
            RECT rcH = { static_cast<LONG>(col1X + 32.0f * uiScale), static_cast<LONG>(cardY + 9.0f * uiScale), static_cast<LONG>(col1X + pageWidth - 12.0f * uiScale), static_cast<LONG>(cardY + 33.0f * uiScale) };
            ModuriNav::Text(g_pFont,nullptr, hdrBuf, -1, &rcH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hdrCol);
        }
        if (g_pSmallFont)
        {
            RECT rcB = { static_cast<LONG>(col1X + 14.0f * uiScale), static_cast<LONG>(cardY + 36.0f * uiScale), static_cast<LONG>(col1X + pageWidth - 14.0f * uiScale), static_cast<LONG>(cardY + cardH - 6.0f * uiScale) };
            ModuriNav::Text(g_pSmallFont,nullptr, bodyBuf, -1, &rcB, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
        }
    }

    // =========================================================================
    // 4. Bottom Action Row (Reset to Defaults & Close) + Footer
    // =========================================================================
    }
        const float actionY = pageTop + static_cast<float>(maxRows) * (btnH + gap);
    if (DrawSnowyButton(pDevice, g_pFont, "Reset to Defaults", col1X, actionY, colW, btnH,
                        mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::ResetToDefaults();
        if (!Borderless::IsRestartRequired())
        {
            Borderless::ApplyLiveWindowPlacement(true);
            Borderless::ApplyUnlockFpsLive();
        }
        ShowToast(Borderless::IsRestartRequired() ? "Reset - Restart game" : "Reset!");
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
        ModuriNav::Text(g_pSmallFont,nullptr, "Auto-saved to .ini | /borderless  /mods", -1, &rcFoot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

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
