#include "SettingsMenu.h"
#include "Config.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "PetBridge.h"
#include "SampUtils.h"
#include "WorldProps.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

bool SettingsMenu::s_isOpen = false;
ID3DXFont* SettingsMenu::s_pFont = nullptr;
ID3DXFont* SettingsMenu::s_pTitleFont = nullptr;
ID3DXFont* SettingsMenu::s_pSmallFont = nullptr;

namespace
{
    constexpr DWORD COL_WIN_BG    = D3DCOLOR_ARGB(255, 11, 11, 18);   // #0B0B12
    constexpr DWORD COL_PANEL     = D3DCOLOR_ARGB(255, 14, 14, 22);   // #0E0E16
    constexpr DWORD COL_BORDER    = D3DCOLOR_ARGB(255, 35, 35, 47);   // #23232F
    constexpr DWORD COL_BTN       = D3DCOLOR_ARGB(255, 5, 5, 9);      // #050509
    constexpr DWORD COL_BTN_H     = D3DCOLOR_ARGB(255, 21, 21, 31);   // #15151F
    constexpr DWORD COL_BTN_ACT   = D3DCOLOR_ARGB(255, 26, 26, 38);   // #1A1A26
    constexpr DWORD COL_PURPLE    = D3DCOLOR_ARGB(255, 139, 92, 246); // #8B5CF6
    constexpr DWORD COL_PURPLE_H  = D3DCOLOR_ARGB(255, 167, 139, 250);// #A78BFA
    constexpr DWORD COL_TEXT      = D3DCOLOR_ARGB(255, 232, 232, 240);// #E8E8F0
    constexpr DWORD COL_TEXT2     = D3DCOLOR_ARGB(255, 197, 203, 218);// #C5CBDA
    constexpr DWORD COL_MUTED     = D3DCOLOR_ARGB(255, 154, 154, 176);// #9A9AB0
    constexpr DWORD COL_THUMB     = D3DCOLOR_ARGB(255, 59, 59, 94);   // #3B3B5E
    constexpr DWORD COL_THUMB_H   = D3DCOLOR_ARGB(255, 78, 78, 122);  // #4E4E7A
    constexpr DWORD COL_GREEN     = D3DCOLOR_ARGB(255, 34, 197, 94);  // #22C55E
    constexpr DWORD COL_RED       = D3DCOLOR_ARGB(255, 239, 68, 68);  // #EF4444
    constexpr DWORD COL_SHADOW    = D3DCOLOR_ARGB(120, 0, 0, 0);

    bool  g_fontRegistered = false;
    bool  g_sampCmdRegistered = false;
    DWORD g_openTick = 0;
    DWORD g_lastActionTick = 0;
    DWORD g_suppressEscUntilTick = 0;

    bool  g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;
    float g_winPosX  = -1.0f;
    float g_winPosY  = -1.0f;

    // Compact Live Pet Position Editor state
    bool          g_editorOpen = false;
    bool          g_edDragging = false;
    float         g_edDragOffX = 0.0f;
    float         g_edDragOffY = 0.0f;
    float         g_edPosX = -1.0f;
    float         g_edPosY = -1.0f;
    ActivePetInfo g_edPetInfo = {};
    PetTransform  g_edInitial = {};
    PetTransform  g_edDraft   = {};
    float         g_edUniformScale = 1.0f;
    int           g_activeSlider = 0;
    int           g_selectedAccIdx = 0;

    // Floating /dev World Prop Placer state
    bool  g_devOpen        = false;
    bool  g_devWalkMode    = false;
    bool  g_devDragging    = false;
    float g_devDragOffX    = 0.0f;
    float g_devDragOffY    = 0.0f;
    float g_devPosX        = -1.0f;
    float g_devPosY        = -1.0f;
    int   g_devSelectedIdx = 0;
    float g_devAnchorX     = 0.0f;
    float g_devAnchorY     = 0.0f;
    float g_devAnchorZ     = 0.0f;
    bool  g_devAnchorValid = false;

    void SyncDevAnchor(int idx)
    {
        const auto& entries = WorldProps::GetEntries();
        if (idx >= 0 && idx < static_cast<int>(entries.size()))
        {
            g_devAnchorX = entries[idx].x;
            g_devAnchorY = entries[idx].y;
            g_devAnchorZ = entries[idx].z;
            g_devAnchorValid = true;
        }
        else
        {
            g_devAnchorValid = false;
        }
    }

    std::string g_toastText;
    DWORD g_toastTick = 0;

    void ShowToast(const char* text)
    {
        g_toastText = text ? text : "";
        g_toastTick = GetTickCount();
    }

    void DrawBottomToast(IDirect3DDevice9* pDevice, ID3DXFont* pSmallFont, float screenW, float screenH, float uiScale)
    {
        if (g_toastText.empty() || (GetTickCount() - g_toastTick >= 1200))
            return;

        RECT rcCalc = { 0, 0, 0, 0 };
        if (pSmallFont)
            pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float toastW = (std::max)(120.0f * uiScale, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (screenW - toastW) * 0.5f;
        const float toastY = screenH - 60.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_H);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_PURPLE);

        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (pSmallFont)
            pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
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
        else if (iconType == 11) MenuIcons::DrawIconPets(pDevice, cx, cy, col);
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

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* label,
                         float x, float y, float w, float h, float mouseX, float mouseY,
                         bool lmbDown, bool uiClicked, float uiScale, bool disabled = false, bool primary = false)
    {
        const bool hovered = !disabled && (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const bool isReset = (label && strstr(label, "Reset") != nullptr);
        const DWORD bgCol = disabled
            ? COL_PANEL
            : (primary ? (hovered ? COL_PURPLE_H : COL_PURPLE)
                       : ((hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN)));
        const DWORD borCol = disabled
            ? D3DCOLOR_ARGB(255, 26, 26, 36)
            : (primary ? COL_PURPLE_H
                       : (hovered ? (isReset ? COL_RED : D3DCOLOR_ARGB(255, 62, 64, 88)) : COL_BORDER));
        const DWORD txtCol = disabled
            ? D3DCOLOR_ARGB(130, 154, 154, 176)
            : (primary ? 0xFFFFFFFF : (hovered && isReset ? COL_RED : (hovered ? 0xFFFFFFFF : COL_TEXT2)));

        const float rad = 3.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        if (pFont && label)
            pFont->DrawTextA(nullptr, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, txtCol);

        return hovered && uiClicked;
    }

    bool DrawEditorSliderWithNudge(IDirect3DDevice9* pDevice, ID3DXFont* pFont, ID3DXFont* pSmallFont,
                                   const char* label, float x, float y, float w, float h,
                                   float minVal, float maxVal, float stepVal, float& val, const char* fmt,
                                   float mouseX, float mouseY, bool lmbDown, bool lmbClicked,
                                   int sliderId, float uiScale)
    {
        const float labelW = 68.0f * uiScale;
        const float nudgeW = 24.0f * uiScale;
        const float gapS   = 4.0f * uiScale;

        if (pSmallFont && label)
        {
            RECT rcL = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + labelW), static_cast<LONG>(y + h) };
            pSmallFont->DrawTextA(nullptr, label, -1, &rcL, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);
        }

        const float minusX = x + labelW;
        const float trackX = minusX + nudgeW + gapS;
        const float plusX  = x + w - nudgeW;
        const float trackW = plusX - gapS - trackX;
        const float rad    = 3.0f * uiScale;

        bool changed = false;
        const bool shiftHeld = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool ctrlHeld  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        const float fineStep  = (stepVal >= 0.1f) ? (stepVal * 0.2f) : stepVal;
        const float nudgeStep = ctrlHeld ? fineStep : (shiftHeld ? (stepVal * 10.0f) : stepVal);
        const float snapUnit  = ctrlHeld ? fineStep : stepVal;
        auto snapNudge = [&](float target) -> float {
            const float snapped = (snapUnit > 0.0f) ? (std::round(target / snapUnit) * snapUnit) : target;
            const float clamped = std::clamp(snapped, minVal, maxVal);
            return (fabsf(clamped) < 1e-4f) ? 0.0f : clamped;
        };

        // [-] nudge
        if (DrawSnowyButton(pDevice, pSmallFont, "-", minusX, y, nudgeW, h, mouseX, mouseY, lmbDown, lmbClicked, uiScale))
        {
            val = snapNudge(val - nudgeStep);
            changed = true;
        }

        // [+] nudge
        if (DrawSnowyButton(pDevice, pSmallFont, "+", plusX, y, nudgeW, h, mouseX, mouseY, lmbDown, lmbClicked, uiScale))
        {
            val = snapNudge(val + nudgeStep);
            changed = true;
        }

        // Slider track
        const bool hovered = (mouseX >= trackX && mouseX <= trackX + trackW && mouseY >= y && mouseY <= y + h);
        if (hovered && lmbClicked && g_activeSlider == 0)
            g_activeSlider = sliderId;

        if (g_activeSlider == sliderId)
        {
            if (lmbDown)
            {
                const float thumbW = 24.0f * uiScale;
                const float usableW = trackW - thumbW;
                const float pct = std::clamp((usableW > 0.0f) ? ((mouseX - (trackX + thumbW * 0.5f)) / usableW) : 0.0f, 0.0f, 1.0f);
                const float newVal = std::clamp(minVal + pct * (maxVal - minVal), minVal, maxVal);
                if (fabsf(newVal - val) > 0.0005f)
                {
                    val = newVal;
                    changed = true;
                }
            }
            else
            {
                g_activeSlider = 0;
            }
        }

        const bool isActive = (g_activeSlider == sliderId);
        const DWORD trackBor = (hovered || isActive) ? COL_PURPLE : COL_BORDER;
        DrawUtils::DrawRoundedRect(pDevice, trackX, y, trackW, h, rad, COL_BTN);
        DrawUtils::DrawRoundedBorder(pDevice, trackX, y, trackW, h, rad, 1.0f * uiScale, trackBor);

        const float t = std::clamp((val - minVal) / (maxVal - minVal), 0.0f, 1.0f);
        const float fillW = t * (trackW - 2.0f);
        if (fillW > 2.0f)
            DrawUtils::DrawRoundedRect(pDevice, trackX + 1.0f, y + 1.0f, fillW, h - 2.0f, rad, D3DCOLOR_ARGB(70, 139, 92, 246));

        const float thumbW = 24.0f * uiScale;
        const float thumbX = trackX + 1.0f + t * (trackW - thumbW - 2.0f);
        DrawUtils::DrawRoundedRect(pDevice, thumbX, y + 1.0f, thumbW, h - 2.0f, 2.0f * uiScale, (hovered || isActive) ? COL_THUMB_H : COL_THUMB);

        const float dispVal = (fabsf(val) < 1e-4f) ? 0.0f : val;
        char valBuf[32];
        snprintf(valBuf, sizeof(valBuf), fmt, dispVal);
        if (pSmallFont)
        {
            RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(y), static_cast<LONG>(trackX + trackW), static_cast<LONG>(y + h) };
            pSmallFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
        }

        return changed;
    }

    void __cdecl Cmd_Pets(const char*)
    {
        if (GetTickCount() - g_lastActionTick < 250)
            return;
        g_lastActionTick = GetTickCount();
        SettingsMenu::Toggle();
    }

    void __cdecl Cmd_Dev(const char*)
    {
        if (GetTickCount() - g_lastActionTick < 250)
            return;
        g_lastActionTick = GetTickCount();
        SettingsMenu::ToggleDev();
    }

    void __cdecl Cmd_StarLamp(const char* params)
    {
        if (GetTickCount() - g_lastActionTick < 250)
            return;
        g_lastActionTick = GetTickCount();

        bool allNearby = false;
        if (params)
        {
            while (*params == ' ' || *params == '\t') ++params;
            if (_strnicmp(params, "all", 3) == 0)
                allNearby = true;
        }

        int lastIdx = -1;
        const int added = WorldProps::AttachStarsToLamps(allNearby, allNearby ? 120.0f : 45.0f, &lastIdx);
        char msg[128];
        if (added > 0)
        {
            g_devSelectedIdx = lastIdx;
            SyncDevAnchor(g_devSelectedIdx);
            snprintf(msg, sizeof(msg), "[HDacc] Attached %d Hanging Stars to traffic lamp(s). Use /dev -> Save INI.", added);
            SampUtils::AddChatMessage(msg, 0xFF22C55E);
        }
        else
        {
            snprintf(msg, sizeof(msg), "[HDacc] No new traffic lamps found within %.0fm.", allNearby ? 120.0f : 45.0f);
            SampUtils::AddChatMessage(msg, 0xFFEF4444);
        }
    }

    void __cdecl Cmd_Mods(const char*)
    {
        if (GetTickCount() - g_lastActionTick < 250)
            return;
        g_lastActionTick = GetTickCount();

        if (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen(ModuriNav::ModuriTab::Count))
        {
            SettingsMenu::Close();
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Count);
            return;
        }

        HMODULE hModMgr = GetModuleHandleA("ModManager.asi");
        if (!hModMgr) hModMgr = GetModuleHandleA("ModManager");
        if (hModMgr)
        {
            typedef void(*tOpenFn)(float, float);
            auto openMgr = reinterpret_cast<tOpenFn>(GetProcAddress(hModMgr, "Moduri_OpenModManagerSettings"));
            if (openMgr)
            {
                openMgr(-1.0f, -1.0f);
                return;
            }
        }
        SettingsMenu::Open();
    }

    void TryRegisterSampCommand()
    {
        if (g_sampCmdRegistered)
            return;
        if (!SampUtils::IsSampAvailable())
            return;

        if (SampUtils::RegisterChatCommand("hdacc", Cmd_Pets))
        {
            g_sampCmdRegistered = true;
            SampUtils::RegisterChatCommand("hdpets", Cmd_Pets);
            SampUtils::RegisterChatCommand("pets", Cmd_Pets);
            SampUtils::RegisterChatCommand("dev", Cmd_Dev);
            SampUtils::RegisterChatCommand("hddev", Cmd_Dev);
            SampUtils::RegisterChatCommand("starlamp", Cmd_StarLamp);
            SampUtils::RegisterChatCommand("mods", Cmd_Mods);
            SampUtils::RegisterChatCommand("moduri", Cmd_Mods);
        }
    }
}

void SettingsMenu::Initialize()
{
    Config::Load();
    PetBridge::Initialize();
    TryRegisterSampCommand();
}

void SettingsMenu::Shutdown()
{
    Close();
    ReleaseFonts();
}

void SettingsMenu::Toggle()
{
    if (s_isOpen || g_editorOpen || g_devOpen)
        Close();
    else
        Open();
}

void SettingsMenu::ToggleDev()
{
    if (g_devOpen)
    {
        Close();
        return;
    }
    if (s_isOpen || g_editorOpen)
        Close();

    ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Count);
    g_devOpen = true;
    g_devWalkMode = false;
    g_devDragging = false;
    g_activeSlider = 0;
    g_openTick = GetTickCount();

    const auto& entries = WorldProps::GetEntries();
    if (!entries.empty())
    {
        g_devSelectedIdx = std::clamp(g_devSelectedIdx, 0, static_cast<int>(entries.size()) - 1);
        SyncDevAnchor(g_devSelectedIdx);
    }
    else
    {
        g_devSelectedIdx = -1;
        g_devAnchorValid = false;
    }

    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Open(float x, float y)
{
    if (x >= 0.0f && y >= 0.0f)
    {
        g_winPosX = x;
        g_winPosY = y;
    }

    ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Count);
    Config::Load();
    g_editorOpen = false;
    g_devOpen = false;
    s_isOpen = true;
    g_openTick = GetTickCount();
    g_dragging = false;
    g_edDragging = false;
    g_devDragging = false;
    g_activeSlider = 0;

    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Close()
{
    const bool wasOpen = s_isOpen || g_editorOpen || g_devOpen;
    if (g_editorOpen)
    {
        PetBridge::CancelEdit(g_edPetInfo.slot, g_edInitial);
        g_editorOpen = false;
        g_edDragging = false;
    }

    if (g_devOpen)
    {
        g_devOpen = false;
        g_devWalkMode = false;
        g_devDragging = false;
    }

    if (!wasOpen)
        return;

    s_isOpen = false;
    g_dragging = false;
    g_activeSlider = 0;

    ReleaseFonts();
    SampUtils::ToggleCursor(false);
    SampUtils::FreezeGameControls(false);
}

bool SettingsMenu::IsOpen()
{
    return s_isOpen || g_editorOpen || g_devOpen;
}

bool SettingsMenu::IsDevOpen()
{
    return g_devOpen;
}

int SettingsMenu::GetDevSelectedPropIndex()
{
    return g_devSelectedIdx;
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

extern "C" __declspec(dllexport) void Moduri_OpenPetsSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_ClosePetsSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsPetsSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

static void __cdecl HDPets_DrawRailIcon(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
{
    MenuIcons::DrawIconPets(pDevice, cx, cy, col);
}

extern "C" __declspec(dllexport) const ModuriNav::ModuriDynamicModInfo* __cdecl Moduri_GetModInfo()
{
    static const ModuriNav::ModuriDynamicModInfo kInfo = {
        1,
        "hdacc",
        "HD Accessories",
        "HD Accessories",
        true, // secondary ("More settings" drawer)
        &Moduri_OpenPetsSettings,
        &Moduri_ClosePetsSettings,
        &Moduri_IsPetsSettingsOpen,
        &HDPets_DrawRailIcon
    };
    return &kInfo;
}

void SettingsMenu::EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
{
    if (!pDevice) return;
    if (!g_fontRegistered)
        g_fontRegistered = ModuriFont::EnsureInterLoaded();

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

    if (!s_isOpen && !g_editorOpen && !g_devOpen)
        return;

    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
    {
        g_lastActionTick = now;
        g_suppressEscUntilTick = now + 260;
        if (g_editorOpen)
        {
            PetBridge::CancelEdit(g_edPetInfo.slot, g_edInitial);
            g_editorOpen = false;
            g_edDragging = false;
            g_activeSlider = 0;
            s_isOpen = true;
            g_openTick = now;
            ShowToast("Cancelled");
        }
        else
        {
            Close();
        }
        return;
    }

    // In /dev Placer: Middle-Click (Mouse3) or F4 toggles Free Walk mode so player can walk/run/look freely
    if (g_devOpen && g_activeSlider == 0 && !g_devDragging)
    {
        const bool mmbDown = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
        const bool f4Down  = ((GetAsyncKeyState(VK_F4) & 0x8000) != 0) && !SampUtils::IsInputActive();
        static bool s_walkKeyWasDown = false;
        static DWORD s_walkToggleTick = 0;
        const bool anyDown = mmbDown || f4Down;
        if (anyDown && !s_walkKeyWasDown && (now - s_walkToggleTick > 200))
        {
            s_walkToggleTick = now;
            g_devWalkMode = !g_devWalkMode;
            g_activeSlider = 0;
            g_devDragging = false;
            ShowToast(g_devWalkMode ? "Walk mode: ON (M-Click / F4 to edit)" : "Edit mode: ON");
        }
        s_walkKeyWasDown = anyDown;
    }

    // Allow GTA camera/movement in Free Walk mode, or while holding RMB in Position Editor / Dev Placer
    const bool allowGameMove =
        ((g_editorOpen || g_devOpen) && g_activeSlider == 0 && !g_edDragging && !g_devDragging && (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) ||
        (g_devOpen && g_devWalkMode);
    if (allowGameMove)
    {
        SampUtils::ToggleCursor(false);
        SampUtils::FreezeGameControls(false);
    }
    else
    {
        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
    }
}

void SettingsMenu::Render()
{
    Process();
    if (!s_isOpen && !g_editorOpen && !g_devOpen)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9* (__cdecl*)()>(0x007F9D50)();
    if (pDevice)
        Render(pDevice);
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    Process();
    if ((!s_isOpen && !g_editorOpen && !g_devOpen) || !pDevice)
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

    // =========================================================================
    // A. Compact Floating Live Pet Position Editor Mode
    // =========================================================================
    if (g_editorOpen)
    {
        const float edW = 352.0f * uiScale;
        const float pad = 14.0f * uiScale;
        const float hdrH = 44.0f * uiScale;
        const float rowH = 32.0f * uiScale;
        const float rowGap = 7.0f * uiScale;
        const float edH = hdrH + 34.0f * uiScale + 7.0f * (rowH + rowGap) + 46.0f * uiScale + 22.0f * uiScale;

        if (g_edPosX < 0.0f || g_edPosY < 0.0f || g_edPosX > screenW - 80.0f || g_edPosY > screenH - 80.0f)
        {
            g_edPosX = screenW - edW - 28.0f * uiScale;
            g_edPosY = (screenH - edH) * 0.5f;
        }

        const float closeAreaW = 36.0f * uiScale;
        const bool inHdr = (mouseX >= g_edPosX && mouseX <= g_edPosX + edW - closeAreaW &&
                            mouseY >= g_edPosY && mouseY <= g_edPosY + hdrH);
        if (lmbClicked && inHdr && g_activeSlider == 0)
        {
            g_edDragging = true;
            g_edDragOffX = mouseX - g_edPosX;
            g_edDragOffY = mouseY - g_edPosY;
        }
        if (lmbReleased) g_edDragging = false;
        if (g_edDragging && lmbDown)
        {
            g_edPosX = mouseX - g_edDragOffX;
            g_edPosY = mouseY - g_edDragOffY;
        }
        g_edPosX = std::clamp(g_edPosX, 6.0f, (std::max)(6.0f, screenW - edW - 6.0f));
        g_edPosY = std::clamp(g_edPosY, 6.0f, (std::max)(6.0f, screenH - edH - 6.0f));

        const float ex = g_edPosX;
        const float ey = g_edPosY;
        const bool uiClicked = lmbClicked && !g_edDragging;
        const bool uiDown    = lmbDown && !g_edDragging;

        DrawUtils::DrawRoundedRect(pDevice, ex + 4.0f * uiScale, ey + 6.0f * uiScale, edW, edH, 6.0f * uiScale, COL_SHADOW);
        DrawUtils::DrawRoundedRect(pDevice, ex, ey, edW, edH, 6.0f * uiScale, COL_WIN_BG);
        DrawUtils::DrawRoundedBorder(pDevice, ex, ey, edW, edH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);
        DrawUtils::DrawFilledBox(pDevice, ex + 1.0f, ey + 1.0f, edW - 2.0f, 2.0f * uiScale, COL_PURPLE);

        char hdrBuf[64];
        snprintf(hdrBuf, sizeof(hdrBuf), "%s - SKIN #%d", PetBridge::GetModelLabel(g_edPetInfo.modelId), g_edPetInfo.skinId);
        if (s_pFont)
        {
            RECT rcT = { static_cast<LONG>(ex + pad), static_cast<LONG>(ey), static_cast<LONG>(ex + edW - closeAreaW), static_cast<LONG>(ey + hdrH) };
            s_pFont->DrawTextA(nullptr, hdrBuf, -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
        }

        const float closeX = ex + edW - closeAreaW;
        const bool closeHov = (mouseX >= closeX && mouseX <= ex + edW && mouseY >= ey && mouseY <= ey + hdrH);
        DrawUtils::DrawIconCross(pDevice, closeX + closeAreaW * 0.5f, ey + hdrH * 0.5f, 5.5f * uiScale, 1.6f * uiScale, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && uiClicked)
        {
            PetBridge::CancelEdit(g_edPetInfo.slot, g_edInitial);
            g_editorOpen = false;
            g_activeSlider = 0;
            s_isOpen = true;
            g_openTick = GetTickCount();
            cleanupAndExit();
            return;
        }

        DrawUtils::DrawFilledBox(pDevice, ex + 1.0f, ey + hdrH, edW - 2.0f, 1.0f, COL_BORDER);

        if (s_pSmallFont)
        {
            char hintBuf[96];
            snprintf(hintBuf, sizeof(hintBuf), "Model #%d  |  Hold RMB to rotate camera", g_edPetInfo.modelId);
            RECT rcH = { static_cast<LONG>(ex + pad), static_cast<LONG>(ey + hdrH + 4.0f * uiScale), static_cast<LONG>(ex + edW - pad), static_cast<LONG>(ey + hdrH + 26.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, hintBuf, -1, &rcH, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
        }

        float ry = ey + hdrH + 30.0f * uiScale;
        const float innerW = edW - pad * 2.0f;
        bool moved = false;

        moved |= DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Offset X", ex + pad, ry, innerW, rowH, -0.45f, 0.45f, 0.005f, g_edDraft.offX, "%+.3f", mouseX, mouseY, uiDown, uiClicked, 1, uiScale);
        ry += rowH + rowGap;
        moved |= DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Offset Y", ex + pad, ry, innerW, rowH, -0.45f, 0.45f, 0.005f, g_edDraft.offY, "%+.3f", mouseX, mouseY, uiDown, uiClicked, 2, uiScale);
        ry += rowH + rowGap;
        moved |= DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Offset Z", ex + pad, ry, innerW, rowH, -0.45f, 0.45f, 0.005f, g_edDraft.offZ, "%+.3f", mouseX, mouseY, uiDown, uiClicked, 3, uiScale);
        ry += rowH + rowGap;
        moved |= DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Rot X", ex + pad, ry, innerW, rowH, -180.0f, 180.0f, 2.0f, g_edDraft.rotX, "%.1f", mouseX, mouseY, uiDown, uiClicked, 4, uiScale);
        ry += rowH + rowGap;
        moved |= DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Rot Y", ex + pad, ry, innerW, rowH, -180.0f, 180.0f, 2.0f, g_edDraft.rotY, "%.1f", mouseX, mouseY, uiDown, uiClicked, 5, uiScale);
        ry += rowH + rowGap;
        moved |= DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Rot Z", ex + pad, ry, innerW, rowH, -180.0f, 180.0f, 2.0f, g_edDraft.rotZ, "%.1f", mouseX, mouseY, uiDown, uiClicked, 6, uiScale);
        ry += rowH + rowGap;
        if (DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Scale", ex + pad, ry, innerW, rowH, 0.50f, 1.60f, 0.02f, g_edUniformScale, "%.2fx", mouseX, mouseY, uiDown, uiClicked, 7, uiScale))
        {
            g_edDraft.scaleX = g_edUniformScale;
            g_edDraft.scaleY = g_edUniformScale;
            g_edDraft.scaleZ = g_edUniformScale;
            moved = true;
        }
        ry += rowH + rowGap + 4.0f * uiScale;

        if (moved)
            PetBridge::ApplyPreview(g_edPetInfo.slot, g_edDraft);

        const float btnGap = 6.0f * uiScale;
        const float bW3 = (innerW - btnGap * 2.0f) / 3.0f;
        const float bH3 = 36.0f * uiScale;

        if (DrawSnowyButton(pDevice, s_pSmallFont, "Save", ex + pad, ry, bW3, bH3, mouseX, mouseY, uiDown, uiClicked, uiScale, false, true))
        {
            PetBridge::SaveEdit(g_edPetInfo.skinId, g_edPetInfo.modelId, g_edDraft);
            g_editorOpen = false;
            g_activeSlider = 0;
            s_isOpen = true;
            g_openTick = GetTickCount();
            ShowToast("Saved");
            cleanupAndExit();
            return;
        }
        if (DrawSnowyButton(pDevice, s_pSmallFont, "Reset", ex + pad + bW3 + btnGap, ry, bW3, bH3, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            PetBridge::ResetSkinPosition(g_edPetInfo.slot, g_edPetInfo.skinId, g_edPetInfo.modelId);
            g_editorOpen = false;
            g_activeSlider = 0;
            s_isOpen = true;
            g_openTick = GetTickCount();
            ShowToast("Reset!");
            cleanupAndExit();
            return;
        }
        if (DrawSnowyButton(pDevice, s_pSmallFont, "Cancel", ex + pad + (bW3 + btnGap) * 2.0f, ry, bW3, bH3, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            PetBridge::CancelEdit(g_edPetInfo.slot, g_edInitial);
            g_editorOpen = false;
            g_activeSlider = 0;
            s_isOpen = true;
            g_openTick = GetTickCount();
            cleanupAndExit();
            return;
        }

        DrawBottomToast(pDevice, s_pSmallFont, screenW, screenH, uiScale);

        if (!(g_activeSlider == 0 && !g_edDragging && (GetAsyncKeyState(VK_RBUTTON) & 0x8000)))
            DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);

        cleanupAndExit();
        return;
    }

    // =========================================================================
    // A2. Compact Floating /dev World Prop Placer & Editor
    // =========================================================================
    if (g_devOpen)
    {
        const float edW = 468.0f * uiScale;
        const float pad = 14.0f * uiScale;
        const float hdrH = 42.0f * uiScale;
        const float rowH = 25.0f * uiScale;
        const float rowGap = 5.0f * uiScale;
        // 6 spawner rows + 1 selector + 1 coord info (0.85) + 7 sliders + 1 helper + 1 bottom row + footer
        const float edH = hdrH + 10.0f * uiScale + (rowH + rowGap) * 17.0f + 34.0f * uiScale;

        if (g_devPosX < 0.0f || g_devPosY < 0.0f || g_devPosX > screenW - 80.0f || g_devPosY > screenH - 80.0f)
        {
            g_devPosX = screenW - edW - 26.0f * uiScale;
            g_devPosY = (screenH - edH) * 0.5f;
        }

        const float closeAreaW = 36.0f * uiScale;
        const float walkBtnW   = 96.0f * uiScale;
        const float walkBtnH   = 24.0f * uiScale;
        const float closeX     = g_devPosX + edW - closeAreaW;
        const float walkBtnX   = closeX - walkBtnW - 6.0f * uiScale;

        const bool inHdr = (mouseX >= g_devPosX && mouseX < walkBtnX - 6.0f * uiScale &&
                            mouseY >= g_devPosY && mouseY <= g_devPosY + hdrH);
        if (!g_devWalkMode && lmbClicked && inHdr && g_activeSlider == 0)
        {
            g_devDragging = true;
            g_devDragOffX = mouseX - g_devPosX;
            g_devDragOffY = mouseY - g_devPosY;
        }
        if (lmbReleased || g_devWalkMode) g_devDragging = false;
        if (g_devDragging && lmbDown)
        {
            g_devPosX = mouseX - g_devDragOffX;
            g_devPosY = mouseY - g_devDragOffY;
        }
        g_devPosX = std::clamp(g_devPosX, 6.0f, (std::max)(6.0f, screenW - edW - 6.0f));
        g_devPosY = std::clamp(g_devPosY, 6.0f, (std::max)(6.0f, screenH - edH - 6.0f));

        const float ex = g_devPosX;
        const float ey = g_devPosY;
        const bool uiClicked = !g_devWalkMode && lmbClicked && !g_devDragging;
        const bool uiDown    = !g_devWalkMode && lmbDown && !g_devDragging;

        DrawUtils::DrawRoundedRect(pDevice, ex + 4.0f * uiScale, ey + 6.0f * uiScale, edW, edH, 6.0f * uiScale, COL_SHADOW);
        DrawUtils::DrawRoundedRect(pDevice, ex, ey, edW, edH, 6.0f * uiScale, COL_WIN_BG);
        DrawUtils::DrawRoundedBorder(pDevice, ex, ey, edW, edH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);
        DrawUtils::DrawFilledBox(pDevice, ex + 1.0f, ey + 1.0f, edW - 2.0f, 2.0f * uiScale, g_devWalkMode ? COL_GREEN : COL_PURPLE);

        const float curCloseX = ex + edW - closeAreaW;
        const float curWalkX  = curCloseX - walkBtnW - 6.0f * uiScale;
        const float curWalkY  = ey + (hdrH - walkBtnH) * 0.5f;

        if (s_pFont)
        {
            RECT rcT = { static_cast<LONG>(ex + pad), static_cast<LONG>(ey), static_cast<LONG>(curWalkX - 6.0f * uiScale), static_cast<LONG>(ey + hdrH) };
            s_pFont->DrawTextA(nullptr, "DEV - PROP PLACER", -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
        }
        const bool walkHov = !g_devWalkMode && (mouseX >= curWalkX && mouseX <= curWalkX + walkBtnW && mouseY >= curWalkY && mouseY <= curWalkY + walkBtnH);
        DrawUtils::DrawRoundedRect(pDevice, curWalkX, curWalkY, walkBtnW, walkBtnH, 4.0f * uiScale,
                                   g_devWalkMode ? D3DCOLOR_ARGB(255, 22, 48, 34) : (walkHov ? COL_BTN_H : COL_BTN));
        DrawUtils::DrawRoundedBorder(pDevice, curWalkX, curWalkY, walkBtnW, walkBtnH, 4.0f * uiScale, 1.0f * uiScale,
                                     g_devWalkMode ? COL_GREEN : (walkHov ? COL_PURPLE : COL_BORDER));
        if (s_pSmallFont)
        {
            RECT rcW = { static_cast<LONG>(curWalkX), static_cast<LONG>(curWalkY), static_cast<LONG>(curWalkX + walkBtnW), static_cast<LONG>(curWalkY + walkBtnH) };
            s_pSmallFont->DrawTextA(nullptr, g_devWalkMode ? "WALK [M3/F4]" : "Walk [M3/F4]", -1, &rcW,
                                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, g_devWalkMode ? COL_GREEN : COL_TEXT2);
        }
        if (walkHov && uiClicked)
        {
            g_devWalkMode = true;
            g_activeSlider = 0;
            g_devDragging = false;
            ShowToast("Walk mode: ON (M-Click / F4 to edit)");
        }

        const bool closeHov = !g_devWalkMode && (mouseX >= curCloseX && mouseX <= ex + edW && mouseY >= ey && mouseY <= ey + hdrH);
        DrawUtils::DrawIconCross(pDevice, curCloseX + closeAreaW * 0.5f, ey + hdrH * 0.5f, 5.5f * uiScale, 1.6f * uiScale, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && uiClicked)
        {
            Close();
            cleanupAndExit();
            return;
        }

        DrawUtils::DrawFilledBox(pDevice, ex + 1.0f, ey + hdrH, edW - 2.0f, 1.0f, COL_BORDER);

        float ry = ey + hdrH + 10.0f * uiScale;
        const float innerW = edW - pad * 2.0f;
        const float btnGap = 6.0f * uiScale;
        const float bW3 = (innerW - btnGap * 2.0f) / 3.0f;
        const float bW4Spawn = (innerW - btnGap * 3.0f) / 4.0f;

        // Rows 1a-1f: 23 props arranged in a 4-column grid (6 rows)
        const WorldPropType addTypes[23] = {
            WorldPropType::Snowman,      WorldPropType::NeonTree,     WorldPropType::XmasTree,     WorldPropType::XmasTree2,
            WorldPropType::Reindeer,     WorldPropType::DroneTree,    WorldPropType::Gingerbread,  WorldPropType::SantaSleigh,
            WorldPropType::Bell,         WorldPropType::ChubbySanta,  WorldPropType::DroneSnowman, WorldPropType::WoodenTree,
            WorldPropType::FairyLights,  WorldPropType::SquareLamps,  WorldPropType::BuntingFlags, WorldPropType::HangingStars,
            WorldPropType::PineWreath,   WorldPropType::IcicleLights, WorldPropType::Canale,       WorldPropType::PSLights,
            WorldPropType::Garland,      WorldPropType::VineLights,   WorldPropType::ColorGlobes
        };
        const char* addLabels[23] = {
            "+ Snowman",     "+ Neon Tree",    "+ Xmas Tree",     "+ Xmas Tree 2",
            "+ Reindeer",    "+ Drone Tree",   "+ Gingerbread",   "+ Santa Sleigh",
            "+ Xmas Bell",   "+ Waving Santa", "+ Drone Snow",    "+ Wood Tree",
            "+ Fairy Lights","+ Square Lamps", "+ Bunting Flags", "+ Hanging Stars",
            "+ Pine Wreath", "+ Icicle Lights", "+ Steam Drain",  "+ PS Neon",
            "+ Garland",     "+ Vine Lights",  "+ Color Globes"
        };
        for (int row = 0; row < 6; ++row)
        {
            for (int col = 0; col < 4; ++col)
            {
                const int idx = row * 4 + col;
                if (idx == 23)
                {
                    if (DrawSnowyButton(pDevice, s_pSmallFont, "+ Lamp Star", ex + pad + (bW4Spawn + btnGap) * col, ry, bW4Spawn, rowH,
                                        mouseX, mouseY, uiDown, uiClicked, uiScale, false, true))
                    {
                        const bool allNearby = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                        int lastIdx = -1;
                        const int added = WorldProps::AttachStarsToLamps(allNearby, allNearby ? 120.0f : 45.0f, &lastIdx);
                        if (added > 0)
                        {
                            g_devSelectedIdx = lastIdx;
                            SyncDevAnchor(g_devSelectedIdx);
                            char msg[64];
                            snprintf(msg, sizeof(msg), "Attached %d Lamp Star%s", added, added == 1 ? "" : "s");
                            ShowToast(msg);
                        }
                        else
                        {
                            ShowToast("No lamp nearby");
                        }
                    }
                    break;
                }
                if (idx >= 23) break;
                if (DrawSnowyButton(pDevice, s_pSmallFont, addLabels[idx], ex + pad + (bW4Spawn + btnGap) * col, ry, bW4Spawn, rowH,
                                    mouseX, mouseY, uiDown, uiClicked, uiScale))
                {
                    const int newIdx = WorldProps::AddPropAtPlayer(addTypes[idx]);
                    if (newIdx >= 0)
                    {
                        g_devSelectedIdx = newIdx;
                        SyncDevAnchor(g_devSelectedIdx);
                        char msg[64];
                        snprintf(msg, sizeof(msg), "Added %s", WorldProps::GetTypeLabel(addTypes[idx]));
                        ShowToast(msg);
                    }
                }
            }
            ry += rowH + rowGap;
        }

        auto& entries = WorldProps::GetMutableEntries();
        const int totalCount = static_cast<int>(entries.size());
        if (totalCount == 0)
            g_devSelectedIdx = -1;
        else
            g_devSelectedIdx = std::clamp(g_devSelectedIdx, 0, totalCount - 1);

        if (totalCount > 0 && !g_devAnchorValid)
            SyncDevAnchor(g_devSelectedIdx);

        // Row 2: Prop selector [<]  #1 / N Type (dist)  [>]
        const float navW = 34.0f * uiScale;
        if (DrawSnowyButton(pDevice, s_pSmallFont, "<", ex + pad, ry, navW, rowH, mouseX, mouseY, uiDown, uiClicked, uiScale, totalCount <= 1))
        {
            g_devSelectedIdx = (g_devSelectedIdx - 1 + totalCount) % totalCount;
            SyncDevAnchor(g_devSelectedIdx);
        }

        float px = 0.0f, py = 0.0f, pz = 0.0f;
        const bool hasPlayer = WorldProps::GetPlayerPosSafe(&px, &py, &pz, nullptr);
        char selLabel[96];
        if (totalCount > 0)
        {
            const WorldPropEntry& cur = entries[g_devSelectedIdx];
            const float dist = hasPlayer ? sqrtf((cur.x - px) * (cur.x - px) + (cur.y - py) * (cur.y - py) + (cur.z - pz) * (cur.z - pz)) : 0.0f;
            snprintf(selLabel, sizeof(selLabel), "#%d/%d  %s  (%.1fm)", g_devSelectedIdx + 1, totalCount, WorldProps::GetTypeLabel(cur.type), dist);
        }
        else
        {
            snprintf(selLabel, sizeof(selLabel), "No props yet - click + above");
        }
        const float midW = innerW - (navW + btnGap) * 2.0f;
        DrawUtils::DrawRoundedRect(pDevice, ex + pad + navW + btnGap, ry, midW, rowH, 3.0f * uiScale, COL_PANEL);
        DrawUtils::DrawRoundedBorder(pDevice, ex + pad + navW + btnGap, ry, midW, rowH, 3.0f * uiScale, 1.0f * uiScale, totalCount > 0 ? COL_PURPLE : COL_BORDER);
        if (s_pSmallFont)
        {
            RECT rcSel = { static_cast<LONG>(ex + pad + navW + btnGap), static_cast<LONG>(ry), static_cast<LONG>(ex + pad + navW + btnGap + midW), static_cast<LONG>(ry + rowH) };
            s_pSmallFont->DrawTextA(nullptr, selLabel, -1, &rcSel, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, totalCount > 0 ? COL_TEXT : COL_MUTED);
        }

        if (DrawSnowyButton(pDevice, s_pSmallFont, ">", ex + pad + innerW - navW, ry, navW, rowH, mouseX, mouseY, uiDown, uiClicked, uiScale, totalCount <= 1))
        {
            g_devSelectedIdx = (g_devSelectedIdx + 1) % totalCount;
            SyncDevAnchor(g_devSelectedIdx);
        }
        ry += rowH + rowGap;

        // Row 3: Exact world coordinate readout
        char coordBuf[128];
        if (totalCount > 0)
        {
            const WorldPropEntry& cur = entries[g_devSelectedIdx];
            snprintf(coordBuf, sizeof(coordBuf), "X: %.3f   Y: %.3f   Z: %.3f", cur.x, cur.y, cur.z);
        }
        else
        {
            snprintf(coordBuf, sizeof(coordBuf), "Hold RMB to rotate camera while placing");
        }
        if (s_pSmallFont)
        {
            RECT rcC = { static_cast<LONG>(ex + pad), static_cast<LONG>(ry), static_cast<LONG>(ex + edW - pad), static_cast<LONG>(ry + rowH * 0.85f) };
            s_pSmallFont->DrawTextA(nullptr, coordBuf, -1, &rcC, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, totalCount > 0 ? COL_TEXT2 : COL_MUTED);
        }
        ry += rowH * 0.85f + rowGap;

        // Rows 4-8: Sliders (relative to anchor for fine millimeter precision)
        if (totalCount > 0)
        {
            WorldPropEntry& cur = entries[g_devSelectedIdx];
            float offX = std::clamp(cur.x - g_devAnchorX, -30.0f, 30.0f);
            float offY = std::clamp(cur.y - g_devAnchorY, -30.0f, 30.0f);
            float offZ = std::clamp(cur.z - g_devAnchorZ, -10.0f, 35.0f);

            if (DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Move X", ex + pad, ry, innerW, rowH, -30.0f, 30.0f, 0.01f, offX, "%+.2fm", mouseX, mouseY, uiDown, uiClicked, 101, uiScale))
            {
                cur.x = g_devAnchorX + offX;
                cur.snapGroundOnLoad = false;
            }
            ry += rowH + rowGap;

            if (DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Move Y", ex + pad, ry, innerW, rowH, -30.0f, 30.0f, 0.01f, offY, "%+.2fm", mouseX, mouseY, uiDown, uiClicked, 102, uiScale))
            {
                cur.y = g_devAnchorY + offY;
                cur.snapGroundOnLoad = false;
            }
            ry += rowH + rowGap;

            if (DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Move Z", ex + pad, ry, innerW, rowH, -10.0f, 35.0f, 0.01f, offZ, "%+.2fm", mouseX, mouseY, uiDown, uiClicked, 103, uiScale))
            {
                cur.z = g_devAnchorZ + offZ;
                cur.snapGroundOnLoad = false;
                cur.groundResolved = true;
            }
            ry += rowH + rowGap;

            DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Pitch X", ex + pad, ry, innerW, rowH, -180.0f, 180.0f, 0.5f, cur.rotX, "%.1f deg", mouseX, mouseY, uiDown, uiClicked, 106, uiScale);
            ry += rowH + rowGap;

            DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Roll Y", ex + pad, ry, innerW, rowH, -180.0f, 180.0f, 0.5f, cur.rotY, "%.1f deg", mouseX, mouseY, uiDown, uiClicked, 107, uiScale);
            ry += rowH + rowGap;

            DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Heading", ex + pad, ry, innerW, rowH, 0.0f, 360.0f, 0.5f, cur.headingDeg, "%.1f deg", mouseX, mouseY, uiDown, uiClicked, 104, uiScale);
            ry += rowH + rowGap;

            DrawEditorSliderWithNudge(pDevice, s_pFont, s_pSmallFont, "Scale", ex + pad, ry, innerW, rowH, 0.25f, 6.00f, 0.01f, cur.scale, "%.2fx", mouseX, mouseY, uiDown, uiClicked, 105, uiScale);
            ry += rowH + rowGap + 2.0f * uiScale;
        }
        else
        {
            ry += (rowH + rowGap) * 7.0f + 2.0f * uiScale;
        }

        // Row 11: Quick placement tools
        if (DrawSnowyButton(pDevice, s_pSmallFont, "Snap Ground", ex + pad, ry, bW3, rowH, mouseX, mouseY, uiDown, uiClicked, uiScale, totalCount == 0))
        {
            if (WorldProps::SnapPropToGround(g_devSelectedIdx))
            {
                SyncDevAnchor(g_devSelectedIdx);
                ShowToast("Snapped Z");
            }
        }
        if (DrawSnowyButton(pDevice, s_pSmallFont, "To Me", ex + pad + bW3 + btnGap, ry, bW3, rowH, mouseX, mouseY, uiDown, uiClicked, uiScale, totalCount == 0))
        {
            if (WorldProps::MovePropToPlayer(g_devSelectedIdx))
            {
                SyncDevAnchor(g_devSelectedIdx);
                ShowToast("Moved to you");
            }
        }
        const char* winLbl = (totalCount > 0 && entries[g_devSelectedIdx].winterOnly) ? "Winter: ON" : "Winter: OFF";
        if (DrawSnowyButton(pDevice, s_pSmallFont, winLbl, ex + pad + (bW3 + btnGap) * 2.0f, ry, bW3, rowH, mouseX, mouseY, uiDown, uiClicked, uiScale, totalCount == 0))
        {
            entries[g_devSelectedIdx].winterOnly = !entries[g_devSelectedIdx].winterOnly;
            ShowToast(entries[g_devSelectedIdx].winterOnly ? "Winter only" : "Always visible");
        }
        ry += rowH + rowGap;

        // Row 12: Bottom persistence + close actions (4 buttons)
        const float bW4 = (innerW - btnGap * 3.0f) / 4.0f;
        const float bH4 = rowH + 2.0f * uiScale;
        if (DrawSnowyButton(pDevice, s_pSmallFont, "Save INI", ex + pad, ry, bW4, bH4, mouseX, mouseY, uiDown, uiClicked, uiScale, false, true))
        {
            if (WorldProps::SaveToIni())
            {
                char msg[96];
                snprintf(msg, sizeof(msg), "[HDacc] Saved %d prop(s) to world_props.ini", static_cast<int>(WorldProps::GetEntries().size()));
                SampUtils::AddChatMessage(msg, 0xFFA78BFA);
                ShowToast("Saved to world_props.ini");
            }
            else
            {
                ShowToast("Save failed!");
            }
        }
        if (DrawSnowyButton(pDevice, s_pSmallFont, "Delete", ex + pad + bW4 + btnGap, ry, bW4, bH4, mouseX, mouseY, uiDown, uiClicked, uiScale, totalCount == 0))
        {
            if (WorldProps::DeleteProp(g_devSelectedIdx))
            {
                if (g_devSelectedIdx >= static_cast<int>(WorldProps::GetEntries().size()))
                    g_devSelectedIdx = static_cast<int>(WorldProps::GetEntries().size()) - 1;
                SyncDevAnchor(g_devSelectedIdx);
                ShowToast("Deleted");
            }
        }
        if (DrawSnowyButton(pDevice, s_pSmallFont, "Reload", ex + pad + (bW4 + btnGap) * 2.0f, ry, bW4, bH4, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            WorldProps::LoadFromIni();
            g_devSelectedIdx = WorldProps::GetEntries().empty() ? -1 : 0;
            SyncDevAnchor(g_devSelectedIdx);
            ShowToast("Reloaded!");
        }
        if (DrawSnowyButton(pDevice, s_pSmallFont, "Close", ex + pad + (bW4 + btnGap) * 3.0f, ry, bW4, bH4, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Close();
            cleanupAndExit();
            return;
        }

        if (s_pSmallFont)
        {
            const float footY = ey + edH - 22.0f * uiScale;
            RECT rcF = { static_cast<LONG>(ex + pad), static_cast<LONG>(footY), static_cast<LONG>(ex + edW - pad), static_cast<LONG>(footY + 18.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr,
                g_devWalkMode ? "WALKING ACTIVE | M-Click or F4 to edit UI" : "M-Click or F4 to walk | Hold RMB look | /dev",
                -1, &rcF, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, g_devWalkMode ? COL_GREEN : COL_MUTED);
        }

        DrawBottomToast(pDevice, s_pSmallFont, screenW, screenH, uiScale);

        if (!g_devWalkMode && !(g_activeSlider == 0 && !g_devDragging && (GetAsyncKeyState(VK_RBUTTON) & 0x8000)))
            DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);

        cleanupAndExit();
        return;
    }

    // =========================================================================
    // B. Standard /mods -> More settings -> Pets Window
    // =========================================================================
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

    const int colRows = 6;
    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Count, colRows);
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

    // Window shadow & dark background (zero full-screen dimming)
    DrawUtils::DrawRoundedRect(pDevice, winX + 4.0f * uiScale, winY + 6.0f * uiScale, winW, winH, 6.0f * uiScale, COL_SHADOW);
    DrawUtils::DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * uiScale, COL_WIN_BG);
    DrawUtils::DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);
    DrawUtils::DrawFilledBox(pDevice, winX + 1.0f, winY + 1.0f, winW - 2.0f, 2.0f * uiScale, COL_PURPLE);

    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
    if (s_pTitleFont)
        s_pTitleFont->DrawTextA(nullptr, "Settings - HD Accessories", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaW * 0.5f, winY + titleH * 0.5f, 6.0f * uiScale, 1.8f * uiScale, closeHover ? 0xFFFFFFFF : COL_MUTED);
    if (closeHover && uiClicked)
    {
        Close();
        cleanupAndExit();
        return;
    }

    DrawUtils::DrawFilledBox(pDevice, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);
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
        s_pSmallFont->DrawTextA(nullptr, "HD ACCESSORIES", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

        RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
        s_pSmallFont->DrawTextA(nullptr, "POSITION PER SKIN", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
    }

    const char* hoveredRailTip = (!g_dragging && s_resizingEdge == 0 && railBtnHovered)
        ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
        : nullptr;
    float hoveredRailTipCy = secLabelY + 9.0f * uiScale;

    if (ModuriNav::DrawLeftRail(
            pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Count,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mouseX, mouseY, uiDown, uiClicked, uiScale,
            DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
            hoveredRailTip, hoveredRailTipCy))
    {
        cleanupAndExit();
        return;
    }

    // =========================================================================
    // Column 1: HD Accessories Feature Toggles + Notes
    // =========================================================================
    float c1y = rowsTopY;

    if (DrawSnowyToggle(pDevice, s_pFont, "Enable HD Parrot", Config::GetEnableParrot(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetEnableParrot(!Config::GetEnableParrot());
        Config::Save();
        ShowToast(Config::GetEnableParrot() ? "Enabled (relog for model)" : "Disabled (relog for vanilla)");
    }
    c1y += btnH + gap;

    if (DrawSnowyToggle(pDevice, s_pFont, "Wing Wave Animation", Config::GetParrotWingAnim(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetParrotWingAnim(!Config::GetParrotWingAnim());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    if (DrawSnowyToggle(pDevice, s_pFont, "Random Eye Blinking", Config::GetParrotEyeBlink(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetParrotEyeBlink(!Config::GetParrotEyeBlink());
        Config::Save();
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    if (DrawSnowyToggle(pDevice, s_pFont, "Enable HD Santa Hat", Config::GetEnableSantaHat(),
                        col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
    {
        Config::SetEnableSantaHat(!Config::GetEnableSantaHat());
        Config::Save();
        ShowToast(Config::GetEnableSantaHat() ? "Enabled (relog for model)" : "Disabled (relog for vanilla)");
    }
    c1y += btnH + gap;

    // Seasonal world props (Snowmen, Xmas Trees, Holiday Lights) live under /snow -> Holiday Lights & Decor
    {
        const float info1H = (btnH + gap) * 2.0f - gap;
        DrawUtils::DrawRoundedRect(pDevice, col1X, c1y, colW, info1H, 4.0f * uiScale, COL_PANEL);
        DrawUtils::DrawRoundedBorder(pDevice, col1X, c1y, colW, info1H, 4.0f * uiScale, 1.0f * uiScale, COL_BORDER);
        if (s_pSmallFont)
        {
            RECT rcS = { static_cast<LONG>(col1X + 14.0f * uiScale), static_cast<LONG>(c1y + 10.0f * uiScale), static_cast<LONG>(col1X + colW - 14.0f * uiScale), static_cast<LONG>(c1y + info1H - 8.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "Winter Holiday Decor & Trees:\nToggle Summer/Winter or Holiday Lights & Decor in /snow.", -1, &rcS, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_MUTED);
        }
    }

    // =========================================================================
    // Column 2: Active Accessory Detection & Per-Skin Position Editor Launcher
    // =========================================================================
    float c2y = rowsTopY;
    const int accCount = PetBridge::GetActiveAccessoryCount();
    if (accCount > 0 && g_selectedAccIdx >= accCount)
        g_selectedAccIdx = 0;
    const ActivePetInfo pet = PetBridge::GetActiveLocalPet(g_selectedAccIdx);

    {
        const float cardH = btnH * 2.0f + gap;
        DrawUtils::DrawRoundedRect(pDevice, col2X, c2y, colW, cardH, 4.0f * uiScale, COL_PANEL);
        DrawUtils::DrawRoundedBorder(pDevice, col2X, c2y, colW, cardH, 4.0f * uiScale, 1.0f * uiScale, pet.found ? COL_PURPLE : COL_BORDER);

        const float swW = (accCount > 1) ? 72.0f * uiScale : 0.0f;
        if (accCount > 1)
        {
            const float swX = col2X + colW - swW - 10.0f * uiScale;
            const float swY = c2y + 10.0f * uiScale;
            const float swH = 24.0f * uiScale;
            if (DrawSnowyButton(pDevice, s_pSmallFont, "Next", swX, swY, swW, swH, mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                g_selectedAccIdx = (g_selectedAccIdx + 1) % accCount;
            }
        }

        if (s_pFont)
        {
            char line1[80];
            if (pet.found)
                snprintf(line1, sizeof(line1), "%s #%d (Skin #%d)", PetBridge::GetModelLabel(pet.modelId), pet.modelId, pet.skinId);
            else
                snprintf(line1, sizeof(line1), "No Active Accessory Attached");

            RECT rc1 = { static_cast<LONG>(col2X + 14.0f * uiScale), static_cast<LONG>(c2y + 10.0f * uiScale), static_cast<LONG>(col2X + colW - 14.0f * uiScale - swW), static_cast<LONG>(c2y + 36.0f * uiScale) };
            s_pFont->DrawTextA(nullptr, line1, -1, &rc1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, pet.found ? COL_TEXT : COL_MUTED);
        }

        if (s_pSmallFont)
        {
            char line2[128];
            if (pet.found)
            {
                snprintf(line2, sizeof(line2), "Slot %d | %s\nOffset: %.3f, %.3f, %.3f",
                    pet.slot,
                    pet.hasSavedEntry ? "Saved Custom Override" : "Server Default Position",
                    pet.current.offX, pet.current.offY, pet.current.offZ);
            }
            else
            {
                snprintf(line2, sizeof(line2), "Equip a parrot or Santa hat on the server first,\nthen click Edit Position below.");
            }
            RECT rc2 = { static_cast<LONG>(col2X + 14.0f * uiScale), static_cast<LONG>(c2y + 40.0f * uiScale), static_cast<LONG>(col2X + colW - 14.0f * uiScale), static_cast<LONG>(c2y + cardH - 8.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, line2, -1, &rc2, DT_LEFT | DT_TOP | DT_WORDBREAK, pet.hasSavedEntry ? COL_GREEN : COL_MUTED);
        }
    }
    c2y += (btnH * 2.0f + gap) + gap;

    // Button: Edit Position (opens compact floating Live Position Editor)
    if (DrawSnowyButton(pDevice, s_pFont, "Edit Position (Live)", col2X, c2y, colW, btnH,
                        mouseX, mouseY, uiDown, uiClicked, uiScale, !pet.found, pet.found))
    {
        if (PetBridge::BeginEdit(g_edInitial, g_edPetInfo, g_selectedAccIdx))
        {
            g_edDraft = g_edInitial;
            g_edUniformScale = (g_edInitial.scaleX + g_edInitial.scaleY + g_edInitial.scaleZ) / 3.0f;
            g_edUniformScale = std::clamp(g_edUniformScale, 0.50f, 1.60f);
            s_isOpen = false;
            g_editorOpen = true;
            g_openTick = GetTickCount();
            cleanupAndExit();
            return;
        }
    }
    c2y += btnH + gap;

    // Button: Reset Saved Position for Current Skin
    if (DrawSnowyButton(pDevice, s_pFont, "Reset Current Skin Position", col2X, c2y, colW, btnH,
                        mouseX, mouseY, uiDown, uiClicked, uiScale, !(pet.found && pet.hasSavedEntry)))
    {
        PetBridge::ResetSkinPosition(pet.slot, pet.skinId, pet.modelId);
        ShowToast("Server default restored");
    }
    c2y += btnH + gap;

    // Info Card: How acc_positions.ini works
    {
        const float info2H = (btnH + gap) * 2.0f - gap;
        DrawUtils::DrawRoundedRect(pDevice, col2X, c2y, colW, info2H, 4.0f * uiScale, COL_PANEL);
        DrawUtils::DrawRoundedBorder(pDevice, col2X, c2y, colW, info2H, 4.0f * uiScale, 1.0f * uiScale, COL_BORDER);
        if (s_pSmallFont)
        {
            RECT rcI = { static_cast<LONG>(col2X + 14.0f * uiScale), static_cast<LONG>(c2y + 10.0f * uiScale), static_cast<LONG>(col2X + colW - 14.0f * uiScale), static_cast<LONG>(c2y + info2H - 8.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "Positions save per Skin ID to acc_positions.ini.\nAny skin without a saved entry keeps the server's default placement automatically.", -1, &rcI, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_MUTED);
        }
    }

    // =========================================================================
    // Bottom Action Row + Footer + Resize Grip + Toast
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
        s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /hdacc  /mods", -1, &rcFoot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

    ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * uiScale, hoveredRailTipCy, uiScale);

    DrawBottomToast(pDevice, s_pSmallFont, screenW, screenH, uiScale);

    DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);
    cleanupAndExit();
}
