#include "SettingsMenu.h"
#include "Config.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

bool SettingsMenu::s_isOpen = false;
ID3DXFont* SettingsMenu::s_pFont = nullptr;
ID3DXFont* SettingsMenu::s_pTitleFont = nullptr;
ID3DXFont* SettingsMenu::s_pSmallFont = nullptr;

namespace
{
    constexpr DWORD COL_WIN_BG    = D3DCOLOR_ARGB(255, 11, 11, 18);   // #0B0B12 Outer window
    constexpr DWORD COL_PANEL     = D3DCOLOR_ARGB(255, 14, 14, 22);   // #0E0E16 Inner panels / cards
    constexpr DWORD COL_BORDER    = D3DCOLOR_ARGB(255, 35, 35, 47);   // #23232F Window/card borders
    constexpr DWORD COL_LINE      = D3DCOLOR_ARGB(255, 35, 35, 43);   // #23232B Dividers
    constexpr DWORD COL_BTN       = D3DCOLOR_ARGB(255, 5, 5, 9);      // #050509 Control fill
    constexpr DWORD COL_BTN_H     = D3DCOLOR_ARGB(255, 21, 21, 31);   // #15151F Button hover
    constexpr DWORD COL_BTN_ACT   = D3DCOLOR_ARGB(255, 26, 26, 38);   // #1A1A26 Button active
    constexpr DWORD COL_ROW_SEL   = D3DCOLOR_ARGB(255, 21, 21, 29);   // #15151D Selected row
    constexpr DWORD COL_ROW_HOV   = D3DCOLOR_ARGB(255, 16, 16, 26);   // #10101A Row hover
    constexpr DWORD COL_PURPLE    = D3DCOLOR_ARGB(255, 139, 92, 246); // #8B5CF6 Purple accent
    constexpr DWORD COL_PURPLE_H  = D3DCOLOR_ARGB(255, 167, 139, 250); // #A78BFA Purple hover
    constexpr DWORD COL_TEXT      = D3DCOLOR_ARGB(255, 232, 232, 240); // #E8E8F0 Primary text
    constexpr DWORD COL_TEXT2     = D3DCOLOR_ARGB(255, 197, 203, 218); // #C5CBDA Secondary text
    constexpr DWORD COL_MUTED     = D3DCOLOR_ARGB(255, 154, 154, 176); // #9A9AB0 Muted labels
    constexpr DWORD COL_THUMB     = D3DCOLOR_ARGB(255, 59, 59, 94);   // #3B3B5E Slider thumb
    constexpr DWORD COL_THUMB_H   = D3DCOLOR_ARGB(255, 78, 78, 122);  // #4E4E7A Slider thumb hover
    constexpr DWORD COL_GREEN     = D3DCOLOR_ARGB(255, 34, 197, 94);   // #22C55E Success/enabled
    constexpr DWORD COL_RED       = D3DCOLOR_ARGB(255, 239, 68, 68);   // #EF4444 Reset/close hover
    constexpr DWORD COL_SHADOW    = D3DCOLOR_ARGB(120, 0, 0, 0);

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

    void ShowToast(const char* text)
    {
        g_toastText = text ? text : "";
        g_toastTick = GetTickCount();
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
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        RECT rc = { static_cast<LONG>(x + 14.0f * uiScale), static_cast<LONG>(y), static_cast<LONG>(x + w - 54.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont && name)
            pFont->DrawTextA(nullptr, name, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        // Toggle switch pill on right
        const float swW = 38.0f * uiScale;
        const float swH = 20.0f * uiScale;
        const float swX = x + w - swW - 12.0f * uiScale;
        const float swY = y + (h - swH) * 0.5f;
        const float swRad = swH * 0.5f;

        const DWORD pillBg = enabled ? COL_PURPLE : D3DCOLOR_ARGB(255, 24, 24, 34);
        DrawUtils::DrawRoundedRect(pDevice, swX, swY, swW, swH, swRad, pillBg);
        DrawUtils::DrawRoundedBorder(pDevice, swX, swY, swW, swH, swRad, 1.0f * uiScale, enabled ? COL_PURPLE : COL_BORDER);

        const float dotSz = swH - 4.0f * uiScale;
        const float dotX = enabled ? (swX + swW - dotSz - 2.0f * uiScale) : (swX + 2.0f * uiScale);
        const float dotY = swY + 2.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, dotX, dotY, dotSz, dotSz, dotSz * 0.5f, 0xFFFFFFFF);

        return hovered && uiClicked;
    }

    bool DrawSnowySliderFloat(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name,
                              float x, float y, float w, float h, float minVal, float maxVal, float& val,
                              const char* suffix, float mouseX, float mouseY, bool lmbDown, bool lmbClicked,
                              int sliderId, float uiScale)
    {
        float labelW = 120.0f * uiScale;
        if (pFont && name)
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, name, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            labelW = (std::max)(labelW, textW + 10.0f * uiScale);
        }
        labelW = (std::min)(labelW, w * 0.46f);

        RECT rcName = { static_cast<LONG>(x + 4.0f * uiScale), static_cast<LONG>(y), static_cast<LONG>(x + labelW - 4.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont && name)
            pFont->DrawTextA(nullptr, name, -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float trackX = x + labelW;
        const float trackW = w - labelW;
        const float thumbW = 38.0f * uiScale;

        const bool hovered = (mouseX >= trackX && mouseX <= trackX + trackW && mouseY >= y && mouseY <= y + h);
        static int s_activeSlider = 0;
        if (hovered && lmbClicked && s_activeSlider == 0)
            s_activeSlider = sliderId;

        bool changed = false;
        if (s_activeSlider == sliderId)
        {
            if (lmbDown)
            {
                const float usableW = trackW - thumbW;
                const float pct = std::clamp((usableW > 0.0f) ? ((mouseX - (trackX + thumbW * 0.5f)) / usableW) : 0.0f, 0.0f, 1.0f);
                const float newVal = minVal + pct * (maxVal - minVal);
                if (fabsf(newVal - val) > 0.005f)
                {
                    val = std::clamp(newVal, minVal, maxVal);
                    changed = true;
                }
            }
            else
            {
                s_activeSlider = 0;
                Config::Save();
                ShowToast("Saved");
            }
        }

        const bool isActive = (s_activeSlider == sliderId);
        const DWORD trackBor = (hovered || isActive) ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, trackX, y, trackW, h, rad, COL_BTN);
        DrawUtils::DrawRoundedBorder(pDevice, trackX, y, trackW, h, rad, 1.0f * uiScale, trackBor);

        const float t = std::clamp((val - minVal) / (maxVal - minVal), 0.0f, 1.0f);
        const float fillW = t * (trackW - 2.0f);
        if (fillW > 2.0f)
        {
            DrawUtils::DrawRoundedRect(pDevice, trackX + 1.0f, y + 1.0f, fillW, h - 2.0f, rad, D3DCOLOR_ARGB(60, 139, 92, 246));
        }

        const float thumbX = trackX + 1.0f + t * (trackW - thumbW - 2.0f);
        DrawUtils::DrawRoundedRect(pDevice, thumbX, y + 1.0f, thumbW, h - 2.0f, 2.0f * uiScale, (hovered || isActive) ? COL_THUMB_H : COL_THUMB);

        char valBuf[32];
        if (suffix && strcmp(suffix, "x") == 0)
            sprintf_s(valBuf, "%.1fx", val);
        else if (suffix && strcmp(suffix, "m") == 0)
            sprintf_s(valBuf, "%.1fm", val);
        else
            sprintf_s(valBuf, "%.2f%s", val, suffix ? suffix : "");

        RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(y), static_cast<LONG>(trackX + trackW), static_cast<LONG>(y + h) };
        if (pFont)
            pFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        return changed;
    }

    bool DrawSnowySliderInt(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name,
                            float x, float y, float w, float h, int minVal, int maxVal, int& val,
                            const char* suffix, float mouseX, float mouseY, bool lmbDown, bool lmbClicked,
                            int sliderId, float uiScale)
    {
        float labelW = 120.0f * uiScale;
        if (pFont && name)
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, name, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            labelW = (std::max)(labelW, textW + 10.0f * uiScale);
        }
        labelW = (std::min)(labelW, w * 0.46f);

        RECT rcName = { static_cast<LONG>(x + 4.0f * uiScale), static_cast<LONG>(y), static_cast<LONG>(x + labelW - 4.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont && name)
            pFont->DrawTextA(nullptr, name, -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float trackX = x + labelW;
        const float trackW = w - labelW;
        const float thumbW = 38.0f * uiScale;

        const bool hovered = (mouseX >= trackX && mouseX <= trackX + trackW && mouseY >= y && mouseY <= y + h);
        static int s_activeSlider = 0;
        if (hovered && lmbClicked && s_activeSlider == 0)
            s_activeSlider = sliderId;

        bool changed = false;
        if (s_activeSlider == sliderId)
        {
            if (lmbDown)
            {
                const float usableW = trackW - thumbW;
                const float pct = std::clamp((usableW > 0.0f) ? ((mouseX - (trackX + thumbW * 0.5f)) / usableW) : 0.0f, 0.0f, 1.0f);
                const int newVal = minVal + static_cast<int>(pct * static_cast<float>(maxVal - minVal) + 0.5f);
                if (newVal != val)
                {
                    val = std::clamp(newVal, minVal, maxVal);
                    changed = true;
                }
            }
            else
            {
                s_activeSlider = 0;
                Config::Save();
                ShowToast("Saved");
            }
        }

        const bool isActive = (s_activeSlider == sliderId);
        const DWORD trackBor = (hovered || isActive) ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, trackX, y, trackW, h, rad, COL_BTN);
        DrawUtils::DrawRoundedBorder(pDevice, trackX, y, trackW, h, rad, 1.0f * uiScale, trackBor);

        const float t = std::clamp(static_cast<float>(val - minVal) / static_cast<float>(maxVal - minVal), 0.0f, 1.0f);
        const float fillW = t * (trackW - 2.0f);
        if (fillW > 2.0f)
        {
            DrawUtils::DrawRoundedRect(pDevice, trackX + 1.0f, y + 1.0f, fillW, h - 2.0f, rad, D3DCOLOR_ARGB(60, 139, 92, 246));
        }

        const float thumbX = trackX + 1.0f + t * (trackW - thumbW - 2.0f);
        DrawUtils::DrawRoundedRect(pDevice, thumbX, y + 1.0f, thumbW, h - 2.0f, 2.0f * uiScale, (hovered || isActive) ? COL_THUMB_H : COL_THUMB);

        char valBuf[32];
        sprintf_s(valBuf, "%d%s", val, suffix ? suffix : "");
        RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(y), static_cast<LONG>(trackX + trackW), static_cast<LONG>(y + h) };
        if (pFont)
            pFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        return changed;
    }

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text,
                         float x, float y, float w, float h, float mouseX, float mouseY,
                         bool lmbDown, bool uiClicked, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        if (pFont && text)
        {
            RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            pFont->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hovered ? COL_TEXT : COL_TEXT2);
        }
        return hovered && uiClicked;
    }

    bool DrawPillButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text, bool active,
                        float x, float y, float w, float h, float mouseX, float mouseY,
                        bool lmbDown, bool uiClicked, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = active ? COL_ROW_SEL : ((hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN));
        const DWORD borCol = active ? COL_PURPLE : (hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER);
        const float rad = 3.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        if (active)
        {
            DrawUtils::DrawRoundedRect(pDevice, x + 3.0f * uiScale, y + 5.0f * uiScale, 3.0f * uiScale, h - 10.0f * uiScale, 1.5f * uiScale, COL_PURPLE);
        }

        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        if (pFont && text)
            pFont->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, active ? COL_TEXT : COL_MUTED);

        return hovered && uiClicked;
    }

    void CmdFixes(const char*)
    {
        if (SettingsMenu::IsOpen())
        {
            SettingsMenu::Close();
        }
        else
        {
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Fixes);
            SettingsMenu::Open();
        }
    }

    void CmdMods(const char*)
    {
        if (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen(ModuriNav::ModuriTab::Fixes))
        {
            SettingsMenu::Close();
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Fixes);
        }
        else
        {
            if (HMODULE hMM = GetModuleHandleA("ModManager.asi"))
            {
                using OpenFn = void(*)(float, float);
                if (auto openMM = reinterpret_cast<OpenFn>(GetProcAddress(hMM, "Moduri_OpenModManagerSettings")))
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

        if (SampUtils::RegisterChatCommand("policelights", CmdFixes))
        {
            SampUtils::RegisterChatCommand("lights", CmdFixes);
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
    if (s_isOpen)
    {
        SampUtils::ToggleCursor(false);
        SampUtils::FreezeGameControls(false);
    }
    ReleaseFonts();
    s_isOpen = false;
}

void SettingsMenu::Toggle()
{
    if (s_isOpen) Close();
    else Open();
}

void SettingsMenu::Open(float x, float y)
{
    g_winPosX = (x >= 0.0f && y >= 0.0f) ? x : -1.0f;
    g_winPosY = (x >= 0.0f && y >= 0.0f) ? y : -1.0f;
    g_openTick = GetTickCount();
    s_isOpen = true;
    g_dragging = false;
    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Close()
{
    if (!s_isOpen)
        return;
    s_isOpen = false;
    g_dragging = false;

    ReleaseFonts();
    SampUtils::ToggleCursor(false);
    SampUtils::FreezeGameControls(false);
}

bool SettingsMenu::IsOpen()
{
    return s_isOpen;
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

extern "C" __declspec(dllexport) void Moduri_OpenFixesSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenPoliceLightsSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseFixesSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) void Moduri_ClosePoliceLightsSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsFixesSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

extern "C" __declspec(dllexport) bool Moduri_IsPoliceLightsSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
{
    if (!pDevice) return;

    if (!g_fontRegistered)
    {
        g_fontRegistered = ModuriFont::EnsureInterLoaded();
    }

    const int targetMainH  = std::clamp(static_cast<int>(21.0f * uiScale + 0.5f), 13, 70);
    const int targetTitleH = std::clamp(static_cast<int>(24.0f * uiScale + 0.5f), 15, 80);
    const int targetSmallH = std::clamp(static_cast<int>(17.0f * uiScale + 0.5f), 11, 60);

    static int s_curFontH = 0;
    if (s_pFont && s_curFontH != targetMainH)
        ReleaseFonts();
    s_curFontH = targetMainH;

    const char* face = g_fontRegistered ? "Inter" : "Segoe UI";
    auto mkFont = [&](int h, UINT w, ID3DXFont** out) {
        if (*out) return;
        D3DXCreateFontA(pDevice, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, out);
        if (!*out)
            D3DXCreateFontA(pDevice, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", out);
    };

    mkFont(targetMainH, FW_NORMAL, &s_pFont);
    mkFont(targetTitleH, FW_SEMIBOLD, &s_pTitleFont);
    mkFont(targetSmallH, FW_NORMAL, &s_pSmallFont);
}

void SettingsMenu::ReleaseFonts()
{
    if (s_pFont)      { s_pFont->Release();      s_pFont = nullptr; }
    if (s_pTitleFont) { s_pTitleFont->Release(); s_pTitleFont = nullptr; }
    if (s_pSmallFont) { s_pSmallFont->Release(); s_pSmallFont = nullptr; }
}

static IDirect3DStateBlock9* s_pMenuSB = nullptr;
static IDirect3DDevice9*     s_menuSbDev = nullptr;

void SettingsMenu::OnLostDevice()
{
    if (s_pMenuSB) { s_pMenuSB->Release(); s_pMenuSB = nullptr; }
    s_menuSbDev = nullptr;
    if (s_pFont)      s_pFont->OnLostDevice();
    if (s_pTitleFont) s_pTitleFont->OnLostDevice();
    if (s_pSmallFont) s_pSmallFont->OnLostDevice();
}

void SettingsMenu::OnResetDevice()
{
    if (s_pFont)      s_pFont->OnResetDevice();
    if (s_pTitleFont) s_pTitleFont->OnResetDevice();
    if (s_pSmallFont) s_pSmallFont->OnResetDevice();
}

void SettingsMenu::Process()
{
    TryRegisterSampCommand();
    ModuriWelcome::Update(Config::GetIniPath());
    const DWORD now = GetTickCount();
    if (!s_isOpen)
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
    if (!s_isOpen)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9* (__cdecl*)()>(0x007F9D50)();
    if (pDevice)
        Render(pDevice);
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    Process();
    if (!s_isOpen || !pDevice)
        return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float uiScale = std::clamp(screenH / 1080.0f, 0.65f, 3.5f);

    EnsureFonts(pDevice, uiScale);

    if (s_pMenuSB && s_menuSbDev != pDevice)
    {
        s_pMenuSB->Release();
        s_pMenuSB = nullptr;
        s_menuSbDev = nullptr;
    }
    if (!s_pMenuSB)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &s_pMenuSB)) || !s_pMenuSB)
            return;
        s_menuSbDev = pDevice;
    }
    s_pMenuSB->Capture();

    D3DMATRIX matWorld{}, matView{}, matProj{};
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

    auto cleanupAndExit = [&]() {
        s_pMenuSB->Apply();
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
        { ModuriNav::ModuriTab::Hud,       "Card HUD",     0 },
        { ModuriNav::ModuriTab::Minimap,   "Minimap (3D)", 4 },
        { ModuriNav::ModuriTab::Speedo,    "Speedometer",  1 },
        { ModuriNav::ModuriTab::Map,       "Map (M)",      2 },
        { ModuriNav::ModuriTab::Overwatch, "Overwatch",    3 },
        { ModuriNav::ModuriTab::Dialogs,   "Dialogs",      5 },
        { ModuriNav::ModuriTab::Grass,     "3D Grass",     6 },
        { ModuriNav::ModuriTab::Fixes,      "Police Lights", 7 },
        { ModuriNav::ModuriTab::Neon,       "Neon Lights",   9 },
        { ModuriNav::ModuriTab::Borderless, "Borderless",   10 },
        { ModuriNav::ModuriTab::ModManager, "Mod Commands",  8 },
        { ModuriNav::ModuriTab::LowFps,     "LOW FPS?",      1 }
    };
    std::vector<ModRailEntry> availMods;
    for (const auto& m : allModEntries)
    {
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Fixes))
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
    float railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
    float colW = baseColW * colFactor * uiScale;
    float rightAreaOffX = padX + railW + splitGap * 2.0f;
    float rightAreaW = colW * 2.0f + colGap;
    float winW = rightAreaOffX + rightAreaW + padX;
    const float btnH = 42.0f * uiScale;
    const float gap = 9.0f * uiScale;
    const float titleH = 48.0f * uiScale;

    const int colRows = 8;
    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Fixes, colRows);
    const float winH = titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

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
        railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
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
        g_dragging = true;
        g_dragOffX = mouseX - g_winPosX;
        g_dragOffY = mouseY - g_winPosY;
    }
    if (lmbReleased) g_dragging = false;
    if (g_dragging && lmbDown)
    {
        g_winPosX = mouseX - g_dragOffX;
        g_winPosY = mouseY - g_dragOffY;
    }
    g_winPosX = std::clamp(g_winPosX, 4.0f, (std::max)(4.0f, screenW - winW - 4.0f));
    g_winPosY = std::clamp(g_winPosY, 4.0f, (std::max)(4.0f, screenH - winH - 4.0f));

    const float winX = g_winPosX;
    const float winY = g_winPosY;
    const bool uiClicked = lmbClicked && !g_dragging && (s_resizingEdge == 0);
    const bool uiDown = lmbDown && !g_dragging && (s_resizingEdge == 0);

    // Window shadow & main dark background (No background dimming quad!)
    DrawUtils::DrawRoundedRect(pDevice, winX + 4.0f * uiScale, winY + 6.0f * uiScale, winW, winH, 6.0f * uiScale, COL_SHADOW);
    DrawUtils::DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * uiScale, COL_WIN_BG);
    DrawUtils::DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);

    // Header Title (unified across all /mods plugins)
    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
    if (s_pTitleFont)
    {
        s_pTitleFont->DrawTextA(nullptr, "Settings - Police Lights", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
    }

    // Close button (X)
    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaW * 0.5f, winY + titleH * 0.5f, 6.0f * uiScale, 1.8f * uiScale, closeHover ? 0xFFFFFFFF : COL_MUTED);
    if (closeHover && uiClicked)
    {
        Close();
        cleanupAndExit();
        return;
    }

    // Horizontal Title Separator
    DrawUtils::DrawFilledBox(pDevice, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);

    // Left Rail Vertical Separator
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
    ModuriNav::DrawRailHeader(pDevice, s_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, uiScale, railToggled, railBtnHovered);

    if (s_pSmallFont)
    {
        RECT rcCol1Cap = { static_cast<LONG>(col1X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
        s_pSmallFont->DrawTextA(nullptr, "EMERGENCY LIGHTS", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

        RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
        s_pSmallFont->DrawTextA(nullptr, "STROBE & CORONA TUNING", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
    }

    const char* hoveredRailTip = (!g_dragging && s_resizingEdge == 0 && railBtnHovered)
        ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
        : nullptr;
    float hoveredRailTipCy = secLabelY + 9.0f * uiScale;

    // =========================================================================
    // 1. Left Permanent Mods Navigation Rail (with collapsible More settings)
    // =========================================================================
    if (ModuriNav::DrawLeftRail(
            pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Fixes,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mouseX, mouseY, uiDown, uiClicked, uiScale,
            DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
            hoveredRailTip, hoveredRailTipCy))
    {
        cleanupAndExit();
        return;
    }

    // =========================================================================
    // 2. Column 1: Emergency Lights (5 Toggles + Zero Lag Card)
    // =========================================================================
    float c1y = rowsTopY;

    // Row 1: Master Emergency Lights Toggle
    if (DrawSnowyToggle(pDevice, s_pFont, "Emergency Lights Master", Config::GetEmergencyLights(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetEmergencyLights(!Config::GetEmergencyLights());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // Row 2: Dynamic Point Lights Toggle
    if (DrawSnowyToggle(pDevice, s_pFont, "Dynamic Point Lights", Config::GetDynamicPointLights(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetDynamicPointLights(!Config::GetDynamicPointLights());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // Row 3: High-Intensity Coronas Toggle
    if (DrawSnowyToggle(pDevice, s_pFont, "High-Intensity Coronas", Config::GetHighIntensityCoronas(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetHighIntensityCoronas(!Config::GetHighIntensityCoronas());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // Row 4: HD Lightbar Texture Toggle
    if (DrawSnowyToggle(pDevice, s_pFont, "HD Lightbar Texture", Config::GetHDLightbarTexture(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetHDLightbarTexture(!Config::GetHDLightbarTexture());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // Row 5: Startup Chat Tip Toggle
    const bool showTip = ModuriWelcome::IsTipEnabled(Config::GetIniPath());
    if (DrawSnowyToggle(pDevice, s_pFont, "Startup Chat Tip", showTip,
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        ModuriWelcome::SetTipEnabled(!showTip, Config::GetIniPath());
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // Row 6: Debug Logging Toggle
    if (DrawSnowyToggle(pDevice, s_pFont, "Debug Logging", Config::GetEnableLog(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetEnableLog(!Config::GetEnableLog());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    // Row 7-8: Informative Card / Zero Lag Status
    {
        const float info1H = (btnH + gap) * 2.0f - gap;
        DrawUtils::DrawRoundedRect(pDevice, col1X, c1y, colW, info1H, 4.0f * uiScale, COL_PANEL);
        DrawUtils::DrawRoundedBorder(pDevice, col1X, c1y, colW, info1H, 4.0f * uiScale, 1.0f * uiScale, COL_BORDER);

        MenuIcons::DrawIconCheck(pDevice, col1X + 22.0f * uiScale, c1y + 24.0f * uiScale, COL_GREEN, uiScale);

        RECT rcHdr = { static_cast<LONG>(col1X + 40.0f * uiScale), static_cast<LONG>(c1y + 12.0f * uiScale), static_cast<LONG>(col1X + colW - 12.0f * uiScale), static_cast<LONG>(c1y + 36.0f * uiScale) };
        if (s_pFont)
        {
            s_pFont->DrawTextA(nullptr, "Zero Performance Impact", -1, &rcHdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_GREEN);
        }

        RECT rcBody = { static_cast<LONG>(col1X + 16.0f * uiScale), static_cast<LONG>(c1y + 40.0f * uiScale), static_cast<LONG>(col1X + colW - 16.0f * uiScale), static_cast<LONG>(c1y + info1H - 6.0f * uiScale) };
        if (s_pSmallFont)
        {
            const char* infoBody = "Zero CPU/GPU overhead when off. Fully compatible with Proper Shaders, SA-MP 0.3.7-R1..R5 & 0.3.DL.";
            s_pSmallFont->DrawTextA(nullptr, infoBody, -1, &rcBody, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_MUTED);
        }
    }

    // =========================================================================
    // 3. Column 2: Strobe & Corona Tuning (4 Controls + Engine Fixes Card)
    // =========================================================================
    float c2y = rowsTopY;

    // Row 1: Dynamic Light Radius Slider (2.0m - 25.0m)
    float lightRad = Config::GetLightRadius();
    if (DrawSnowySliderFloat(pDevice, s_pFont, "Light Radius", col2X, c2y, colW, btnH,
                             2.0f, 25.0f, lightRad, "m", mouseX, mouseY, uiDown, uiClicked, 1, uiScale))
    {
        Config::SetLightRadius(lightRad);
    }
    c2y += btnH + gap;

    // Row 2: Corona Flare Size Slider (0.05 - 0.50)
    float coronaRad = Config::GetCoronaRadius();
    if (DrawSnowySliderFloat(pDevice, s_pFont, "Corona Size", col2X, c2y, colW, btnH,
                             0.05f, 0.50f, coronaRad, "", mouseX, mouseY, uiDown, uiClicked, 2, uiScale))
    {
        Config::SetCoronaRadius(coronaRad);
    }
    c2y += btnH + gap;

    // Row 3: Flash Strobe Speed Slider (0.5x - 2.5x)
    float flashSpd = Config::GetFlashSpeed();
    if (DrawSnowySliderFloat(pDevice, s_pFont, "Flash Speed", col2X, c2y, colW, btnH,
                             0.5f, 2.5f, flashSpd, "x", mouseX, mouseY, uiDown, uiClicked, 3, uiScale))
    {
        Config::SetFlashSpeed(flashSpd);
    }
    c2y += btnH + gap;

    // Row 4: Corona Optical Style (Pill selector: Circle LED / Star Flare)
    {
        const float labelW = (std::min)(120.0f * uiScale, colW * 0.44f);
        RECT rcOpt = { static_cast<LONG>(col2X + 4.0f * uiScale), static_cast<LONG>(c2y), static_cast<LONG>(col2X + labelW - 4.0f * uiScale), static_cast<LONG>(c2y + btnH) };
        if (s_pFont)
        {
            s_pFont->DrawTextA(nullptr, "Corona Style", -1, &rcOpt, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
        }

        const float pillsAreaX = col2X + labelW;
        const float pillsAreaW = colW - labelW;
        const float pillBtnW   = (pillsAreaW - 6.0f * uiScale) * 0.5f;

        const int curType = Config::GetCoronaType();
        const bool isCircle = (curType == 6);
        const bool isStar   = (curType == 0);

        if (DrawPillButton(pDevice, s_pFont, "Circle LED", isCircle,
                           pillsAreaX, c2y, pillBtnW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetCoronaType(6);
            Config::Save();
            ShowToast("Saved");
        }
        if (DrawPillButton(pDevice, s_pFont, "Star Flare", isStar,
                           pillsAreaX + pillBtnW + 6.0f * uiScale, c2y, pillBtnW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetCoronaType(0);
            Config::Save();
            ShowToast("Saved");
        }
    }
    c2y += btnH + gap;

    // Row 5-8: Quad-Flash Strobe Info Card
    {
        const float info2H = (btnH + gap) * 4.0f - gap;
        DrawUtils::DrawRoundedRect(pDevice, col2X, c2y, colW, info2H, 4.0f * uiScale, COL_PANEL);
        DrawUtils::DrawRoundedBorder(pDevice, col2X, c2y, colW, info2H, 4.0f * uiScale, 1.0f * uiScale, COL_BORDER);

        MenuIcons::DrawIconCheck(pDevice, col2X + 22.0f * uiScale, c2y + 24.0f * uiScale, COL_GREEN, uiScale);

        RECT rcHdr = { static_cast<LONG>(col2X + 40.0f * uiScale), static_cast<LONG>(c2y + 12.0f * uiScale), static_cast<LONG>(col2X + colW - 12.0f * uiScale), static_cast<LONG>(c2y + 36.0f * uiScale) };
        if (s_pFont)
        {
            s_pFont->DrawTextA(nullptr, "Real-Life Quad-Flash Strobe", -1, &rcHdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_GREEN);
        }

        RECT rcBody = { static_cast<LONG>(col2X + 16.0f * uiScale), static_cast<LONG>(c2y + 42.0f * uiScale), static_cast<LONG>(col2X + colW - 16.0f * uiScale), static_cast<LONG>(c2y + info2H - 8.0f * uiScale) };
        if (s_pSmallFont)
        {
            const char* infoBody = "Authentic SAE J595 / Whelen CometFlash quad-pulse cadence with 4-state animated 512x256 HD lightbar lens.\n\nLocal-space attached coronas eliminate ghosting at high pursuit speeds.";
            s_pSmallFont->DrawTextA(nullptr, infoBody, -1, &rcBody, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_MUTED);
        }
    }

    // =========================================================================
    // 4. Bottom Action Row (Reset to Defaults & Close side by side) + Footer
    // =========================================================================
    const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
    if (DrawSnowyButton(pDevice, s_pFont, "Reset to Defaults", col1X, actionY, colW, btnH,
                         mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::ResetToDefaults();
        ShowToast("Reset!");
    }

    if (DrawSnowyButton(pDevice, s_pFont, "Close", col2X, actionY, colW, btnH,
                         mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Close();
        cleanupAndExit();
        return;
    }

    const float footY = winY + winH - 28.0f * uiScale;
    RECT rcFoot = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * uiScale) };
    if (s_pSmallFont)
        s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /policelights  /mods", -1, &rcFoot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

    ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * uiScale, hoveredRailTipCy, uiScale);

    // =========================================================================
    // 5. Toast Notification (Bottom of Screen, Centered, Auto-Sized)
    // =========================================================================
    if (!g_toastText.empty() && (GetTickCount() - g_toastTick < 1000))
    {
        RECT rcCalc = { 0, 0, 0, 0 };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float minW  = 120.0f * uiScale;
        const float toastW = (std::max)(minW, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (screenW - toastW) * 0.5f;
        const float toastY = screenH - 60.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_H);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_PURPLE);

        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
    }

    // Custom Vector Cursor on Top
    DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);

    cleanupAndExit();
}
