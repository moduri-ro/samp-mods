#include "SettingsMenu.h"
#include "Config.h"
#include "DialogRenderer.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "RenderWare.h"
#include "CPad.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

bool SettingsMenu::s_isOpen = false;
int SettingsMenu::s_activeCategory = 0;
ID3DXFont* SettingsMenu::s_pFont = nullptr;
ID3DXFont* SettingsMenu::s_pTitleFont = nullptr;
ID3DXFont* SettingsMenu::s_pSmallFont = nullptr;

namespace
{
    constexpr DWORD COL_WIN_BG  = D3DCOLOR_ARGB(255, 11, 11, 18);   // #0B0B12
    constexpr DWORD COL_BORDER  = D3DCOLOR_ARGB(255, 35, 35, 47);   // #23232F
    constexpr DWORD COL_BTN     = D3DCOLOR_ARGB(255, 5, 5, 9);      // #050509
    constexpr DWORD COL_BTN_H   = D3DCOLOR_ARGB(255, 21, 21, 31);   // #15151F
    constexpr DWORD COL_BTN_ACT = D3DCOLOR_ARGB(255, 26, 26, 38);   // #1A1A26
    constexpr DWORD COL_ACCENT  = D3DCOLOR_ARGB(255, 139, 92, 246); // #8B5CF6
    constexpr DWORD COL_TEXT    = D3DCOLOR_ARGB(255, 232, 232, 240);// #E8E8F0
    constexpr DWORD COL_MUTED   = D3DCOLOR_ARGB(255, 154, 154, 176);// #9A9AB0
    constexpr DWORD COL_THUMB     = D3DCOLOR_ARGB(255, 59, 59, 94);   // #3B3B5E
    constexpr DWORD COL_THUMB_H   = D3DCOLOR_ARGB(255, 78, 78, 122);  // #4E4E7A
    constexpr DWORD COL_DD_SEL    = D3DCOLOR_ARGB(255, 21, 21, 30);   // #15151E Selected / Active card fill
    constexpr DWORD COL_DD_SEL_H  = D3DCOLOR_ARGB(255, 29, 29, 42);   // #1D1D2A Selected / Active card hover
    constexpr DWORD COL_DD_SEL_B  = D3DCOLOR_ARGB(255, 46, 48, 68);   // #2E3044 Clean neutral active border
    constexpr DWORD COL_DD_UNSEL  = D3DCOLOR_ARGB(255, 168, 174, 196);// #A8AEC4 Unselected item text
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

    struct DropdownItem
    {
        std::string label;
        int valueTag = 0;
        int modIconType = -1;
    };

    struct ActiveDropdown
    {
        int id = 0;
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        int selectedIdx = 0;
        std::vector<DropdownItem> items;
    } g_activeDropdown;

    bool g_colorPickerOpen = false;
    float g_colorPickerX = 0.0f;
    float g_colorPickerY = 0.0f;
    bool g_draggingWheel = false;

    struct AccentPreset
    {
        const char* nameEn;
        const char* nameRo;
        int r, g, b;
    };

    const AccentPreset kAccentPresets[] = {
        { "Purple", "Mov",        139,  92, 246 },
        { "Cyan",   "Cian",        34, 211, 238 },
        { "Blue",   "Albastru",    59, 130, 246 },
        { "Green",  "Verde",       34, 197,  94 },
        { "Gold",   "Auriu",      245, 158,  11 },
        { "Red",    "Rosu",       239,  68,  68 },
        { "Pink",   "Roz",        236,  72, 153 },
        { "White",  "Alb",        232, 232, 240 }
    };
    constexpr int kAccentPresetCount = sizeof(kAccentPresets) / sizeof(kAccentPresets[0]);

    void FormatAccentName(int r, int g, int b, bool ro, char* outBuf, size_t bufSz)
    {
        for (int i = 0; i < kAccentPresetCount; ++i)
        {
            if (kAccentPresets[i].r == r && kAccentPresets[i].g == g && kAccentPresets[i].b == b)
            {
                sprintf_s(outBuf, bufSz, "%s", ro ? kAccentPresets[i].nameRo : kAccentPresets[i].nameEn);
                return;
            }
        }
        sprintf_s(outBuf, bufSz, "#%02X%02X%02X", r, g, b);
    }

    void RgbToHueSat(int r, int g, int b, float& outHue, float& outSat)
    {
        const float rf = r / 255.0f;
        const float gf = g / 255.0f;
        const float bf = b / 255.0f;
        const float maxC = (std::max)(rf, (std::max)(gf, bf));
        const float minC = (std::min)(rf, (std::min)(gf, bf));
        const float delta = maxC - minC;

        outSat = (maxC > 1e-4f) ? (delta / maxC) : 0.0f;
        if (delta < 1e-4f)
        {
            outHue = 0.0f;
            return;
        }
        if (rf >= maxC)      outHue = (gf - bf) / delta;
        else if (gf >= maxC) outHue = 2.0f + (bf - rf) / delta;
        else                 outHue = 4.0f + (rf - gf) / delta;
        outHue /= 6.0f;
        if (outHue < 0.0f) outHue += 1.0f;
    }

    void HsvToRgb(float h, float s, float v, int& outR, int& outG, int& outB)
    {
        float r = v, g = v, b = v;
        if (s > 1e-4f)
        {
            const float hh = (h - floorf(h)) * 6.0f;
            const int i = static_cast<int>(hh);
            const float ff = hh - static_cast<float>(i);
            const float p = v * (1.0f - s);
            const float q = v * (1.0f - s * ff);
            const float t = v * (1.0f - s * (1.0f - ff));
            switch (i % 6)
            {
            case 0: r = v; g = t; b = p; break;
            case 1: r = q; g = v; b = p; break;
            case 2: r = p; g = v; b = t; break;
            case 3: r = p; g = q; b = v; break;
            case 4: r = t; g = p; b = v; break;
            case 5: r = v; g = p; b = q; break;
            }
        }
        outR = std::clamp(static_cast<int>(r * 255.0f + 0.5f), 0, 255);
        outG = std::clamp(static_cast<int>(g * 255.0f + 0.5f), 0, 255);
        outB = std::clamp(static_cast<int>(b * 255.0f + 0.5f), 0, 255);
    }

    void DrawColorWheelFan(IDirect3DDevice9* pDevice, float cx, float cy, float radius)
    {
        if (!pDevice || radius <= 0.0f) return;
        constexpr int segs = 64;
        DrawUtils::Vertex2D verts[segs + 2];
        verts[0] = { cx, cy, 0.0f, 1.0f, 0xFFFFFFFF };
        for (int i = 0; i <= segs; ++i)
        {
            const float hue = static_cast<float>(i) / static_cast<float>(segs);
            const float ang = hue * 2.0f * 3.14159265f;
            int r = 255, g = 255, b = 255;
            HsvToRgb(hue, 1.0f, 1.0f, r, g, b);
            verts[i + 1] = { cx + cosf(ang) * radius, cy + sinf(ang) * radius, 0.0f, 1.0f, D3DCOLOR_ARGB(255, r, g, b) };
        }
        DrawUtils::SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segs, verts, sizeof(DrawUtils::Vertex2D));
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

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text, float x, float y, float w, float h,
                         float mouseX, float mouseY, bool lmbDown, bool uiClicked, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        if (pFont && text)
        {
            if (text[0] == '<' && text[1] == '-' && text[2] == ' ')
            {
                const char* cleanText = text + 3;
                RECT rcCalc = { 0, 0, 0, 0 };
                pFont->DrawTextA(nullptr, cleanText, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
                const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
                const float arrowW = 14.0f * uiScale;
                const float arrowGap = 9.0f * uiScale;
                const float startX = x + (w - (arrowW + arrowGap + textW)) * 0.5f;
                const float arrowCy = y + h * 0.5f;

                MenuIcons::DrawThickLine(pDevice, startX + 0.5f, arrowCy, startX + arrowW, arrowCy, 1.6f * uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy + 0.3f, startX + 5.5f * uiScale, arrowCy - 5.0f * uiScale, 1.6f * uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy - 0.3f, startX + 5.5f * uiScale, arrowCy + 5.0f * uiScale, 1.6f * uiScale, COL_TEXT);

                RECT rc = { static_cast<LONG>(startX + arrowW + arrowGap), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
                pFont->DrawTextA(nullptr, cleanText, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            }
            else
            {
                RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
                pFont->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            }
        }
        return hovered && uiClicked;
    }

    bool DrawSnowyToggle(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* label, bool state,
                         float x, float y, float w, float h, float mouseX, float mouseY, bool lmbDown, bool uiClicked, float uiScale)
    {
        char fullText[128];
        sprintf_s(fullText, "%s %s", label, state ? "Enabled" : "Disabled");

        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (state ? (hovered ? COL_DD_SEL_H : COL_DD_SEL) : (hovered ? COL_BTN_H : COL_BTN));
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : (state ? COL_DD_SEL_B : COL_BORDER);
        const float rad = 3.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        if (state)
        {
            DrawUtils::DrawRoundedRect(pDevice, x + 4.0f * uiScale, y + 9.0f * uiScale, 3.0f * uiScale, h - 18.0f * uiScale, 1.5f * uiScale, COL_ACCENT);
            MenuIcons::DrawIconCheck(pDevice, x + w - 20.0f * uiScale, y + h * 0.5f, COL_ACCENT, uiScale);
        }

        RECT rc = { static_cast<LONG>(x + 26.0f * uiScale), static_cast<LONG>(y), static_cast<LONG>(x + w - 26.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont)
            pFont->DrawTextA(nullptr, fullText, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE, state ? COL_TEXT : COL_MUTED);
        return hovered && uiClicked;
    }

    bool DrawSnowyDropdown(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* curText, float x, float y, float w, float h,
                           bool isOpen, float mouseX, float mouseY, bool lmbDown, bool uiClicked,
                           bool hasSwatch, DWORD swatchCol, int modIconType, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : ((hovered || isOpen) ? COL_BTN_H : COL_BTN);
        const DWORD borCol = isOpen ? COL_ACCENT : (hovered ? D3DCOLOR_ARGB(255, 56, 58, 82) : COL_BORDER);
        const float rad = 3.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        float textLeft = x + 12.0f * uiScale;
        if (hasSwatch)
        {
            const float swH = 16.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, x + 12.0f * uiScale, y + (h - swH) * 0.5f, swH, swH, 2.0f * uiScale, (swatchCol & 0x00FFFFFF) | 0xFF000000);
            DrawUtils::DrawRoundedBorder(pDevice, x + 12.0f * uiScale, y + (h - swH) * 0.5f, swH, swH, 2.0f * uiScale, 1.0f * uiScale, D3DCOLOR_ARGB(180, 0, 0, 0));
            textLeft = x + 36.0f * uiScale;
        }
        else if (modIconType >= 0)
        {
            DrawModIconByType(pDevice, modIconType, x + 24.0f * uiScale, y + h * 0.5f, COL_ACCENT);
            textLeft = x + 44.0f * uiScale;
        }

        RECT rc = { static_cast<LONG>(textLeft), static_cast<LONG>(y), static_cast<LONG>(x + w - 30.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont && curText)
            pFont->DrawTextA(nullptr, curText, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float triCx = x + w - 18.0f * uiScale;
        const float triCy = y + h * 0.5f;
        const float triSz = 5.0f * uiScale;
        DrawUtils::Vertex2D tri[3];
        if (isOpen)
        {
            tri[0] = { triCx,         triCy - triSz,        0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + triSz, triCy + triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx - triSz, triCy + triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
        }
        else
        {
            tri[0] = { triCx - triSz, triCy - triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + triSz, triCy - triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx,         triCy + triSz,        0.0f, 1.0f, COL_TEXT };
        }
        DrawUtils::SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(DrawUtils::Vertex2D));
        return hovered && uiClicked;
    }

    bool DrawSnowySliderInt(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name,
                            float x, float y, float w, float h, int minVal, int maxVal, int& val,
                            const char* suffix, float mouseX, float mouseY, bool lmbDown, bool lmbClicked,
                            int sliderId, float uiScale)
    {
        float labelW = 128.0f * uiScale;
        if (pFont && name)
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, name, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            labelW = (std::max)(labelW, textW + 8.0f * uiScale);
        }
        labelW = (std::min)(labelW, w * 0.48f);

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
        const float thumbX = trackX + 1.0f + t * (trackW - thumbW - 2.0f);
        DrawUtils::DrawRoundedRect(pDevice, thumbX, y + 1.0f, thumbW, h - 2.0f, 2.0f * uiScale, (hovered || isActive) ? COL_THUMB_H : COL_THUMB);

        char valBuf[32];
        sprintf_s(valBuf, "%d%s", val, suffix ? suffix : "");
        RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(y), static_cast<LONG>(trackX + trackW), static_cast<LONG>(y + h) };
        if (pFont)
            pFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        return changed;
    }

    void ApplyDropdownChoice(int dropdownId, const DropdownItem& item)
    {
        if (dropdownId == 1)
        {
            Config::SetThemeStyle(item.valueTag);
            Config::Save();
            DialogRenderer::InvalidateLayout();
            ShowToast("Saved");
        }
        else if (dropdownId == 2)
        {
            Config::SetSearchMode(item.valueTag);
            Config::Save();
            DialogRenderer::InvalidateLayout();
            ShowToast("Saved");
        }
    }

    void CmdDialogs(const char*)
    {
        if (SettingsMenu::IsOpen())
        {
            SettingsMenu::Close();
        }
        else
        {
            ModuriNav::CloseAnyOpenMenu();
            SettingsMenu::Open();
        }
    }

    void TryRegisterSampCommand()
    {
        SampUtils::ProcessChatCommands();
        if (g_sampCmdRegistered || !SampUtils::IsSampAvailable())
            return;

        SampUtils::RegisterChatCommand("moddialogs", CmdDialogs);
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
        SampUtils::RegisterChatCommand("hudmods", moduriCmd);
        g_sampCmdRegistered = true;
    }
}

void SettingsMenu::Initialize()
{
    TryRegisterSampCommand();
}

void SettingsMenu::Shutdown()
{
    if (s_isOpen && !SampUtils::IsDialogActive())
        SampUtils::ToggleCursor(false);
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
    s_activeCategory = 0;
    g_activeDropdown.id = 0;
    g_colorPickerOpen = false;
    g_draggingWheel = false;
    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Close()
{
    if (!s_isOpen)
        return;
    s_isOpen = false;
    g_dragging = false;
    g_activeDropdown.id = 0;
    g_colorPickerOpen = false;
    g_draggingWheel = false;

    if (!SampUtils::IsDialogActive() || !Config::GetEnabled())
    {
        SampUtils::ToggleCursor(false);
        CPad* pad = CPad::GetPad(0);
        if (pad)
        {
            pad->DisablePlayerControls = 0;
            CPad::ClearMouseHistory();
        }
        SampUtils::FreezeGameControls(false);
    }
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

extern "C" __declspec(dllexport) void Moduri_OpenDialogsSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseDialogsSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsDialogsSettingsOpen()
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
    ModuriWelcome::Update(Config::GetIniPath().c_str());
    const DWORD now = GetTickCount();
    if (!s_isOpen)
        return;

    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
    {
        g_lastActionTick = now;
        if (g_activeDropdown.id != 0)
        {
            g_activeDropdown.id = 0;
        }
        else if (g_colorPickerOpen)
        {
            g_colorPickerOpen = false;
            g_draggingWheel = false;
        }
        else
        {
            g_suppressEscUntilTick = now + 260;
            Close();
        }
        return;
    }

    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
    CPad* pad = CPad::GetPad(0);
    if (pad)
        pad->DisablePlayerControls = 1;
    CPad::NewMouseControllerState.x = 0.0f;
    CPad::NewMouseControllerState.y = 0.0f;
    CPad::NewMouseControllerState.z = 0.0f;
    CPad::NewMouseControllerState.lmb = 0;
    CPad::NewMouseControllerState.rmb = 0;
    CPad::ClearMouseHistory();
}

void SettingsMenu::Render()
{
    Process();
    if (!s_isOpen)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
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
    const float screenW = (RsGlobal.maximumWidth > 0) ? static_cast<float>(RsGlobal.maximumWidth) : static_cast<float>(vp.Width);
    const float screenH = (RsGlobal.maximumHeight > 0) ? static_cast<float>(RsGlobal.maximumHeight) : static_cast<float>(vp.Height);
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
    HWND hGameWnd = RsGlobal.ps ? RsGlobal.ps->window : GetActiveWindow();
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
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Dialogs))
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

    const int col1Rows = 6;
    const int col2Rows = 6;
    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Dialogs, (std::max)(col1Rows, col2Rows));
    const float winH = titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

    if (g_winPosX < 0.0f || g_winPosY < 0.0f || g_winPosX > screenW - 80.0f || g_winPosY > screenH - 80.0f)
    {
        g_winPosX = (screenW - winW) * 0.5f;
        g_winPosY = (screenH - winH) * 0.5f;
    }

    const bool wasPickerOpen = g_colorPickerOpen;
    const bool popupOpen = (g_activeDropdown.id != 0) || g_colorPickerOpen;
    bool resizeHover = false;
    ModuriNav::UpdateWindowResize(
        mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, popupOpen,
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
        g_activeDropdown.id = 0;
        g_colorPickerOpen = false;
    }

    const float closeAreaW = 42.0f * uiScale;
    const bool inTitleBar = (mouseX >= g_winPosX && mouseX <= g_winPosX + winW - closeAreaW &&
                             mouseY >= g_winPosY && mouseY <= g_winPosY + titleH);

    if (lmbClicked && inTitleBar && !popupOpen && s_resizingEdge == 0)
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
    const int initialDropdownId = g_activeDropdown.id;
    const bool uiClicked = lmbClicked && !popupOpen && !g_dragging && (s_resizingEdge == 0);
    const bool uiDown = lmbDown && !popupOpen && !g_dragging && (s_resizingEdge == 0);

    DrawUtils::DrawRoundedRect(pDevice, winX + 4.0f * uiScale, winY + 6.0f * uiScale, winW, winH, 6.0f * uiScale, COL_SHADOW);
    DrawUtils::DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * uiScale, COL_WIN_BG);
    DrawUtils::DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);

    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
    if (s_pTitleFont)
        s_pTitleFont->DrawTextA(nullptr, "Settings - Dialogs", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    const float cxCross = winX + winW - closeAreaW * 0.5f;
    const float cyCross = winY + titleH * 0.5f;
    DrawUtils::DrawIconCross(pDevice, cxCross, cyCross, 5.5f * uiScale, 1.6f * uiScale, closeHover ? 0xFFFFFFFF : COL_MUTED);
    if (closeHover && (uiClicked || lmbClicked))
    {
        Close();
        cleanupAndExit();
        return;
    }

    // =========================================================================
    // SINGLE-PAGE VIEW — Left Permanent Mods Rail + 2-Column Dialogs Settings
    // =========================================================================
    {
        DrawUtils::DrawFilledBox(pDevice, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);
        const float sepX = winX + padX + railW + splitGap;
        DrawUtils::DrawFilledBox(pDevice, sepX, winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

        const float secLabelY = winY + titleH + 8.0f * uiScale;
        const float rowsTopY = secLabelY + 22.0f * uiScale;
        const float rx = winX + padX;
        const float rightX = winX + rightAreaOffX;
        const float col1X = rightX;
        const float col2X = rightX + colW + colGap;

        bool railToggled = false;
        bool railBtnHovered = false;
        ModuriNav::DrawRailHeader(pDevice, s_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, uiScale, railToggled, railBtnHovered);
        if (railToggled)
        {
            g_activeDropdown.id = 0;
            g_colorPickerOpen = false;
        }

        if (s_pSmallFont)
        {
            RECT rcCol1Cap = { static_cast<LONG>(col1X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "APPEARANCE & THEME", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

            RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "BEHAVIOR & SEARCH", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }

        const char* hoveredRailTip = (!popupOpen && !g_dragging && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredRailTipCy = secLabelY + 9.0f * uiScale;

        // 1. Left Permanent Mods Rail (with collapsible More settings)
        if (ModuriNav::DrawLeftRail(
                pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Dialogs,
                rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
                mouseX, mouseY, uiDown && !popupOpen, uiClicked && !popupOpen, uiScale,
                DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
                hoveredRailTip, hoveredRailTipCy))
        {
            cleanupAndExit();
            return;
        }

        // 2. Column 1: Appearance & Theme (6 rows)
        float c1y = rowsTopY;

        if (DrawSnowyToggle(pDevice, s_pFont, "Modern Dialogs", Config::GetEnabled(),
                            col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetEnabled(!Config::GetEnabled());
            Config::Save();
            DialogRenderer::InvalidateLayout();
            ShowToast("Saved");
        }
        c1y += btnH + gap;

        const char* themeNames[] = { "MODURI Dark OLED", "Midnight Glass", "Compact Slate" };
        const int curTheme = Config::GetThemeStyle();
        if (DrawSnowyDropdown(pDevice, s_pFont, themeNames[curTheme], col1X, c1y, colW, btnH,
                              g_activeDropdown.id == 1, mouseX, mouseY, uiDown, uiClicked, false, 0, -1, uiScale))
        {
            if (g_activeDropdown.id == 1) g_activeDropdown.id = 0;
            else
            {
                g_activeDropdown.id = 1;
                g_activeDropdown.x = col1X;
                g_activeDropdown.y = c1y + btnH + 2.0f * uiScale;
                g_activeDropdown.w = colW;
                g_activeDropdown.selectedIdx = curTheme;
                g_activeDropdown.items.clear();
                for (int i = 0; i < 3; ++i)
                    g_activeDropdown.items.push_back({ themeNames[i], i, -1 });
            }
        }
        c1y += btnH + gap;

        int accR = 139, accG = 92, accB = 246;
        Config::GetAccentColor(accR, accG, accB);
        char accLabel[64], accName[32];
        FormatAccentName(accR, accG, accB, false, accName, sizeof(accName));
        sprintf_s(accLabel, "Accent Color: %s", accName);
        if (DrawSnowyDropdown(pDevice, s_pFont, accLabel, col1X, c1y, colW, btnH, g_colorPickerOpen,
                              mouseX, mouseY, uiDown, uiClicked, true, D3DCOLOR_ARGB(255, accR, accG, accB), -1, uiScale))
        {
            g_colorPickerOpen = !g_colorPickerOpen;
            g_colorPickerX = col1X;
            g_colorPickerY = c1y;
            g_activeDropdown.id = 0;
        }
        c1y += btnH + gap;

        int fontSize = Config::GetFontSize();
        if (DrawSnowySliderInt(pDevice, s_pFont, "Font Size", col1X, c1y, colW, btnH,
                               13, 26, fontSize, "px", mouseX, mouseY, uiDown, uiClicked, 1, uiScale))
        {
            Config::SetFontSize(fontSize);
            DialogRenderer::InvalidateLayout();
        }
        c1y += btnH + gap;

        int opacity = Config::GetOpacity();
        if (DrawSnowySliderInt(pDevice, s_pFont, "Window Opacity", col1X, c1y, colW, btnH,
                               65, 100, opacity, "%", mouseX, mouseY, uiDown, uiClicked, 2, uiScale))
        {
            Config::SetOpacity(opacity);
        }
        c1y += btnH + gap;

        int dim = Config::GetBackdropDim();
        if (DrawSnowySliderInt(pDevice, s_pFont, "Backdrop Dim", col1X, c1y, colW, btnH,
                               0, 70, dim, "%", mouseX, mouseY, uiDown, uiClicked, 3, uiScale))
        {
            Config::SetBackdropDim(dim);
        }
        c1y += btnH + gap;

        const bool showTip = ModuriWelcome::IsTipEnabled(Config::GetIniPath().c_str());
        if (DrawSnowyToggle(pDevice, s_pFont, "Startup Chat Tip", showTip,
                            col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            ModuriWelcome::SetTipEnabled(!showTip, Config::GetIniPath().c_str());
            ShowToast("Saved");
        }

        // 3. Column 2: Behavior & Search (6 rows)
        float c2y = rowsTopY;

        const char* searchNames[] = { "Search: Ctrl+F / Icon", "Search: Smart Auto (12+)", "Search: Always On", "Search: Off" };
        const int curSm = Config::GetSearchMode();
        if (DrawSnowyDropdown(pDevice, s_pFont, searchNames[curSm], col2X, c2y, colW, btnH,
                              g_activeDropdown.id == 2, mouseX, mouseY, uiDown, uiClicked, false, 0, -1, uiScale))
        {
            if (g_activeDropdown.id == 2) g_activeDropdown.id = 0;
            else
            {
                g_activeDropdown.id = 2;
                g_activeDropdown.x = col2X;
                g_activeDropdown.y = c2y + btnH + 2.0f * uiScale;
                g_activeDropdown.w = colW;
                g_activeDropdown.selectedIdx = curSm;
                g_activeDropdown.items.clear();
                for (int i = 0; i < 4; ++i)
                    g_activeDropdown.items.push_back({ searchNames[i], i, -1 });
            }
        }
        c2y += btnH + gap;

        if (DrawSnowyToggle(pDevice, s_pFont, "Open Animation", Config::GetAnimations(),
                            col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetAnimations(!Config::GetAnimations());
            Config::Save();
            ShowToast("Saved");
        }
        c2y += btnH + gap;

        if (DrawSnowyToggle(pDevice, s_pFont, "Save Dialog Data", Config::GetSaveDialogData(),
                            col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetSaveDialogData(!Config::GetSaveDialogData());
            Config::Save();
            ShowToast("Saved");
        }
        c2y += btnH + gap;

        if (DrawSnowyToggle(pDevice, s_pFont, "Input Language Badge", Config::GetShowInputLang(),
                            col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetShowInputLang(!Config::GetShowInputLang());
            Config::Save();
            ShowToast("Saved");
        }
        c2y += btnH + gap;

        if (DrawSnowyToggle(pDevice, s_pFont, "Show Dialog ID", Config::GetShowDialogId(),
                            col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetShowDialogId(!Config::GetShowDialogId());
            Config::Save();
            ShowToast("Saved");
        }
        c2y += btnH + gap;

        if (DrawSnowyToggle(pDevice, s_pFont, "Remember Position", Config::GetRememberPos(),
                            col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::SetRememberPos(!Config::GetRememberPos());
            Config::Save();
            ShowToast("Saved");
        }

        // 4. Bottom Action Row + Footer
        const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
        if (DrawSnowyButton(pDevice, s_pFont, "Reset to Default", col1X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Config::ResetToDefault();
            DialogRenderer::InvalidateLayout();
            g_activeDropdown.id = 0;
            g_colorPickerOpen = false;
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
            s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /moddialogs  /mods", -1, &rcFoot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * uiScale, hoveredRailTipCy, uiScale);
    }

    // Active Dropdown Overlay
    if (initialDropdownId != 0 && g_activeDropdown.id == initialDropdownId && !g_activeDropdown.items.empty())
    {
        const float itemH = 42.0f * uiScale;
        const float ddH = static_cast<float>(g_activeDropdown.items.size()) * itemH + 6.0f * uiScale;
        float ddY = g_activeDropdown.y;
        if (ddY + ddH > screenH - 10.0f)
            ddY = g_activeDropdown.y - btnH - ddH - 4.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, g_activeDropdown.x + 3.0f * uiScale, ddY + 4.0f * uiScale, g_activeDropdown.w, ddH, 4.0f * uiScale, COL_SHADOW);
        DrawUtils::DrawRoundedRect(pDevice, g_activeDropdown.x, ddY, g_activeDropdown.w, ddH, 4.0f * uiScale, COL_BTN);
        DrawUtils::DrawRoundedBorder(pDevice, g_activeDropdown.x, ddY, g_activeDropdown.w, ddH, 4.0f * uiScale, 1.0f * uiScale, COL_ACCENT);

        for (int i = 0; i < static_cast<int>(g_activeDropdown.items.size()); ++i)
        {
            const auto& item = g_activeDropdown.items[i];
            const float iy = ddY + 3.0f * uiScale + static_cast<float>(i) * itemH;
            const bool isSel = (i == g_activeDropdown.selectedIdx);
            const bool hov = (mouseX >= g_activeDropdown.x + 3.0f * uiScale && mouseX <= g_activeDropdown.x + g_activeDropdown.w - 3.0f * uiScale &&
                              mouseY >= iy && mouseY <= iy + itemH);
            const float rowX = g_activeDropdown.x + 4.0f * uiScale;
            const float rowW = g_activeDropdown.w - 8.0f * uiScale;
            const float rowY = iy + 1.5f * uiScale;
            const float rowH = itemH - 3.0f * uiScale;
            if (isSel)
            {
                DrawUtils::DrawRoundedRect(pDevice, rowX, rowY, rowW, rowH, 3.0f * uiScale, hov ? COL_DD_SEL_H : COL_DD_SEL);
                DrawUtils::DrawRoundedRect(pDevice, rowX + 3.0f * uiScale, iy + 7.0f * uiScale,
                                           3.0f * uiScale, itemH - 14.0f * uiScale, 1.5f * uiScale, COL_ACCENT);
            }
            else if (hov)
            {
                DrawUtils::DrawRoundedRect(pDevice, rowX, rowY, rowW, rowH, 3.0f * uiScale, COL_BTN_H);
            }

            float tx = g_activeDropdown.x + 16.0f * uiScale;
            if (item.modIconType >= 0)
            {
                DrawModIconByType(pDevice, item.modIconType, g_activeDropdown.x + 25.0f * uiScale, iy + itemH * 0.5f, isSel ? COL_ACCENT : COL_MUTED);
                tx = g_activeDropdown.x + 44.0f * uiScale;
            }
            RECT rcI = { static_cast<LONG>(tx), static_cast<LONG>(iy), static_cast<LONG>(g_activeDropdown.x + g_activeDropdown.w - 34.0f * uiScale), static_cast<LONG>(iy + itemH) };
            if (s_pFont)
                s_pFont->DrawTextA(nullptr, item.label.c_str(), -1, &rcI, DT_LEFT | DT_VCENTER | DT_SINGLELINE, (isSel || hov) ? COL_TEXT : COL_DD_UNSEL);
            if (isSel)
                MenuIcons::DrawIconCheck(pDevice, g_activeDropdown.x + g_activeDropdown.w - 20.0f * uiScale, iy + itemH * 0.5f, COL_ACCENT, uiScale);

            if (hov && lmbClicked)
            {
                g_activeDropdown.selectedIdx = i;
                ApplyDropdownChoice(initialDropdownId, item);
                g_activeDropdown.id = 0;
                break;
            }
        }

        if (lmbClicked && g_activeDropdown.id != 0)
        {
            const bool insideDd = (mouseX >= g_activeDropdown.x && mouseX <= g_activeDropdown.x + g_activeDropdown.w &&
                                   mouseY >= ddY && mouseY <= ddY + ddH);
            if (!insideDd)
                g_activeDropdown.id = 0;
        }
    }

    // Accent Color Picker Popup (HSV Wheel + 8 Presets)
    if (wasPickerOpen && g_colorPickerOpen)
    {
        const bool popClicked = lmbClicked;
        const float popW = 220.0f * uiScale;
        const float popH = 224.0f * uiScale;
        float popX = winX + winW + 10.0f * uiScale;
        if (popX + popW > screenW - 8.0f)
            popX = winX - popW - 10.0f * uiScale;
        float popY = g_colorPickerY - 20.0f * uiScale;
        popY = std::clamp(popY, 8.0f, (std::max)(8.0f, screenH - popH - 8.0f));

        int curR = 139, curG = 92, curB = 246;
        Config::GetAccentColor(curR, curG, curB);

        DrawUtils::DrawRoundedRect(pDevice, popX + 4.0f * uiScale, popY + 5.0f * uiScale, popW, popH, 5.0f * uiScale, COL_SHADOW);
        DrawUtils::DrawRoundedRect(pDevice, popX, popY, popW, popH, 5.0f * uiScale, COL_WIN_BG);
        DrawUtils::DrawRoundedBorder(pDevice, popX, popY, popW, popH, 5.0f * uiScale, 1.0f * uiScale, COL_ACCENT);

        RECT rcPopTitle = { static_cast<LONG>(popX + 12.0f * uiScale), static_cast<LONG>(popY + 9.0f * uiScale), static_cast<LONG>(popX + 170.0f * uiScale), static_cast<LONG>(popY + 28.0f * uiScale) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "ACCENT COLOR", -1, &rcPopTitle, DT_LEFT | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        const float headSwW = 28.0f * uiScale;
        const float headSwH = 15.0f * uiScale;
        DrawUtils::DrawFilledBox(pDevice, popX + popW - headSwW - 12.0f * uiScale, popY + 9.0f * uiScale, headSwW, headSwH, D3DCOLOR_ARGB(255, curR, curG, curB));
        DrawUtils::DrawRectOutline(pDevice, popX + popW - headSwW - 12.0f * uiScale, popY + 9.0f * uiScale, headSwW, headSwH, 1.0f * uiScale, D3DCOLOR_ARGB(160, 255, 255, 255));

        const float wheelCx = popX + popW * 0.5f;
        const float wheelCy = popY + 94.0f * uiScale;
        const float wheelR  = 60.0f * uiScale;

        DrawColorWheelFan(pDevice, wheelCx, wheelCy, wheelR);
        DrawUtils::DrawCircleOutline(pDevice, wheelCx, wheelCy, wheelR, 1.2f * uiScale, COL_BORDER, 40);

        const float cdx = mouseX - wheelCx;
        const float cdy = mouseY - wheelCy;
        const float cdist = sqrtf(cdx * cdx + cdy * cdy);
        if (popClicked && cdist <= wheelR + 2.0f * uiScale)
            g_draggingWheel = true;
        if (lmbReleased)
        {
            if (g_draggingWheel)
            {
                Config::Save();
                ShowToast("Saved");
            }
            g_draggingWheel = false;
        }
        if (g_draggingWheel && lmbDown)
        {
            float ang = atan2f(cdy, cdx);
            if (ang < 0.0f) ang += 2.0f * 3.14159265f;
            int nr = 0, ng = 0, nb = 0;
            HsvToRgb(ang / (2.0f * 3.14159265f), (std::min)(1.0f, cdist / wheelR), 1.0f, nr, ng, nb);
            Config::SetAccentColor(nr, ng, nb);
        }

        float curHue = 0.0f, curSat = 0.0f;
        RgbToHueSat(curR, curG, curB, curHue, curSat);
        const float curAng = curHue * 2.0f * 3.14159265f;
        const float ringX = wheelCx + cosf(curAng) * (curSat * wheelR);
        const float ringY = wheelCy + sinf(curAng) * (curSat * wheelR);
        DrawUtils::DrawCircleOutline(pDevice, ringX, ringY, 5.5f * uiScale, 1.2f * uiScale, 0xFF000000, 16);
        DrawUtils::DrawCircleOutline(pDevice, ringX, ringY, 4.5f * uiScale, 1.2f * uiScale, 0xFFFFFFFF, 16);

        const float dotRowY = popY + 168.0f * uiScale;
        RECT rcDotTitle = { static_cast<LONG>(popX + 12.0f * uiScale), static_cast<LONG>(dotRowY), static_cast<LONG>(popX + 180.0f * uiScale), static_cast<LONG>(dotRowY + 16.0f * uiScale) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "PRESETS", -1, &rcDotTitle, DT_LEFT | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        const float dotSize = 20.0f * uiScale;
        const float dotSpacing = 5.0f * uiScale;
        const float dotsTotalW = static_cast<float>(kAccentPresetCount) * dotSize + static_cast<float>(kAccentPresetCount - 1) * dotSpacing;
        const float dotsStartX = popX + (popW - dotsTotalW) * 0.5f;
        const float dotsY = dotRowY + 20.0f * uiScale;

        for (int i = 0; i < kAccentPresetCount; ++i)
        {
            const float dotX = dotsStartX + static_cast<float>(i) * (dotSize + dotSpacing);
            const bool dotHover = (mouseX >= dotX && mouseX <= dotX + dotSize && mouseY >= dotsY && mouseY <= dotsY + dotSize);
            DrawUtils::DrawFilledBox(pDevice, dotX, dotsY, dotSize, dotSize, D3DCOLOR_ARGB(255, kAccentPresets[i].r, kAccentPresets[i].g, kAccentPresets[i].b));
            DrawUtils::DrawRectOutline(pDevice, dotX, dotsY, dotSize, dotSize, 1.0f * uiScale, dotHover ? COL_ACCENT : D3DCOLOR_ARGB(200, 0, 0, 0));
            if (dotHover && popClicked)
            {
                Config::SetAccentColor(kAccentPresets[i].r, kAccentPresets[i].g, kAccentPresets[i].b);
                Config::Save();
                ShowToast("Saved");
            }
        }

        const bool insidePopup = (mouseX >= popX && mouseX <= popX + popW && mouseY >= popY && mouseY <= popY + popH);
        const bool insideBtn = (mouseX >= g_colorPickerX && mouseX <= g_colorPickerX + colW && mouseY >= g_colorPickerY && mouseY <= g_colorPickerY + btnH);
        if (popClicked && !insidePopup && !insideBtn)
        {
            g_colorPickerOpen = false;
            g_draggingWheel = false;
        }
    }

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
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_ACCENT);
        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
    }

    DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);
    cleanupAndExit();
}
