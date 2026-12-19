
#include "SettingsMenu.h"
#include "Config.h"
#include "SampUtils.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
    constexpr DWORD COL_BG       = D3DCOLOR_ARGB(255, 11, 11, 18);   // #0B0B12
    constexpr DWORD COL_PANEL    = D3DCOLOR_ARGB(255, 14, 14, 22);   // #0E0E16
    constexpr DWORD COL_BTN      = D3DCOLOR_ARGB(255, 5, 5, 9);      // #050509
    constexpr DWORD COL_BTN_HOV  = D3DCOLOR_ARGB(255, 21, 21, 31);   // #15151F
    constexpr DWORD COL_BORDER   = D3DCOLOR_ARGB(255, 35, 35, 47);   // #23232F
    constexpr DWORD COL_LINE     = D3DCOLOR_ARGB(255, 35, 35, 43);   // #23232B
    constexpr DWORD COL_ROW_SEL  = D3DCOLOR_ARGB(255, 21, 21, 29);   // #15151D
    constexpr DWORD COL_TEXT     = D3DCOLOR_ARGB(255, 232, 232, 240);// #E8E8F0
    constexpr DWORD COL_TEXT2    = D3DCOLOR_ARGB(255, 197, 203, 218);// #C5CBDA
    constexpr DWORD COL_MUTED    = D3DCOLOR_ARGB(255, 154, 154, 176);// #9A9AB0
    constexpr DWORD COL_PURPLE   = D3DCOLOR_ARGB(255, 255, 99, 109); // #8B5CF6
    constexpr DWORD COL_PURPLE_H = D3DCOLOR_ARGB(255, 255, 147, 153);// #A78BFA
    constexpr DWORD COL_THUMB    = D3DCOLOR_ARGB(255, 59, 59, 94);   // #3B3B5E
    constexpr DWORD COL_THUMB_H  = D3DCOLOR_ARGB(255, 84, 84, 128);
    constexpr DWORD COL_RED      = D3DCOLOR_ARGB(255, 239, 68, 68);  // #EF4444

    bool        g_isOpen          = false;
    bool        g_wasLmbDown      = false;
    bool        g_wasEscDown      = false;
    bool        g_draggingWin     = false;
    bool        g_freezeOwned     = false;
    int         g_activeSlider    = -1;
    float       g_dragOffX        = 0.0f;
    float       g_dragOffY        = 0.0f;
    float       g_winX            = -1.0f;
    float       g_winY            = -1.0f;
    float       g_lastFontScale   = 0.0f;
    bool        g_fontRegistered  = false;

    std::string g_toastText;
    DWORD       g_toastUntil      = 0;

    ID3DXFont*        g_pTitleFont = nullptr;
    ID3DXFont*        g_pFont      = nullptr;
    ID3DXFont*        g_pSmallFont = nullptr;
    ID3DXFont*        g_pBadgeFont = nullptr;
    IDirect3DDevice9* g_fontDev    = nullptr;

    void ReleaseFonts()
    {
        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pFont)      { g_pFont->Release();      g_pFont      = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }
        if (g_pBadgeFont) { g_pBadgeFont->Release(); g_pBadgeFont = nullptr; }
        g_fontDev = nullptr;
        g_lastFontScale = 0.0f;
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (g_fontDev && g_fontDev != pDevice)
            ReleaseFonts();

        if (!g_fontRegistered)
            g_fontRegistered = ModuriFont::EnsureInterLoaded();

        if (g_pFont && fabsf(uiScale - g_lastFontScale) < 0.01f)
            return;

        ReleaseFonts();
        g_fontDev = pDevice;
        g_lastFontScale = uiScale;

        const char* face = g_fontRegistered ? "Inter" : "Segoe UI";
        auto makeFont = [&](float px, UINT weight) -> ID3DXFont* {
            ID3DXFont* f = nullptr;
            D3DXCreateFontA(pDevice, (std::max)(11, static_cast<int>(px * uiScale + 0.5f)),
                0, weight, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, &f);
            if (!f)
            {
                D3DXCreateFontA(pDevice, (std::max)(11, static_cast<int>(px * uiScale + 0.5f)),
                    0, weight, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &f);
            }
            return f;
        };
        g_pTitleFont = makeFont(ModuriNav::HeadingFont, FW_SEMIBOLD);
        g_pFont      = makeFont(ModuriNav::MainFont, FW_NORMAL);
        g_pSmallFont = makeFont(ModuriNav::CaptionFont, FW_NORMAL);
        g_pBadgeFont = makeFont(ModuriNav::CaptionFont, FW_NORMAL);
    }

    bool Hit(float mx, float my, float x, float y, float w, float h)
    {
        return mx >= x && mx <= x + w && my >= y && my <= y + h;
    }

    void DrawTextStr(ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD fmt, DWORD col)
    {
        if (!f || !txt) return;
        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        ModuriNav::Text(f,nullptr, txt, -1, &rc, fmt, col);
    }

    void DrawVectorCursor(IDirect3DDevice9* pDevice, float x, float y, float s)
    {
        const float px = x, py = y;
        DrawUtils::Vertex2D fill[3] = {
            { px,              py,               0.0f, 1.0f, 0xFFFFFFFF },
            { px + 14.0f * s,  py + 10.0f * s,   0.0f, 1.0f, 0xFFFFFFFF },
            { px + 5.0f * s,   py + 14.5f * s,   0.0f, 1.0f, 0xFFFFFFFF }
        };
        DrawUtils::SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, fill, sizeof(DrawUtils::Vertex2D));
        DrawUtils::DrawThickLine(pDevice, px, py, px + 14.0f * s, py + 10.0f * s, 1.4f * s, 0xFF0A0A0E);
        DrawUtils::DrawThickLine(pDevice, px + 14.0f * s, py + 10.0f * s, px + 5.0f * s, py + 14.5f * s, 1.4f * s, 0xFF0A0A0E);
        DrawUtils::DrawThickLine(pDevice, px + 5.0f * s, py + 14.5f * s, px, py, 1.4f * s, 0xFF0A0A0E);
    }

    bool DrawToggleRow(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float uiScale,
        const char* label, bool val, float mx, float my, bool lmbClicked)
    {
        return ModuriNav::SettingsRows::option(pDevice,g_pFont,label,val,x,y,w,h,mx,my,lmbClicked);
    }

    bool DrawCycleRow(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float uiScale,
        const char* label, const char* valueTxt, float mx, float my, bool lmbClicked)
    {
        const bool hov = Hit(mx, my, x, y, w, h);
        const DWORD bg  = hov ? 0xFF15151F : 0xFF050509;
        const DWORD bor = hov ? 0xFF34364A : 0xFF23232F;
        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hov);
        DrawTextStr(g_pFont, label, x + 12.0f * uiScale, y, 120.0f * uiScale, h,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hov ? 0xFFE8E8F0 : 0xFFC5CBDA);
        DrawTextStr(g_pSmallFont, valueTxt, x + 120.0f * uiScale, y, w - 132.0f * uiScale, h,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFA78BFA);
        return hov && lmbClicked;
    }

    bool DrawSliderRow(IDirect3DDevice9* pDevice, int sliderId, float x, float y, float w, float h, float uiScale,
        const char* label, float normVal, const char* valTxt, float mx, float my, bool lmbDown, bool lmbClicked, float& outNorm)
    {
        outNorm = ModuriNav::SettingsRows::slider(pDevice,g_pFont,label,valTxt,x,y,w,h,normVal,mx,my,lmbDown,lmbClicked,g_activeSlider,sliderId,-1);
        return outNorm != normVal;
    }

    bool DrawActionBtn(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float uiScale,
        const char* label, DWORD hovBorderCol, float mx, float my, bool lmbClicked)
    {
        const bool hov = Hit(mx, my, x, y, w, h);
        const bool danger = (hovBorderCol == COL_RED);
        const DWORD bg  = hov ? (danger ? 0xFF281318 : 0xFF15151F) : 0xFF050509;
        const DWORD bor = hov ? hovBorderCol : 0xFF23232F;
        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hov);
        DrawTextStr(g_pFont, label, x, y, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
            hov ? (danger ? 0xFFFCA5A5 : 0xFFE8E8F0) : 0xFFC5CBDA);
        return hov && lmbClicked;
    }
}

namespace SettingsMenu
{
    static bool binding = false;
    void Open(float x, float y)
    {
        ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Count);
        Cruise::Cancel();
        binding = false;
        g_isOpen = true;
        g_wasLmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        g_wasEscDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (x >= 0.0f && y >= 0.0f) { g_winX = x; g_winY = y; }
        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        g_freezeOwned = true;
    }

    void Close()
    {
        if (!g_isOpen) return;
        g_isOpen = false;
        g_draggingWin = false;
        g_activeSlider = -1;
        if (g_freezeOwned)
        {
            SampUtils::FreezeGameControls(false);
            g_freezeOwned = false;
        }
        ModuriNav::NotifyMenuClosed();
        SampUtils::ToggleCursor(false);
    }

    bool IsOpen() { return g_isOpen; }

    void Toggle()
    {
        if (g_isOpen) Close();
        else Open(-1.0f, -1.0f);
    }

    void ShowToast(const std::string& text, DWORD durationMs)
    {
        g_toastText = text;
        g_toastUntil = GetTickCount() + durationMs;
    }

    void OnLostDevice()
    {
        ReleaseFonts();
    }

    void OnResetDevice()
    {
    }

    void Indicator(IDirect3DDevice9* dev, const char* text) {
        D3DVIEWPORT9 vp{};
        if (FAILED(dev->GetViewport(&vp))) return;
        float scale=ModuriNav::Scale(float(vp.Width),float(vp.Height));
        EnsureFonts(dev,scale);
        if (!g_pFont) return;
        const float width=210*scale, height=28*scale;
        float x=(vp.Width-width)*.5f,y=vp.Height-86*scale;
        DrawUtils::DrawRoundedRect(dev,x,y,width,height,6*scale,0xe60b0b12);
        DrawTextStr(g_pFont,text,x,y,width,height,DT_CENTER|DT_VCENTER|DT_SINGLELINE,0xff65e9aa);
    }

    void RenderToastOnly(IDirect3DDevice9* pDevice)
    {
        if (!pDevice || g_toastText.empty() || GetTickCount() > g_toastUntil)
            return;

        D3DVIEWPORT9 vp{};
        if (FAILED(pDevice->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240)
            return;
        const float uiScale = (std::clamp)(static_cast<float>(vp.Height) / 1080.0f, 0.72f, 1.35f);
        EnsureFonts(pDevice, uiScale);
        if (!g_pSmallFont) return;

        RECT rcCalc = { 0, 0, 0, 0 };
        ModuriNav::Text(g_pSmallFont,nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float toastW = (std::max)(120.0f * uiScale, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (static_cast<float>(vp.Width) - toastW) * 0.5f;
        const float toastY = static_cast<float>(vp.Height) - 60.0f * uiScale;

        DrawUtils::Setup2DRenderState(pDevice);
        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_HOV);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_PURPLE);
        DrawTextStr(g_pSmallFont, g_toastText.c_str(), toastX, toastY, toastW, toastH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
    }

    void Render(IDirect3DDevice9* pDevice)
    {
        if (!g_isOpen || !pDevice)
            return;

        D3DVIEWPORT9 vp{};
        if (FAILED(pDevice->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240)
            return;

        const float screenW = static_cast<float>(vp.Width);
        const float screenH = static_cast<float>(vp.Height);
        const float uiScale = ModuriNav::Scale(screenW,screenH);
        EnsureFonts(pDevice, uiScale);

        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        g_freezeOwned = true;

        POINT pt{};
        GetCursorPos(&pt);
        HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (hGameWnd) ScreenToClient(hGameWnd, &pt);
        const float mx = static_cast<float>(pt.x);
        const float my = static_cast<float>(pt.y);

        const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool lmbClicked = lmbDown && !g_wasLmbDown;
        const bool lmbReleased = !lmbDown && g_wasLmbDown;
        g_wasLmbDown = lmbDown;
        if (!lmbDown) { g_draggingWin = false; g_activeSlider = -1; }

        const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        const bool escPressed = escDown && !g_wasEscDown;
        g_wasEscDown = escDown;
        if (escPressed)
        {
            Close();
            return;
        }

        static int   s_resizingEdge = 0;
        static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
        bool  railCollapsed = ModuriNav::IsRailCollapsed();
        float colFactor     = ModuriNav::GetColWidthFactor();
        const float padX     = 14.0f * uiScale;
        const float splitGap = 14.0f * uiScale;
        const float colGap   = 12.0f * uiScale;
        const float baseColW = 314.0f;
        float railW = ModuriNav::RailWidth * uiScale;
        float colW  = baseColW * colFactor * uiScale;
        float rightAreaOffX = padX + railW + splitGap * 2.0f;
        float rightAreaW    = colW * 2.0f + colGap;
        float winW          = rightAreaOffX + rightAreaW + padX;
        const float btnH    = 50.0f * uiScale;
        const float gap     = 12.0f * uiScale;
        const float titleH  = 48.0f * uiScale;

        const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Count, 7);
        const float winH  =  22.f * uiScale + titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

        if (g_winX < 0.0f || g_winY < 0.0f || g_winX > screenW - 80.0f || g_winY > screenH - 80.0f)
        {
            g_winX = (screenW - winW) * 0.5f;
            g_winY = (screenH - winH) * 0.5f;
        }

        bool resizeHover = false;
        ModuriNav::UpdateWindowResize(
            mx, my, lmbClicked, lmbDown, lmbReleased, false,
            padX, splitGap, colGap, baseColW, titleH, uiScale,
            g_winX, g_winY, winW, winH,
            railCollapsed, colFactor,
            s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
            resizeHover);
        if (s_resizingEdge != 0)
        {
            railW = ModuriNav::RailWidth * uiScale;
            colW  = baseColW * colFactor * uiScale;
            rightAreaOffX = padX + railW + splitGap * 2.0f;
            rightAreaW    = colW * 2.0f + colGap;
            winW          = rightAreaOffX + rightAreaW + padX;
        }

        const float closeAreaW = 42.0f * uiScale;
        const bool inTitleBar = (mx >= g_winX && mx <= g_winX + winW - closeAreaW &&
                                 my >= g_winY && my <= g_winY + titleH);
        if (lmbClicked && inTitleBar && s_resizingEdge == 0)
        {
            g_draggingWin = false;
            g_dragOffX = mx - g_winX;
            g_dragOffY = my - g_winY;
        }
        if (g_draggingWin && lmbDown)
        {
            g_winX = mx - g_dragOffX;
            g_winY = my - g_dragOffY;
        }
        g_winX = 0.f;
        g_winY = (std::max)(0.f,(std::min)(38.f*uiScale,screenH-winH));

        const bool uiClicked = lmbClicked && !g_draggingWin && (s_resizingEdge == 0);
        const bool uiDown    = lmbDown && !g_draggingWin && (s_resizingEdge == 0);

        DrawUtils::Setup2DRenderState(pDevice);

        // Window frame (MODURI.RO Dark OLED — matches DamageInformer / CardHUD / ModManager)
        ModuriNav::Background(pDevice,winW,uiScale);




        DrawTextStr(g_pTitleFont, "Settings - Cruise Control", g_winX + 326.0f * uiScale, g_winY, winW - closeAreaW - 20.0f * uiScale, titleH,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        const float closeAreaX = g_winX + winW - closeAreaW;
        const bool closeHov = Hit(mx, my, closeAreaX, g_winY, closeAreaW, titleH);
        DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaW * 0.5f, g_winY + titleH * 0.5f, 6.0f * uiScale, 1.8f * uiScale, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && uiClicked)
        {
            Close();
            return;
        }


        const float sepX = g_winX + padX + railW + splitGap;
        DrawUtils::DrawFilledBox(pDevice, sepX, g_winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

        const float secLabelY = g_winY + titleH + 8.0f * uiScale;
        const float rowsTopY  = secLabelY + 22.0f * uiScale;
        const float rx        = g_winX + padX;
        const float col1X     = g_winX + rightAreaOffX;
        const float col2X     = col1X + colW + colGap;

        bool railToggled = false, railBtnHovered = false;
        ModuriNav::DrawRailHeader(pDevice, g_pSmallFont, rx, secLabelY, railW, railCollapsed, mx, my, uiClicked, uiScale, railToggled, railBtnHovered);


        const char* hoveredTip = (!g_draggingWin && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredTipCy = secLabelY + 9.0f * uiScale;

        if (ModuriNav::DrawLeftRail(pDevice, g_pFont, g_pSmallFont, ModuriNav::ModuriTab::Count,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mx, my, uiDown, uiClicked, uiScale,
            [](IDirect3DDevice9* d, int iconId, float cx, float cy, DWORD col) {
                if (iconId == 0)       MenuIcons::DrawIconHUD(d, cx, cy, col);
                else if (iconId == 1)  MenuIcons::DrawIconGauge(d, cx, cy, col);
                else if (iconId == 2)  MenuIcons::DrawIconMap(d, cx, cy, col);
                else if (iconId == 3)  MenuIcons::DrawIconCrosshair(d, cx, cy, col);
                else if (iconId == 4)  MenuIcons::DrawIconRadar(d, cx, cy, col);
                else if (iconId == 5)  MenuIcons::DrawIconDialogs(d, cx, cy, col);
                else if (iconId == 6)  MenuIcons::DrawIconGrass(d, cx, cy, col);
                else if (iconId == 7)  MenuIcons::DrawIconFixes(d, cx, cy, col);
                else if (iconId == 8)  MenuIcons::DrawIconModManager(d, cx, cy, col);
                else if (iconId == 9)  MenuIcons::DrawIconNeon(d, cx, cy, col);
                else if (iconId == 10) MenuIcons::DrawIconBorderless(d, cx, cy, col);
            },
            []() { SettingsMenu::Close(); }, g_winX, g_winY, hoveredTip, hoveredTipCy))
        {
            return;
        }

        // Right 2-column settings grid
        bool dirty = false;
        auto& cfg = Cruise::g_cfg;

        const float pageWidth = colW * 2.f + colGap;
        DrawTextStr(g_pSmallFont, "/run   Auto-run on foot for up to 30s. Press W to stop.", col1X, secLabelY,
                    pageWidth, 20.f * uiScale, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        auto at = [&](int row){return rowsTopY + row * (btnH + gap);};
        auto toggle = [&](int row, const char* label, bool& value) {
            if (DrawToggleRow(pDevice,col1X,at(row),pageWidth,btnH,uiScale,label,value,mx,my,uiClicked)){
                value = !value;
                dirty = true;
            }
        };
        toggle(0,"Cruise Control",cfg.enabled);
        if (DrawCycleRow(pDevice,col1X,at(1),pageWidth,btnH,uiScale,"Driving mode",
            cfg.full ? "Hold throttle" : "Hold speed",mx,my,uiClicked)) {
            cfg.full = !cfg.full; dirty = true;
        }
        bool wasAuto = cfg.autoW;
        toggle(2,"Auto cruise on W release",cfg.autoW);
        if (!wasAuto && cfg.autoW) cfg.indicator = false;
        toggle(3,"Keep cruise on Alt+Tab",cfg.background);
        char keyName[64]{};
        GetKeyNameTextA(MapVirtualKeyA(cfg.key,MAPVK_VK_TO_VSC)<<16,keyName,63);
        if (DrawCycleRow(pDevice,col1X,at(4),pageWidth,btnH,uiScale,"Activation key",
            binding ? "Press a key" : keyName,mx,my,uiClicked)) {
            binding = !binding;
        }
        static bool held[256]{};
        for(int vk=8;vk<255;++vk) {
            if (!Cruise::Allowed(vk)) continue;
            bool down = (GetAsyncKeyState(vk)&0x8000)!=0;
            if (binding && down && !held[vk] && !uiClicked && GetForegroundWindow()==hGameWnd) {
                cfg.key=vk; binding=false; dirty=true;
            }
            held[vk]=down;
        }
        char speed[32]; std::snprintf(speed,sizeof(speed),"%d km/h",cfg.minimum);
        float norm=(cfg.minimum-5)/95.f;
        if (DrawSliderRow(pDevice,1,col1X,at(5),pageWidth,btnH,uiScale,"Min speed",norm,speed,mx,my,uiDown,uiClicked,norm)) {
            int value=5+5*int(norm*19+.5f); dirty |= value!=cfg.minimum; cfg.minimum=value;
        }
        toggle(6,"Show cruise indicator",cfg.indicator);
        if (dirty) { Cruise::Save(); ShowToast("Saved"); }

        const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
        if (DrawActionBtn(pDevice, col1X, actionY, colW, btnH, uiScale, "Reset to Defaults", COL_RED, mx, my, uiClicked))
        {
            binding=false;
            Cruise::ResetDefaults();
            Cruise::Save();
            ShowToast("Reset!", 1000);
        }
        if (DrawActionBtn(pDevice, col2X, actionY, colW, btnH, uiScale, "Close", COL_PURPLE, mx, my, uiClicked))
        {
            Close();
            return;
        }

        // Footer hint
        const float footY = g_winY + winH - 28.0f * uiScale;
        DrawTextStr(g_pSmallFont, "Auto-saved to .ini | /cruisemod  /mods", col1X, footY, winW - railW - padX * 2.0f, 20.0f * uiScale,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        DrawVectorCursor(pDevice, mx, my, uiScale);
    }
}

namespace SettingsMenu {
bool NeedsRender(){return g_isOpen || (!g_toastText.empty() && GetTickCount()<=g_toastUntil);}
}
extern "C" __declspec(dllexport) const ModuriNav::ModuriDynamicModInfo* __cdecl Moduri_GetModInfo(){
    static ModuriNav::ModuriDynamicModInfo info={1,"cruise","Cruise Control","Cruise",true,
        &SettingsMenu::Open,&SettingsMenu::Close,&SettingsMenu::IsOpen,nullptr};
    return &info;
}
