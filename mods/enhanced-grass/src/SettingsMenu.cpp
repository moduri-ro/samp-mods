#include "SettingsMenu.h"
#include "Config.h"
#include "EnhancedGrass.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "ModuriNav.h"
#include "MenuIcons.h"

#include "game_sa/CPad.h"
#include "game_sa/CGame.h"
#include "RenderWare.h"
#include "plugin.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>

bool SettingsMenu::s_isOpen = false;
ID3DXFont* SettingsMenu::s_pFont = nullptr;
ID3DXFont* SettingsMenu::s_pTitleFont = nullptr;
ID3DXFont* SettingsMenu::s_pSmallFont = nullptr;

namespace
{
    struct MenuVertex2D
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_MENU2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    // MODURI.RO Snowy Compact / Dark OLED Color Tokens
    constexpr DWORD COL_WIN_BG    = D3DCOLOR_ARGB(252, 14, 15, 22);     // #0E0F16 Window Bg
    constexpr DWORD COL_BTN       = D3DCOLOR_ARGB(255, 5, 5, 9);        // #050509 (--btn)
    constexpr DWORD COL_BTN_H     = D3DCOLOR_ARGB(255, 21, 21, 31);     // #15151F (--btn-h)
    constexpr DWORD COL_BTN_ACT   = D3DCOLOR_ARGB(255, 29, 29, 44);     // #1D1D2C (:active)
    constexpr DWORD COL_DD_SEL    = D3DCOLOR_ARGB(255, 21, 21, 30);     // #15151E Active / Selected card fill
    constexpr DWORD COL_DD_SEL_H  = D3DCOLOR_ARGB(255, 29, 29, 42);     // #1D1D2A Active / Selected card hover
    constexpr DWORD COL_DD_SEL_B  = D3DCOLOR_ARGB(255, 46, 48, 68);     // #2E3044 Clean neutral active border
    constexpr DWORD COL_DD_UNSEL  = D3DCOLOR_ARGB(255, 168, 174, 196);  // #A8AEC4 Unselected item text
    constexpr DWORD COL_BORDER    = D3DCOLOR_ARGB(255, 35, 35, 47);     // #23232F (--border)
    constexpr DWORD COL_TEXT      = D3DCOLOR_ARGB(255, 232, 232, 240);  // #E8E8F0 (--text)
    constexpr DWORD COL_MUTED     = D3DCOLOR_ARGB(255, 154, 154, 176);  // #9A9AB0 (--muted)
    constexpr DWORD COL_THUMB     = D3DCOLOR_ARGB(255, 59, 59, 94);     // #3B3B5E (--thumb)
    constexpr DWORD COL_THUMB_H   = D3DCOLOR_ARGB(255, 74, 74, 120);    // #4A4A78 (--thumb-h)
    constexpr DWORD COL_ACCENT    = D3DCOLOR_ARGB(255, 139, 92, 246);   // #8B5CF6 (--accent)
    constexpr DWORD COL_SHADOW    = D3DCOLOR_ARGB(130, 0, 0, 0);        // Drop shadow

    DWORD g_lastActionTick = 0;
    DWORD g_openTick = 0;
    bool g_fontRegistered = false;
    float g_uiScale = 1.0f;

    float g_winPosX = -1.0f;
    float g_winPosY = -1.0f;
    bool g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;
    int g_activeSlider = 0;

    std::string g_toastText = "";
    DWORD g_toastTick = 0;

    void ShowToast(const char* msg = "Saved")
    {
        g_toastText = msg ? msg : "Saved";
        g_toastTick = GetTickCount();
    }

    HWND GetMainWindow()
    {
        if (RsGlobal.ps && RsGlobal.ps->window)
            return RsGlobal.ps->window;
        return GetActiveWindow();
    }

    void RegisterInterFont()
    {
        if (g_fontRegistered) return;
        g_fontRegistered = ModuriFont::EnsureInterLoaded();
    }

    void DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h * 0.5f));
        if (r <= 0.5f)
        {
            MenuIcons::DrawFilledBox(pDevice, x, y, w, h, color);
            return;
        }

        constexpr int segs = 6;
        std::vector<MenuVertex2D> verts;
        verts.reserve((segs + 1) * 4 + 2);
        verts.push_back({ x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, color });

        const float pi = 3.14159265f;
        const float halfPi = pi * 0.5f;

        auto addCorner = [&](float cx, float cy, float startAng) {
            for (int i = 0; i <= segs; ++i)
            {
                float a = startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                verts.push_back({ cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, color });
            }
        };

        addCorner(x + w - r, y + r,     -halfPi);
        addCorner(x + w - r, y + h - r, 0.0f);
        addCorner(x + r,     y + h - r, halfPi);
        addCorner(x + r,     y + r,     pi);
        verts.push_back(verts[1]);

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(verts.size() - 2), verts.data(), sizeof(MenuVertex2D));
    }

    void DrawRoundedBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, float thickness, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h * 0.5f));
        constexpr int segs = 6;
        const int totalPts = (segs + 1) * 4;
        std::vector<MenuVertex2D> verts((totalPts + 1) * 2);

        const float pi = 3.14159265f;
        const float halfPi = pi * 0.5f;
        const float rIn = (std::max)(0.0f, r - thickness);

        struct Corner { float cxOut, cyOut, cxIn, cyIn, startAng; };
        Corner corners[4] = {
            { x + w - r, y + r,     x + w - thickness - rIn, y + thickness + rIn,     -halfPi },
            { x + w - r, y + h - r, x + w - thickness - rIn, y + h - thickness - rIn, 0.0f },
            { x + r,     y + h - r, x + thickness + rIn,     y + h - thickness - rIn, halfPi },
            { x + r,     y + r,     x + thickness + rIn,     y + thickness + rIn,     pi }
        };

        int idx = 0;
        for (int c = 0; c < 4; ++c)
        {
            for (int i = 0; i <= segs; ++i)
            {
                float a = corners[c].startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                float ca = cosf(a);
                float sa = sinf(a);
                verts[idx * 2 + 0] = { corners[c].cxOut + ca * r,   corners[c].cyOut + sa * r,   0.0f, 1.0f, color };
                verts[idx * 2 + 1] = { corners[c].cxIn  + ca * rIn, corners[c].cyIn  + sa * rIn, 0.0f, 1.0f, color };
                ++idx;
            }
        }
        verts[idx * 2 + 0] = verts[0];
        verts[idx * 2 + 1] = verts[1];

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, static_cast<UINT>(totalPts * 2), verts.data(), sizeof(MenuVertex2D));
    }

    void DrawModIconByType(IDirect3DDevice9* pDevice, int iconType, float cx, float cy, DWORD col)
    {
        if (iconType == 0) MenuIcons::DrawIconHUD(pDevice, cx, cy, col);
        else if (iconType == 1) MenuIcons::DrawIconGauge(pDevice, cx, cy, col);
        else if (iconType == 2) MenuIcons::DrawIconMap(pDevice, cx, cy, col);
        else if (iconType == 3) MenuIcons::DrawIconCrosshair(pDevice, cx, cy, col);
        else if (iconType == 4) MenuIcons::DrawIconMinimap(pDevice, cx, cy, col);
        else if (iconType == 5) MenuIcons::DrawIconDialogs(pDevice, cx, cy, col);
        else if (iconType == 6) MenuIcons::DrawIconGrass(pDevice, cx, cy, col);
        else if (iconType == 7) MenuIcons::DrawIconFixes(pDevice, cx, cy, col);
        else if (iconType == 8) MenuIcons::DrawIconModManager(pDevice, cx, cy, col);
        else if (iconType == 9) MenuIcons::DrawIconNeon(pDevice, cx, cy, col);
        else if (iconType == 10) MenuIcons::DrawIconBorderless(pDevice, cx, cy, col);
    }

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text, float x, float y, float w, float h, float mouseX, float mouseY, bool lmbDown, bool uiClicked)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * g_uiScale, borCol);

        if (pFont && text)
        {
            RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            pFont->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
        }
        return (hovered && uiClicked);
    }

    bool DrawSnowyToggle(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* label, bool state, float x, float y, float w, float h, float mouseX, float mouseY, bool lmbDown, bool uiClicked)
    {
        char fullText[128];
        sprintf_s(fullText, "%s %s", label, state ? "Enabled" : "Disabled");

        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (state ? (hovered ? COL_DD_SEL_H : COL_DD_SEL) : (hovered ? COL_BTN_H : COL_BTN));
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : (state ? COL_DD_SEL_B : COL_BORDER);
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * g_uiScale, borCol);

        if (state)
        {
            DrawRoundedRect(pDevice, x + 4.0f * g_uiScale, y + 9.0f * g_uiScale, 3.0f * g_uiScale, h - 18.0f * g_uiScale, 1.5f * g_uiScale, COL_ACCENT);
            MenuIcons::DrawIconCheck(pDevice, x + w - 20.0f * g_uiScale, y + h * 0.5f, COL_ACCENT, g_uiScale);
        }

        RECT rc = { static_cast<LONG>(x + 26.0f * g_uiScale), static_cast<LONG>(y), static_cast<LONG>(x + w - 26.0f * g_uiScale), static_cast<LONG>(y + h) };
        if (pFont)
            pFont->DrawTextA(nullptr, fullText, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE, state ? COL_TEXT : COL_MUTED);
        return (hovered && uiClicked);
    }

    bool DrawSnowySlider(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name, float x, float y, float w, float h, float minVal, float maxVal, float& val, const char* formatStr, float mouseX, float mouseY, bool lmbDown, bool lmbClicked, int sliderId)
    {
        float labelW = 122.0f * g_uiScale;
        if (pFont && name)
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, name, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            labelW = (std::max)(labelW, textW + 8.0f * g_uiScale);
        }
        labelW = (std::min)(labelW, w * 0.48f);

        RECT rcName = { static_cast<LONG>(x + 4.0f * g_uiScale), static_cast<LONG>(y), static_cast<LONG>(x + labelW - 4.0f * g_uiScale), static_cast<LONG>(y + h) };
        if (pFont && name)
            pFont->DrawTextA(nullptr, name, -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float trackX = x + labelW;
        const float trackW = w - labelW;
        const float trackH = h;
        const float trackY = y;
        const float thumbW = 38.0f * g_uiScale;

        const bool hovered = (mouseX >= trackX && mouseX <= trackX + trackW && mouseY >= trackY && mouseY <= trackY + trackH);
        if (hovered && lmbClicked && g_activeSlider == 0)
            g_activeSlider = sliderId;

        bool changed = false;
        if (g_activeSlider == sliderId)
        {
            if (lmbDown)
            {
                const float usableW = trackW - thumbW;
                float pct = (usableW > 0.0f) ? ((mouseX - (trackX + thumbW * 0.5f)) / usableW) : 0.0f;
                pct = std::clamp(pct, 0.0f, 1.0f);
                float newVal = minVal + pct * (maxVal - minVal);
                if (fabsf(newVal - val) > 0.001f)
                {
                    val = newVal;
                    changed = true;
                }
            }
            else
            {
                g_activeSlider = 0;
                Config::Save();
                ShowToast("Saved");
            }
        }

        const bool isActive = (g_activeSlider == sliderId);
        const DWORD trackBor = (hovered || isActive) ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, trackX, trackY, trackW, trackH, rad, COL_BTN);
        DrawRoundedBorder(pDevice, trackX, trackY, trackW, trackH, rad, 1.0f * g_uiScale, trackBor);

        const float t = std::clamp((val - minVal) / (maxVal - minVal), 0.0f, 1.0f);
        const float thumbX = trackX + 1.0f + t * (trackW - thumbW - 2.0f);
        const float thumbY = trackY + 1.0f;
        const float thumbH = trackH - 2.0f;
        DrawRoundedRect(pDevice, thumbX, thumbY, thumbW, thumbH, 2.0f * g_uiScale, (hovered || isActive) ? COL_THUMB_H : COL_THUMB);

        char valBuf[32];
        sprintf_s(valBuf, formatStr, val);
        RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(trackY), static_cast<LONG>(trackX + trackW), static_cast<LONG>(trackY + trackH) };
        if (pFont)
            pFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        return changed;
    }

    static bool DrawColorToneOption(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* label,
                                    DWORD swatchColor, bool selected,
                                    float x, float y, float w, float h,
                                    float mouseX, float mouseY, bool lmbDown, bool lmbClicked)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bg = selected ? COL_DD_SEL
            : (hovered ? (lmbDown ? COL_BTN_ACT : COL_BTN_H) : COL_BTN);
        const DWORD bor = selected ? COL_ACCENT : (hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER);
        const float rad = 3.0f * g_uiScale;

        DrawRoundedRect(pDevice, x, y, w, h, rad, bg);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * g_uiScale, bor);

        const float sw = 12.0f * g_uiScale;
        const float sx = x + 12.0f * g_uiScale;
        const float sy = y + (h - sw) * 0.5f;
        DrawRoundedRect(pDevice, sx, sy, sw, sw, 3.0f * g_uiScale, swatchColor);
        DrawRoundedBorder(pDevice, sx, sy, sw, sw, 3.0f * g_uiScale, 1.0f * g_uiScale, D3DCOLOR_ARGB(140, 255, 255, 255));

        RECT rc = { static_cast<LONG>(sx + sw + 10.0f * g_uiScale), static_cast<LONG>(y), static_cast<LONG>(x + w - 10.0f * g_uiScale), static_cast<LONG>(y + h) };
        if (pFont && label)
            pFont->DrawTextA(nullptr, label, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, selected ? COL_TEXT : COL_DD_UNSEL);

        return (hovered && lmbClicked);
    }

    static void __cdecl CmdGrass(const char* params)
    {
        if (params && *params)
        {
            while (*params == ' ') params++;
            if (_stricmp(params, "on") == 0 || _stricmp(params, "1") == 0 || _stricmp(params, "enable") == 0)
            {
                Config::SetEnabled(true);
                SampUtils::AddChatMessage("{8B5CF6}[EnhancedGrass] {F2F2F7}3D Procedural Grass: {34D399}ACTIVAT (ON){F2F2F7}!", 0xFFFFFFFF);
                return;
            }
            else if (_stricmp(params, "off") == 0 || _stricmp(params, "0") == 0 || _stricmp(params, "disable") == 0)
            {
                Config::SetEnabled(false);
                SampUtils::AddChatMessage("{8B5CF6}[EnhancedGrass] {F2F2F7}3D Procedural Grass: {EF4444}DEZACTIVAT (OFF){F2F2F7}.", 0xFFFFFFFF);
                return;
            }
        }
        SettingsMenu::Toggle();
    }
}

void SettingsMenu::Initialize()
{
    s_isOpen = false;
    g_activeSlider = 0;

    SampUtils::RegisterChatCommand("modgrass", CmdGrass);
    SampUtils::RegisterChatCommand("grassmod", CmdGrass);
    SampUtils::RegisterChatCommand("iarba", CmdGrass);

    auto moduriCmd = [](const char*) {
        if (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen())
        {
            SettingsMenu::Close();
            ModuriNav::CloseAnyOpenMenu();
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
    };
    SampUtils::RegisterChatCommand("moduri", moduriCmd);
    SampUtils::RegisterChatCommand("mods", moduriCmd);
}

void SettingsMenu::Shutdown()
{
    if (s_isOpen)
    {
        SampUtils::ToggleCursor(false);
    }
    ReleaseFonts();
    s_isOpen = false;
    g_activeSlider = 0;
}

void SettingsMenu::Toggle()
{
    if (s_isOpen)
        Close();
    else
        Open();
}

void SettingsMenu::Open(float x, float y)
{
    if (x >= 0.0f && y >= 0.0f)
    {
        g_winPosX = x;
        g_winPosY = y;
    }
    else
    {
        g_winPosX = -1.0f;
        g_winPosY = -1.0f;
    }
    s_isOpen = true;
    g_activeSlider = 0;
    g_openTick = GetTickCount();
    SampUtils::ToggleCursor(true);
    while (ShowCursor(TRUE) < 0);
    SetCursor(LoadCursor(NULL, IDC_ARROW));
}

void SettingsMenu::Close()
{
    if (s_isOpen)
    {
        s_isOpen = false;
        g_dragging = false;
        g_activeSlider = 0;
        SampUtils::ToggleCursor(false);
        while (ShowCursor(FALSE) >= 0);
        CPad* pad = CPad::GetPad(0);
        if (pad)
        {
            pad->DisablePlayerControls = 0;
            CPad::ClearMouseHistory();
        }
    }
}

bool SettingsMenu::IsOpen()
{
    return s_isOpen;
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

extern "C" __declspec(dllexport) void Moduri_OpenGrassSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseGrassSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsGrassSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

extern "C" __declspec(dllexport) bool Moduri_IsGrassEnabled()
{
    return Config::IsEnabled();
}

extern "C" __declspec(dllexport) void Moduri_SetGrassEnabled(bool enabled)
{
    if (Config::IsEnabled() != enabled)
    {
        Config::SetEnabled(enabled);
        Config::Save();
    }
}

void SettingsMenu::EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
{
    if (!pDevice)
        return;

    RegisterInterFont();
    const char* fontFace = g_fontRegistered ? "Inter" : "Segoe UI";

    const int targetMainH  = std::clamp(static_cast<int>(21.0f * uiScale + 0.5f), 13, 70);
    const int targetTitleH = std::clamp(static_cast<int>(24.0f * uiScale + 0.5f), 15, 80);
    const int targetSmallH = std::clamp(static_cast<int>(17.0f * uiScale + 0.5f), 11, 60);

    static int s_curFontH = 0;
    if (s_pFont && s_curFontH != targetMainH)
    {
        ReleaseFonts();
    }
    s_curFontH = targetMainH;

    if (!s_pFont)
    {
        D3DXCreateFontA(pDevice, targetMainH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontFace, &s_pFont);
        if (!s_pFont)
            D3DXCreateFontA(pDevice, targetMainH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                "Segoe UI", &s_pFont);
    }

    if (!s_pTitleFont)
    {
        D3DXCreateFontA(pDevice, targetTitleH, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontFace, &s_pTitleFont);
        if (!s_pTitleFont)
            D3DXCreateFontA(pDevice, targetTitleH, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                "Segoe UI", &s_pTitleFont);
    }

    if (!s_pSmallFont)
    {
        D3DXCreateFontA(pDevice, targetSmallH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontFace, &s_pSmallFont);
        if (!s_pSmallFont)
            D3DXCreateFontA(pDevice, targetSmallH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                "Segoe UI", &s_pSmallFont);
    }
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

void SettingsMenu::DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy)
{
    if (!pDevice) return;
    const float s = std::clamp(g_uiScale, 0.85f, 2.2f);
    auto DrawArrowPoly = [&](float ox, float oy, DWORD color) {
        MenuVertex2D verts[12] = {
            { ox + 0.0f * s,  oy + 0.0f * s,  0.0f, 1.0f, color },
            { ox + 0.0f * s,  oy + 17.0f * s, 0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
            { ox + 7.5f * s,  oy + 19.5f * s, 0.0f, 1.0f, color },
            { ox + 10.5f * s, oy + 18.0f * s, 0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
            { ox + 10.5f * s, oy + 18.0f * s, 0.0f, 1.0f, color },
            { ox + 7.5f * s,  oy + 11.5f * s, 0.0f, 1.0f, color },
            { ox + 0.0f * s,  oy + 0.0f * s,  0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
            { ox + 12.0f * s, oy + 12.0f * s, 0.0f, 1.0f, color }
        };
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 4, verts, sizeof(MenuVertex2D));
    };

    DrawArrowPoly(cx + 1.0f * s, cy + 1.0f * s, D3DCOLOR_ARGB(120, 0, 0, 0));
    DrawArrowPoly(cx - 1.0f * s, cy,            D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx + 1.0f * s, cy,            D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx,            cy - 1.0f * s, D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx,            cy + 1.0f * s, D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx,            cy,            D3DCOLOR_ARGB(255, 255, 255, 255));
}

void SettingsMenu::Process()
{
    const DWORD now = GetTickCount();
    if (!s_isOpen)
        return;

    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
    {
        g_lastActionTick = now;
        Toggle();
        return;
    }

    SampUtils::ToggleCursor(true);

    CPad* pad = CPad::GetPad(0);
    if (pad)
    {
        pad->DisablePlayerControls = 1;
    }
    CPad::NewMouseControllerState.x = 0.0f;
    CPad::NewMouseControllerState.y = 0.0f;
    CPad::NewMouseControllerState.z = 0.0f;
    CPad::NewMouseControllerState.lmb = 0;
    CPad::NewMouseControllerState.rmb = 0;
    CPad::ClearMouseHistory();
}

void SettingsMenu::Render()
{
    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (pDevice)
    {
        Render(pDevice);
    }
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    Process();
    if (!s_isOpen || !pDevice)
        return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = (RsGlobal.maximumWidth > 0) ? static_cast<float>(RsGlobal.maximumWidth) : static_cast<float>(vp.Width);
    const float screenH = (RsGlobal.maximumHeight > 0) ? static_cast<float>(RsGlobal.maximumHeight) : static_cast<float>(vp.Height);
    g_uiScale = std::clamp(screenH / 1080.0f, 0.65f, 3.5f);

    EnsureFonts(pDevice, g_uiScale);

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

    auto finishAndExit = [&]() {
        s_pMenuSB->Apply();
        pDevice->SetTransform(D3DTS_WORLD, &matWorld);
        pDevice->SetTransform(D3DTS_VIEW, &matView);
        pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
        pDevice->SetViewport(&vp);
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    };

    D3DVIEWPORT9 screenVp = { 0, 0, static_cast<DWORD>(screenW), static_cast<DWORD>(screenH), 0.0f, 1.0f };
    pDevice->SetViewport(&screenVp);

    pDevice->SetPixelShader(nullptr);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    pDevice->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    pDevice->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    pDevice->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
        D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
        D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);

    POINT pt = { 0, 0 };
    GetCursorPos(&pt);
    HWND hWnd = GetMainWindow();
    ScreenToClient(hWnd, &pt);
    RECT clientRect{};
    GetClientRect(hWnd, &clientRect);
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
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Grass))
            availMods.push_back(m);
    }

    // =========================================================================
    // RESPONSIVE RESOLUTION-SCALED DESIGN (MODURI.RO SNOWY COMPACT / DARK OLED)
    // Single-Page 3D Grass layout with permanent Left Mods Sidebar
    // =========================================================================
    static int s_resizingEdge = 0;
    static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
    bool railCollapsed = ModuriNav::IsRailCollapsed();
    float colFactor = ModuriNav::GetColWidthFactor();
    const float padX = 14.0f * g_uiScale;
    const float splitGap = 14.0f * g_uiScale;
    const float colGap = 12.0f * g_uiScale;
    const float baseColW = 314.0f;
    float railW = (railCollapsed ? 44.0f : 192.0f) * g_uiScale;
    float colW = baseColW * colFactor * g_uiScale;
    float rightAreaOffX = padX + railW + splitGap * 2.0f;
    float rightAreaW = colW * 2.0f + colGap;
    float winW = rightAreaOffX + rightAreaW + padX;
    const float btnH = 42.0f * g_uiScale;
    const float gap = 9.0f * g_uiScale;
    const float titleH = 48.0f * g_uiScale;

    const int col1Rows = 4;
    const int col2Rows = 4;
    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Grass, (std::max)(col1Rows, col2Rows));
    const float winH = titleH + 30.0f * g_uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * g_uiScale;

    if (g_winPosX < 0.0f || g_winPosY < 0.0f || g_winPosX > screenW - 80.0f || g_winPosY > screenH - 80.0f)
    {
        g_winPosX = (screenW - winW) * 0.5f;
        g_winPosY = (screenH - winH) * 0.5f;
    }

    bool resizeHover = false;
    ModuriNav::UpdateWindowResize(
        mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, false,
        padX, splitGap, colGap, baseColW, titleH, g_uiScale,
        g_winPosX, g_winPosY, winW, winH,
        railCollapsed, colFactor,
        s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
        resizeHover);
    if (s_resizingEdge != 0)
    {
        railW = (railCollapsed ? 44.0f : 192.0f) * g_uiScale;
        colW = baseColW * colFactor * g_uiScale;
        rightAreaOffX = padX + railW + splitGap * 2.0f;
        rightAreaW = colW * 2.0f + colGap;
        winW = rightAreaOffX + rightAreaW + padX;
    }

    const float closeAreaW = 42.0f * g_uiScale;
    const bool inTitleBar = (mouseX >= g_winPosX && mouseX <= g_winPosX + winW - closeAreaW &&
                             mouseY >= g_winPosY && mouseY <= g_winPosY + titleH);
    if (lmbClicked && inTitleBar && g_activeSlider == 0 && s_resizingEdge == 0)
    {
        g_dragging = true;
        g_dragOffX = mouseX - g_winPosX;
        g_dragOffY = mouseY - g_winPosY;
    }
    if (lmbReleased)
    {
        g_dragging = false;
    }
    if (g_dragging && lmbDown)
    {
        g_winPosX = mouseX - g_dragOffX;
        g_winPosY = mouseY - g_dragOffY;
    }
    g_winPosX = std::clamp(g_winPosX, 4.0f, (std::max)(4.0f, screenW - winW - 4.0f));
    g_winPosY = std::clamp(g_winPosY, 4.0f, (std::max)(4.0f, screenH - winH - 4.0f));

    const float winX = g_winPosX;
    const float winY = g_winPosY;
    const bool uiClicked = lmbClicked && !g_dragging && (g_activeSlider == 0) && (s_resizingEdge == 0);
    const bool uiDown = lmbDown && !g_dragging && (s_resizingEdge == 0);

    // Window container
    DrawRoundedRect(pDevice, winX + 4.0f * g_uiScale, winY + 6.0f * g_uiScale, winW, winH, 6.0f * g_uiScale, COL_SHADOW);
    DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * g_uiScale, COL_WIN_BG);
    DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * g_uiScale, 1.0f * g_uiScale, COL_BORDER);

    // Title bar
    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * g_uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
    if (s_pTitleFont)
        s_pTitleFont->DrawTextA(nullptr, "Settings - 3D Grass", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    // Close button (vector X)
    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    const float cxCross = closeAreaX + closeAreaW * 0.5f;
    const float cyCross = winY + titleH * 0.5f;
    const DWORD crossCol = closeHover ? 0xFFFFFFFF : COL_MUTED;
    MenuIcons::DrawThickLine(pDevice, cxCross - 6.0f * g_uiScale, cyCross - 6.0f * g_uiScale, cxCross + 6.0f * g_uiScale, cyCross + 6.0f * g_uiScale, 1.8f * g_uiScale, crossCol);
    MenuIcons::DrawThickLine(pDevice, cxCross + 6.0f * g_uiScale, cyCross - 6.0f * g_uiScale, cxCross - 6.0f * g_uiScale, cyCross + 6.0f * g_uiScale, 1.8f * g_uiScale, crossCol);
    if (closeHover && uiClicked)
    {
        Close();
        finishAndExit();
        return;
    }

    // Top hairline divider & full-height sidebar divider
    MenuIcons::DrawFilledBox(pDevice, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);
    const float sepX = winX + padX + railW + splitGap;
    MenuIcons::DrawFilledBox(pDevice, sepX, winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

    const float secLabelY = winY + titleH + 8.0f * g_uiScale;
    const float rowsTopY = secLabelY + 22.0f * g_uiScale;
    const float rx = winX + padX;
    const float rightX = winX + rightAreaOffX;
    const float col1X = rightX;
    const float col2X = rightX + colW + colGap;

    bool railToggled = false;
    bool railBtnHovered = false;
    ModuriNav::DrawRailHeader(pDevice, s_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, g_uiScale, railToggled, railBtnHovered);

    if (s_pSmallFont)
    {
        RECT rcCol1Cap = { static_cast<LONG>(col1X + 2.0f * g_uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * g_uiScale) };
        s_pSmallFont->DrawTextA(nullptr, "GRASS & DENSITY", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

        RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * g_uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * g_uiScale) };
        s_pSmallFont->DrawTextA(nullptr, "WIND & INTERACTION", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
    }

    const char* hoveredRailTip = (!g_dragging && s_resizingEdge == 0 && g_activeSlider == 0 && railBtnHovered)
        ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
        : nullptr;
    float hoveredRailTipCy = secLabelY + 9.0f * g_uiScale;

    // 1. Left Permanent Mods Rail (with collapsible More settings)
    if (ModuriNav::DrawLeftRail(
            pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Grass,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mouseX, mouseY, uiDown, uiClicked, g_uiScale,
            DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
            hoveredRailTip, hoveredRailTipCy))
    {
        finishAndExit();
        return;
    }

    // 2. Column 1: Grass & Distance (3 rows)
    float c1y = rowsTopY;

    if (DrawSnowyToggle(pDevice, s_pFont, "3D Grass", Config::IsEnabled(), col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
    {
        Config::SetEnabled(!Config::IsEnabled());
        ShowToast("Saved");
    }
    c1y += btnH + gap;

    {
        float val = Config::GetViewDistance();
        if (DrawSnowySlider(pDevice, s_pFont, "View Distance", col1X, c1y, colW, btnH, 80.0f, 600.0f, val, "%.0fm", mouseX, mouseY, uiDown, uiClicked, 1))
            Config::SetViewDistance(val);
        c1y += btnH + gap;
    }

    {
        float val = Config::GetDensityScale();
        if (DrawSnowySlider(pDevice, s_pFont, "Density", col1X, c1y, colW, btnH, 0.25f, 2.00f, val, "%.2fx", mouseX, mouseY, uiDown, uiClicked, 2))
            Config::SetDensityScale(val);
        c1y += btnH + gap;
    }

    if (DrawColorToneOption(pDevice, s_pFont, "Color: Fresh Green", D3DCOLOR_ARGB(255, 86, 134, 42), Config::GetColorTone() == 0,
                            col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
    {
        Config::SetColorTone(0);
        ShowToast("Saved");
    }

    // 3. Column 2: Style & Motion (4 rows)
    float c2y = rowsTopY;

    {
        float val = Config::GetHeightScale();
        if (DrawSnowySlider(pDevice, s_pFont, "Blade Height", col2X, c2y, colW, btnH, 0.40f, 2.00f, val, "%.2fx", mouseX, mouseY, uiDown, uiClicked, 3))
            Config::SetHeightScale(val);
        c2y += btnH + gap;
    }

    {
        float val = Config::GetWindScale();
        if (DrawSnowySlider(pDevice, s_pFont, "Wind Strength", col2X, c2y, colW, btnH, 0.00f, 2.00f, val, "%.2fx", mouseX, mouseY, uiDown, uiClicked, 4))
            Config::SetWindScale(val);
        c2y += btnH + gap;
    }

    if (DrawSnowyToggle(pDevice, s_pFont, "Player Trample", Config::GetTrample(), col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
    {
        Config::SetTrample(!Config::GetTrample());
        ShowToast("Saved");
    }
    c2y += btnH + gap;

    if (DrawColorToneOption(pDevice, s_pFont, "Color: Warm Olive", D3DCOLOR_ARGB(255, 134, 124, 62), Config::GetColorTone() == 1,
                            col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
    {
        Config::SetColorTone(1);
        ShowToast("Saved");
    }

    // 4. Bottom Action Row (Reset & Close side by side) + Footer
    const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
    if (DrawSnowyButton(pDevice, s_pFont, "Reset to Defaults", col1X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
    {
        Config::ResetToDefaults();
        g_activeSlider = 0;
        ShowToast("Reset!");
    }

    if (DrawSnowyButton(pDevice, s_pFont, "Close", col2X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
    {
        Close();
        finishAndExit();
        return;
    }

    const float footY = winY + winH - 28.0f * g_uiScale;
    RECT rcMuted = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * g_uiScale) };
    if (s_pSmallFont)
        s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /modgrass  /mods", -1, &rcMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

    ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * g_uiScale, hoveredRailTipCy, g_uiScale);

    // Toast notification
    const DWORD nowTick = GetTickCount();
    if (!g_toastText.empty() && (nowTick - g_toastTick < 1000))
    {
        RECT rcCalc = { 0, 0, 0, 0 };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float minW  = 120.0f * g_uiScale;
        const float toastW = (std::max)(minW, textW + 36.0f * g_uiScale);
        const float toastH = 34.0f * g_uiScale;
        const float toastX = (screenW - toastW) * 0.5f;
        const float toastY = screenH - 60.0f * g_uiScale;
        DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * g_uiScale, COL_BTN_H);
        DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * g_uiScale, 1.0f * g_uiScale, COL_ACCENT);
        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
    }

    DrawCursor(pDevice, mouseX, mouseY);
    finishAndExit();
}
