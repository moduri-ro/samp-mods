#include "SettingsMenu.h"
#include "AutoLoginEngine.h"
#include "DrawUtils.h"
#include "ModuriNav.h"
#include "SampUtils.h"
#include "Vault.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    constexpr DWORD COL_TEXT     = D3DCOLOR_ARGB(255, 249, 248, 250);
    constexpr DWORD COL_TEXT2    = D3DCOLOR_ARGB(255, 185, 187, 198);
    constexpr DWORD COL_MUTED    = D3DCOLOR_ARGB(255, 154, 157, 170);
    constexpr DWORD COL_SUBTLE   = D3DCOLOR_ARGB(255, 139, 142, 155);
    constexpr DWORD COL_ACCENT   = D3DCOLOR_ARGB(255, 255, 80, 94);   // #FF505E
    constexpr DWORD COL_ACCENT_H = D3DCOLOR_ARGB(255, 255, 110, 122);
    constexpr DWORD COL_CARD_BG  = D3DCOLOR_ARGB(255, 27, 28, 36);    // #1B1C24
    constexpr DWORD COL_CARD_HOV = D3DCOLOR_ARGB(255, 34, 35, 45);
    constexpr DWORD COL_BTN_BG   = D3DCOLOR_ARGB(255, 38, 39, 50);    // #262732
    constexpr DWORD COL_BTN_HOV  = D3DCOLOR_ARGB(255, 50, 52, 66);
    constexpr DWORD COL_INPUT_BG = D3DCOLOR_ARGB(255, 10, 11, 14);    // #0A0B0E
    constexpr DWORD COL_PILL_BG  = D3DCOLOR_ARGB(242, 16, 17, 25);
    constexpr DWORD COL_GREEN    = D3DCOLOR_ARGB(255, 74, 222, 128);  // #4ADE80
    constexpr DWORD COL_AMBER    = D3DCOLOR_ARGB(255, 245, 158, 11);
    constexpr DWORD COL_DANGER_Q = D3DCOLOR_ARGB(255, 255, 138, 147); // #FF8A93
    constexpr DWORD COL_RED      = D3DCOLOR_ARGB(255, 239, 68, 68);

    bool  g_isOpen         = false;
    bool  g_wasLmbDown     = false;
    bool  g_wasEscDown     = false;
    bool  g_freezeOwned    = false;
    int   g_activeSlider   = -1;
    float g_lastFontScale  = 0.0f;
    bool  g_fontRegistered = false;

    // Accounts tab state
    std::string g_passInput;
    bool        g_passFocused     = false;
    bool        g_showPassPlain   = false;
    bool        g_editPw          = false;
    DWORD       g_caretTick       = 0;
    float       g_accountsScrollY = 0.0f;
    std::string g_confirmDelSrv;
    std::string g_confirmDelNick;

    // Toast state
    std::string g_toastText;
    DWORD       g_toastUntil = 0;

    // D3D9 resources (all released in OnLostDevice)
    ID3DXFont*             g_pTitleFont = nullptr;
    ID3DXFont*             g_pFont      = nullptr;
    ID3DXFont*             g_pSmallFont = nullptr;
    IDirect3DDevice9*      g_fontDev    = nullptr;
    IDirect3DStateBlock9*  g_stateBlock = nullptr;
    IDirect3DDevice9*      g_sbDev      = nullptr;

    void ReleaseResources()
    {
        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pFont)      { g_pFont->Release();      g_pFont      = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }
        if (g_stateBlock) { g_stateBlock->Release(); g_stateBlock = nullptr; }
        g_fontDev = nullptr;
        g_sbDev = nullptr;
        g_lastFontScale = 0.0f;
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (g_fontDev && g_fontDev != pDevice)
            ReleaseResources();

        if (!g_fontRegistered)
            g_fontRegistered = ModuriFont::EnsureInterLoaded();

        if (g_pFont && fabsf(uiScale - g_lastFontScale) < 0.01f)
            return;

        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pFont)      { g_pFont->Release();      g_pFont      = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }

        g_fontDev = pDevice;
        g_lastFontScale = uiScale;

        const char* face = g_fontRegistered ? "Inter" : "Segoe UI";
        auto makeFont = [&](float px, UINT weight) -> ID3DXFont* {
            ID3DXFont* f = nullptr;
            D3DXCreateFontA(pDevice, -(std::max)(11, static_cast<int>(px * uiScale + 0.5f)),
                0, weight, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, &f);
            if (!f)
            {
                D3DXCreateFontA(pDevice, -(std::max)(11, static_cast<int>(px * uiScale + 0.5f)),
                    0, weight, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                    ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &f);
            }
            return f;
        };

        g_pTitleFont = makeFont(ModuriNav::HeadingFont, FW_SEMIBOLD);
        g_pFont      = makeFont(ModuriNav::MainFont, FW_NORMAL);
        g_pSmallFont = makeFont(ModuriNav::CaptionFont, FW_NORMAL);
    }

    void EnsureStateBlock(IDirect3DDevice9* pDevice)
    {
        if (g_stateBlock && g_sbDev == pDevice)
            return;
        if (g_stateBlock) { g_stateBlock->Release(); g_stateBlock = nullptr; }
        g_sbDev = pDevice;
        pDevice->CreateStateBlock(D3DSBT_ALL, &g_stateBlock);
    }

    bool Hit(float mx, float my, float x, float y, float w, float h)
    {
        return mx >= x && mx <= x + w && my >= y && my <= y + h;
    }

    void DrawTextStr(ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD fmt, DWORD col)
    {
        if (!f || !txt) return;
        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        ModuriNav::Text(f, nullptr, txt, -1, &rc, fmt, col);
    }

    void DrawTextRaw(ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD fmt, DWORD col)
    {
        if (!f || !txt) return;
        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        ModuriNav::Text(f, nullptr, txt, static_cast<int>(strlen(txt)), &rc, fmt, col);
    }

    float MeasureTextRaw(ID3DXFont* f, const char* txt)
    {
        if (!f || !txt || !txt[0]) return 0.0f;
        RECT rc = { 0, 0, 0, 0 };
        ModuriNav::Text(f, nullptr, txt, static_cast<int>(strlen(txt)), &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        return static_cast<float>(rc.right - rc.left);
    }

    std::string TrimToWidth(ID3DXFont* f, const std::string& s, float maxW)
    {
        if (!f || s.empty() || maxW <= 8.0f) return s;
        if (MeasureTextRaw(f, s.c_str()) <= maxW) return s;
        const float ellW = MeasureTextRaw(f, "...");
        std::string cur = s;
        while (!cur.empty() && MeasureTextRaw(f, cur.c_str()) + ellW > maxW)
            cur.pop_back();
        return cur + "...";
    }

    float MeasureTextLabel(ID3DXFont* f, const char* txt)
    {
        if (!f || !txt || !txt[0]) return 0.0f;
        RECT rc = { 0, 0, 0, 0 };
        ModuriNav::Text(f, nullptr, txt, -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        return static_cast<float>(rc.right - rc.left);
    }

    void DrawEyeIcon(IDirect3DDevice9* pDevice, float cx, float cy, float s, bool revealed, DWORD col)
    {
        const float th = (std::max)(1.3f, 1.7f * s);
        const float rx = 9.2f * s;
        const float ry = 5.4f * s;
        constexpr int segs = 10;
        for (int side = -1; side <= 1; side += 2)
        {
            for (int i = 0; i < segs; ++i)
            {
                const float t0 = static_cast<float>(i) / segs;
                const float t1 = static_cast<float>(i + 1) / segs;
                const float x0 = cx - rx + t0 * (2.0f * rx);
                const float x1 = cx - rx + t1 * (2.0f * rx);
                const float y0 = cy + side * sinf(t0 * 3.14159265f) * ry;
                const float y1 = cy + side * sinf(t1 * 3.14159265f) * ry;
                DrawUtils::DrawThickLine(pDevice, x0, y0, x1, y1, th, col);
            }
        }
        // Pupil circle outline
        const float pr = 2.8f * s;
        constexpr int pSegs = 12;
        for (int i = 0; i < pSegs; ++i)
        {
            const float a0 = (static_cast<float>(i) / pSegs) * 6.2831853f;
            const float a1 = (static_cast<float>(i + 1) / pSegs) * 6.2831853f;
            DrawUtils::DrawThickLine(pDevice,
                cx + cosf(a0) * pr, cy + sinf(a0) * pr,
                cx + cosf(a1) * pr, cy + sinf(a1) * pr, th, col);
        }
        if (revealed)
        {
            DrawUtils::DrawThickLine(pDevice, cx - 7.5f * s, cy + 6.5f * s, cx + 7.5f * s, cy - 6.5f * s, th, col);
        }
    }

    void DrawTrashIcon(IDirect3DDevice9* pDevice, float cx, float cy, float s, DWORD col)
    {
        const float th = (std::max)(1.3f, 1.65f * s);
        auto pt = [&](float gx, float gy) -> std::pair<float, float> {
            return { cx + (gx - 12.0f) * s, cy + (gy - 12.0f) * s };
        };
        auto ln = [&](float x1, float y1, float x2, float y2) {
            auto a = pt(x1, y1), b = pt(x2, y2);
            DrawUtils::DrawThickLine(pDevice, a.first, a.second, b.first, b.second, th, col);
        };
        // M4 7h16 M9 7V4h6v3 M6 7l1 13h10l1-13
        ln(4, 7, 20, 7);
        ln(9, 7, 9, 4);
        ln(9, 4, 15, 4);
        ln(15, 4, 15, 7);
        ln(6, 7, 7.2f, 20);
        ln(7.2f, 20, 16.8f, 20);
        ln(16.8f, 20, 18, 7);
    }

    void DrawLockIcon(IDirect3DDevice9* pDevice, float cx, float cy, float s, DWORD col)
    {
        const float th = (std::max)(1.2f, 1.5f * s);
        auto pt = [&](float gx, float gy) -> std::pair<float, float> {
            return { cx + (gx - 12.0f) * s, cy + (gy - 12.0f) * s };
        };
        auto ln = [&](float x1, float y1, float x2, float y2) {
            auto a = pt(x1, y1), b = pt(x2, y2);
            DrawUtils::DrawThickLine(pDevice, a.first, a.second, b.first, b.second, th, col);
        };
        // Body: 6..18 x 11..20
        ln(6, 11, 18, 11);
        ln(18, 11, 18, 20);
        ln(18, 20, 6, 20);
        ln(6, 20, 6, 11);
        // Shackle: M9 11V8 a3 3 0 0 1 6 0 v3
        ln(9, 11, 9, 8);
        ln(15, 8, 15, 11);
        constexpr int segs = 10;
        for (int i = 0; i < segs; ++i)
        {
            const float a0 = 3.14159265f + (static_cast<float>(i) / segs) * 3.14159265f;
            const float a1 = 3.14159265f + (static_cast<float>(i + 1) / segs) * 3.14159265f;
            ln(12.0f + cosf(a0) * 3.0f, 8.0f + sinf(a0) * 3.0f,
               12.0f + cosf(a1) * 3.0f, 8.0f + sinf(a1) * 3.0f);
        }
    }

    bool DrawBtn2(IDirect3DDevice9* pDevice, ID3DXFont* f, float x, float y, float w, float h, float uiScale,
                  const char* label, DWORD fillCol, DWORD hovFillCol, DWORD textCol,
                  float mx, float my, bool lmbClicked, bool disabled = false)
    {
        const bool hov = !disabled && Hit(mx, my, x, y, w, h);
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, 8.0f * uiScale, hov ? hovFillCol : fillCol);
        DrawTextStr(f, label, x, y, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, textCol);
        return hov && lmbClicked;
    }

    std::string ReadClipboardAscii()
    {
        std::string out;
        if (!OpenClipboard(nullptr)) return out;
        HANDLE hData = GetClipboardData(CF_TEXT);
        if (hData)
        {
            if (const char* p = static_cast<const char*>(GlobalLock(hData)))
            {
                for (; *p && out.size() < 128; ++p)
                {
                    unsigned char c = static_cast<unsigned char>(*p);
                    if (c >= 0x20 && c <= 0x7E) out.push_back(static_cast<char>(c));
                }
                GlobalUnlock(hData);
            }
        }
        CloseClipboard();
        return out;
    }

    void ClearPassInput()
    {
        if (!g_passInput.empty())
            SecureZeroMemory(g_passInput.data(), g_passInput.size());
        g_passInput.clear();
        g_passFocused = false;
        g_showPassPlain = false;
        g_editPw = false;
    }

    void SavePasswordFromEditor()
    {
        ServerSessionInfo session = AutoLoginEngine::GetSession();
        if (!session.valid())
        {
            SettingsMenu::ShowToast("Connect to a server first", 1400);
            return;
        }
        if (g_passInput.empty())
        {
            SettingsMenu::ShowToast("Enter a password first", 1400);
            return;
        }
        const bool ok = Vault::SaveAccountPlain(
            session.serverKey, session.displayName, session.ipPort,
            session.nickname, g_passInput, true);
        ClearPassInput();
        AutoLoginEngine::ClearWrongPasswordPause();
        if (ok)
            SettingsMenu::ShowToast("Saved", 1200);
        else
            SettingsMenu::ShowToast("Save failed", 1400);
    }

    void RenderToast(IDirect3DDevice9* pDevice, const D3DVIEWPORT9& vp)
    {
        if (g_toastText.empty() || GetTickCount() > g_toastUntil)
            return;

        const float uiScale = (std::clamp)(static_cast<float>(vp.Height) / 1080.0f, 0.72f, 1.35f);
        EnsureFonts(pDevice, uiScale);
        if (!g_pSmallFont) return;

        RECT rcCalc = { 0, 0, 0, 0 };
        ModuriNav::Text(g_pSmallFont, nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float toastW = (std::max)(120.0f * uiScale, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (static_cast<float>(vp.Width) - toastW) * 0.5f;
        const float toastY = static_cast<float>(vp.Height) - 60.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_PILL_BG);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_ACCENT);
        DrawTextStr(g_pSmallFont, g_toastText.c_str(), toastX, toastY, toastW, toastH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
    }

    void RenderSaveBar(IDirect3DDevice9* pDevice, const D3DVIEWPORT9& vp)
    {
        if (g_isOpen || !AutoLoginEngine::HasPendingPrompt())
            return;

        const float uiScale = (std::clamp)(static_cast<float>(vp.Height) / 1080.0f, 0.72f, 1.35f);
        EnsureFonts(pDevice, uiScale);
        if (!g_pFont || !g_pSmallFont) return;

        const PendingCaptureInfo& cap = AutoLoginEngine::GetPendingCapture();
        const bool ro = ModuriNav::Romanian();

        char title[160];
        if (cap.isUpdate)
            std::snprintf(title, sizeof(title), ro ? "Actualizezi parola pentru %s?" : "Update saved password for %s?", cap.session.nickname.c_str());
        else
            std::snprintf(title, sizeof(title), ro ? "Salvezi parola pentru %s?" : "Save password for %s?", cap.session.nickname.c_str());

        const char* btnSave  = ro ? "Ctrl+S Salveaza" : "Ctrl+S Save";
        const char* btnNever = ro ? "Ctrl+N Niciodata" : "Ctrl+N Never";

        const float titleW = MeasureTextRaw(g_pFont, title);
        const float saveW  = MeasureTextRaw(g_pSmallFont, btnSave) + 22.0f * uiScale;
        const float neverW = MeasureTextRaw(g_pSmallFont, btnNever) + 22.0f * uiScale;
        const float padX   = 16.0f * uiScale;
        const float gap    = 10.0f * uiScale;
        const float barW   = padX * 2.0f + titleW + gap * 2.0f + saveW + neverW;
        const float barH   = 44.0f * uiScale;
        const float barX   = (static_cast<float>(vp.Width) - barW) * 0.5f;
        const float barY   = static_cast<float>(vp.Height) - 108.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, barX, barY, barW, barH, 6.0f * uiScale, COL_PILL_BG);
        DrawUtils::DrawRoundedBorder(pDevice, barX, barY, barW, barH, 6.0f * uiScale, 1.2f * uiScale, COL_ACCENT);

        DrawTextRaw(g_pFont, title, barX + padX, barY, titleW + 8.0f * uiScale, barH,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        const float btnH = 28.0f * uiScale;
        const float btnY = barY + (barH - btnH) * 0.5f;
        const float saveX = barX + padX + titleW + gap;
        const float neverX = saveX + saveW + gap;

        DrawUtils::DrawRoundedRect(pDevice, saveX, btnY, saveW, btnH, 4.0f * uiScale, COL_ACCENT);
        DrawTextRaw(g_pSmallFont, btnSave, saveX, btnY, saveW, btnH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFFFFFFF);

        DrawUtils::DrawRoundedRect(pDevice, neverX, btnY, neverW, btnH, 4.0f * uiScale, 0xFF232531);
        DrawTextRaw(g_pSmallFont, btnNever, neverX, btnY, neverW, btnH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);
    }

    void RenderMenu(IDirect3DDevice9* pDevice, const D3DVIEWPORT9& vp)
    {
        const float screenW = static_cast<float>(vp.Width);
        const float screenH = static_cast<float>(vp.Height);
        const float uiScale = ModuriNav::WindowScale(screenW, screenH);
        EnsureFonts(pDevice, uiScale);
        if (!g_pFont || !g_pSmallFont || !g_pTitleFont)
            return;

        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        g_freezeOwned = true;

        POINT pt{};
        GetCursorPos(&pt);
        HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (hGameWnd) ScreenToClient(hGameWnd, &pt);
        RECT client{};
        if(hGameWnd)GetClientRect(hGameWnd,&client);
        const float mx=pt.x*(client.right>0?screenW/client.right:1.f);
        const float my=pt.y*(client.bottom>0?screenH/client.bottom:1.f);

        const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool lmbClicked = lmbDown && !g_wasLmbDown;
        g_wasLmbDown = lmbDown;
        if (!lmbDown) g_activeSlider = -1;

        const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        const bool escPressed = escDown && !g_wasEscDown;
        g_wasEscDown = escDown;
        if (escPressed)
        {
            if (g_passFocused)
            {
                g_passFocused = false;
            }
            else if (g_editPw)
            {
                ClearPassInput();
            }
            else if (!g_confirmDelSrv.empty())
            {
                g_confirmDelSrv.clear();
                g_confirmDelNick.clear();
            }
            else
            {
                SettingsMenu::Close();
                return;
            }
        }

        const float winW = 900.0f * uiScale;
        const float hdrH = 74.0f * uiScale;
        ModuriNav::TrackWindow(screenW, screenH, uiScale, mx, my, lmbDown, lmbClicked);
        const float winX = ModuriNav::WindowX(screenW, uiScale);
        const float winY = ModuriNav::WindowY(screenH, uiScale);

        // 1. Main panel (900 x 996) matching ChatWindow.h
        ModuriNav::Background(pDevice, winW, uiScale);

        // 2. Title & close X (exact ChatWindow.h metrics)
        DrawTextStr(g_pTitleFont, "AutoLogin", winX + 78.0f * uiScale, winY, 360.0f * uiScale, hdrH,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        const float closeAreaX = winX + winW - 48.0f * uiScale;
        const float closeAreaY = winY + 15.0f * uiScale;
        const float closeAreaS = 44.0f * uiScale;
        const bool closeHov = Hit(mx, my, closeAreaX, closeAreaY, closeAreaS, closeAreaS);
        DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaS * 0.5f, closeAreaY + closeAreaS * 0.5f,
            6.5f * uiScale, 1.8f * uiScale, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && lmbClicked)
        {
            SettingsMenu::Close();
            return;
        }

        // 3. Shared left sidebar & docked bottom footer tab
        if (ModuriNav::Sidebar(pDevice, g_pFont, g_pSmallFont, ModuriNav::ModuriTab::Count,
            mx, my, lmbClicked, uiScale, []() { SettingsMenu::Close(); }, false, 0.0f))
        {
            return;
        }

        const float col1X = winX + (ModuriNav::RailWidth + 28.0f) * uiScale;
        const float pageW = (900.0f - ModuriNav::RailWidth - 56.0f) * uiScale;

        // 4. Tabs: Settings | Accounts
        const float tabsY = winY + hdrH;
        ModuriNav::SettingsRows::pageCaption = g_pSmallFont;
        ModuriNav::SettingsRows::scale = uiScale;
        const bool wasAccounts = ModuriNav::SettingsRows::second;
        const bool onAccountsTab = ModuriNav::SettingsRows::tabs(
            pDevice, g_pFont, g_pSmallFont, col1X, tabsY, pageW, "Settings", "Accounts", mx, my, lmbClicked, uiScale);
        if (onAccountsTab != wasAccounts)
        {
            g_confirmDelSrv.clear();
            g_confirmDelNick.clear();
            if (!onAccountsTab) ClearPassInput();
        }

        const float contentTopY = tabsY + 76.0f * uiScale;
        const float panelBottomY = winY + 996.0f * uiScale;
        const ServerSessionInfo session = AutoLoginEngine::GetSession();

        if (ModuriNav::Find::focus) g_passFocused = false;

        if (!onAccountsTab)
        {
            // TAB 0: SETTINGS (matches essential-settings.html loginPage)
            g_passFocused = false;
            auto& cfg = Vault::Settings();
            bool dirty = false;

            SavedAccount* curAcc = session.valid()
                ? Vault::FindAccount(session.serverKey, session.ipPort, session.nickname)
                : nullptr;

            float curY = contentTopY;

            // Compact .acct status strip: "Player - server   Not saved" (click opens Accounts)
            const float acctH = 54.0f * uiScale;
            const bool overAcct = Hit(mx, my, col1X, curY, pageW, acctH);
            DrawUtils::DrawRoundedRect(pDevice, col1X, curY, pageW, acctH, 8.0f * uiScale,
                overAcct ? COL_CARD_HOV : COL_CARD_BG);
            if (overAcct && lmbClicked)
                ModuriNav::SettingsRows::second = true;

            const char* statusTxt = "Not saved";
            DWORD statusCol = COL_MUTED;
            if (AutoLoginEngine::IsWrongPasswordPaused())
            {
                statusTxt = "Paused";
                statusCol = COL_AMBER;
            }
            else if (curAcc && !curAcc->dpapiHex.empty())
            {
                statusTxt = curAcc->enabled ? "Saved (ON)" : "Saved (OFF)";
                statusCol = curAcc->enabled ? COL_GREEN : COL_AMBER;
            }

            const float padInner = 18.0f * uiScale;
            const float statusW = MeasureTextLabel(g_pSmallFont, statusTxt);
            const float statusX = col1X + pageW - padInner - statusW;
            DrawTextStr(g_pSmallFont, statusTxt, statusX - 8.0f * uiScale, curY, statusW + 8.0f * uiScale, acctH,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, statusCol);

            const float leftMaxW = (statusX - col1X - padInner - 16.0f * uiScale);
            if (session.valid())
            {
                const std::string leftStr = session.nickname + "  -  " + session.displayName;
                const std::string fitted = TrimToWidth(g_pFont, leftStr, leftMaxW);
                const size_t sepPos = fitted.find("  -  ");
                if (sepPos != std::string::npos)
                {
                    const std::string nickPart = fitted.substr(0, sepPos);
                    const std::string srvPart = fitted.substr(sepPos + 5);
                    const float nickW = MeasureTextRaw(g_pFont, nickPart.c_str());
                    DrawTextRaw(g_pFont, nickPart.c_str(), col1X + padInner, curY, nickW + 4.0f * uiScale, acctH,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
                    const float dotSize = 4.0f * uiScale;
                    const float dotX = col1X + padInner + nickW + 10.0f * uiScale;
                    DrawUtils::DrawRoundedRect(pDevice, dotX, curY + (acctH - dotSize) * 0.5f,
                        dotSize, dotSize, dotSize * 0.5f, COL_MUTED);
                    const float srvX = dotX + dotSize + 10.0f * uiScale;
                    DrawTextRaw(g_pFont, srvPart.c_str(), srvX, curY, (statusX - srvX - 12.0f * uiScale), acctH,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
                }
                else
                {
                    DrawTextRaw(g_pFont, fitted.c_str(), col1X + padInner, curY, leftMaxW, acctH,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
                }
            }
            else
            {
                DrawTextStr(g_pFont, "Not connected", col1X + padInner, curY, leftMaxW, acctH,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            }
            curY += acctH;

            // Contextual quick action bar when a newly typed login password is ready to save
            if (AutoLoginEngine::HasPendingPrompt())
            {
                curY += 12.0f * uiScale;
                const float bannerH = 52.0f * uiScale;
                const float saveBtnW = (std::max)(74.0f * uiScale, MeasureTextLabel(g_pSmallFont, "Save") + 28.0f * uiScale);
                const float disBtnW  = (std::max)(78.0f * uiScale, MeasureTextLabel(g_pSmallFont, "Never") + 28.0f * uiScale);
                DrawUtils::DrawRoundedRect(pDevice, col1X, curY, pageW, bannerH, 8.0f * uiScale, COL_CARD_BG);
                DrawUtils::DrawRoundedRect(pDevice, col1X, curY + 6.0f * uiScale, 3.0f * uiScale, bannerH - 12.0f * uiScale, 1.5f * uiScale, COL_GREEN);
                DrawTextStr(g_pSmallFont, "Captured login password ready", col1X + 16.0f * uiScale, curY,
                    pageW - saveBtnW - disBtnW - 42.0f * uiScale, bannerH,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_GREEN);

                const float bH = 34.0f * uiScale;
                const float bY = curY + (bannerH - bH) * 0.5f;
                if (DrawBtn2(pDevice, g_pSmallFont, col1X + pageW - saveBtnW - disBtnW - 22.0f * uiScale, bY, saveBtnW, bH, uiScale,
                    "Save", COL_ACCENT, COL_ACCENT_H, 0xFFFFFFFF, mx, my, lmbClicked))
                {
                    AutoLoginEngine::AcceptPendingCapture();
                }
                if (DrawBtn2(pDevice, g_pSmallFont, col1X + pageW - disBtnW - 12.0f * uiScale, bY, disBtnW, bH, uiScale,
                    "Never", COL_BTN_BG, COL_BTN_HOV, COL_TEXT, mx, my, lmbClicked))
                {
                    AutoLoginEngine::RejectPendingCapture(true);
                }
                curY += bannerH;
            }

            // Section heading: OPTIONS
            curY += 26.0f * uiScale;
            ModuriNav::SettingsRows::sectionHeading(pDevice, g_pSmallFont, "OPTIONS", col1X, curY, pageW, 24.0f * uiScale);
            curY += 28.0f * uiScale;

            const float optH = 78.0f * uiScale;
            auto drawOpt = [&](const char* name, bool& val) {
                if (ModuriNav::SettingsRows::option(pDevice, g_pFont, name, val, col1X, curY, pageW, optH, mx, my, lmbClicked))
                {
                    val = !val;
                    dirty = true;
                }
                curY += optH;
            };

            drawOpt("AutoLogin", cfg.enabled);
            drawOpt("Auto-Submit Login", cfg.autoSubmit);

            char delayBuf[32];
            std::snprintf(delayBuf, sizeof(delayBuf), "%d ms", cfg.submitDelayMs);
            float norm = static_cast<float>(cfg.submitDelayMs - 100) / 1400.0f;
            float newNorm = ModuriNav::SettingsRows::slider(
                pDevice, g_pFont, "Submit Delay", delayBuf, col1X, curY, pageW, optH,
                norm, mx, my, lmbDown, lmbClicked, g_activeSlider, 1, -1);
            if (fabsf(newNorm - norm) > 0.0001f)
            {
                int snapped = 100 + 50 * static_cast<int>(newNorm * 28.0f + 0.5f);
                snapped = std::clamp(snapped, 100, 1500);
                if (snapped != cfg.submitDelayMs)
                {
                    cfg.submitDelayMs = snapped;
                    dirty = true;
                }
            }
            curY += optH;

            drawOpt("Capture Password on Login", cfg.captureOnLogin);
            drawOpt("Chat Notifications", cfg.chatNotifications);

            // .safe banner: #1B1C24, 8px radius, 3px green left bar
            curY += 22.0f * uiScale;
            const float safeH = 54.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, col1X, curY, pageW, safeH, 8.0f * uiScale, COL_CARD_BG);
            DrawUtils::DrawRoundedRect(pDevice, col1X, curY + 6.0f * uiScale, 3.0f * uiScale, safeH - 12.0f * uiScale, 1.5f * uiScale, COL_GREEN);
            const char* safeMsg = ModuriNav::Label("Passwords are saved on this PC, encrypted with Windows DPAPI.");
            const float safeTextW = pageW - 34.0f * uiScale;
            DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, safeMsg, safeTextW).c_str(),
                col1X + 18.0f * uiScale, curY, safeTextW, safeH,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);

            if (dirty)
            {
                Vault::SaveSettings();
                SettingsMenu::ShowToast("Saved", 1000);
            }
        }
        else
        {
            // TAB 1: ACCOUNTS (matches essential-settings.html accPage)
            float curY = contentTopY;

            SavedAccount* curAcc = session.valid()
                ? Vault::FindAccount(session.serverKey, session.ipPort, session.nickname)
                : nullptr;
            const bool hasSaved = (curAcc && !curAcc->dpapiHex.empty());
            const bool showForm = session.valid() && (!hasSaved || g_editPw);

            // Section heading: THIS SERVER
            ModuriNav::SettingsRows::sectionHeading(pDevice, g_pSmallFont, "THIS SERVER", col1X, curY, pageW, 24.0f * uiScale);
            curY += 30.0f * uiScale;

            // .card: #1B1C24, 10px radius, 14px 16px padding
            const float cardPadX = 16.0f * uiScale;
            const float cardPadY = 14.0f * uiScale;
            const float chH = 48.0f * uiScale;
            const float pwrGap = 12.0f * uiScale;
            const float pwrH = 48.0f * uiScale;
            const float cardH = cardPadY * 2.0f + chH + (showForm ? (pwrGap + pwrH) : 0.0f);

            DrawUtils::DrawRoundedRect(pDevice, col1X, curY, pageW, cardH, 10.0f * uiScale, COL_CARD_BG);

            // Card header (.ch): green live dot + server name + nickname below; right: status + Change button
            const float chY = curY + cardPadY;
            float rightEdge = col1X + pageW - cardPadX;

            if (session.valid() && !showForm)
            {
                const float chgW = (std::max)(88.0f * uiScale, MeasureTextLabel(g_pFont, "Change") + 32.0f * uiScale);
                const float chgH = 44.0f * uiScale;
                const float chgX = rightEdge - chgW;
                const float chgY = chY + (chH - chgH) * 0.5f;
                if (DrawBtn2(pDevice, g_pFont, chgX, chgY, chgW, chgH, uiScale,
                    "Change", COL_BTN_BG, COL_BTN_HOV, COL_TEXT, mx, my, lmbClicked))
                {
                    g_editPw = true;
                    g_passFocused = true;
                    g_caretTick = GetTickCount();
                    lmbClicked = false;
                }
                rightEdge = chgX - 14.0f * uiScale;

                const char* okTxt = AutoLoginEngine::IsWrongPasswordPaused() ? "Paused" : "Password saved";
                const DWORD okCol = AutoLoginEngine::IsWrongPasswordPaused() ? COL_AMBER : COL_GREEN;
                const float okW = MeasureTextLabel(g_pSmallFont, okTxt);
                DrawTextStr(g_pSmallFont, okTxt, rightEdge - okW - 6.0f * uiScale, chY, okW + 6.0f * uiScale, chH,
                    DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, okCol);
                rightEdge -= (okW + 14.0f * uiScale);
            }

            const float dotSize = 9.0f * uiScale;
            const float dotX = col1X + cardPadX;
            const float dotY = chY + 9.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, dotX, dotY, dotSize, dotSize, dotSize * 0.5f,
                session.valid() ? COL_GREEN : 0xFF6E7180);

            const float srvX = dotX + dotSize + 10.0f * uiScale;
            const float srvMaxW = (std::max)(60.0f * uiScale, rightEdge - srvX);
            if (session.valid())
            {
                DrawTextRaw(g_pFont, TrimToWidth(g_pFont, session.displayName, srvMaxW).c_str(),
                    srvX, chY, srvMaxW, 26.0f * uiScale,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
                DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, session.nickname, rightEdge - dotX).c_str(),
                    dotX, chY + 26.0f * uiScale, rightEdge - dotX, 22.0f * uiScale,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            }
            else
            {
                DrawTextStr(g_pFont, "Not connected", srvX, chY, srvMaxW, 26.0f * uiScale,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
                DrawTextStr(g_pSmallFont, "Join a SA-MP server to add an account",
                    dotX, chY + 26.0f * uiScale, rightEdge - dotX, 22.0f * uiScale,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            }

            // Password input row (.pwr): [ Password          (eye) ] [ Save ] [ Cancel ]
            if (showForm)
            {
                const float pwrY = chY + chH + pwrGap;
                const float btnGap = 10.0f * uiScale;
                const float cancelW = hasSaved ? (std::max)(86.0f * uiScale, MeasureTextLabel(g_pFont, "Cancel") + 32.0f * uiScale) : 0.0f;
                const float saveW   = (std::max)(78.0f * uiScale, MeasureTextLabel(g_pFont, "Save") + 32.0f * uiScale);
                float buttonsRight = col1X + pageW - cardPadX;

                float cancelX = 0.0f;
                if (hasSaved)
                {
                    cancelX = buttonsRight - cancelW;
                    if (DrawBtn2(pDevice, g_pFont, cancelX, pwrY, cancelW, pwrH, uiScale,
                        "Cancel", COL_BTN_BG, COL_BTN_HOV, COL_TEXT, mx, my, lmbClicked))
                    {
                        ClearPassInput();
                        lmbClicked = false;
                    }
                    buttonsRight = cancelX - btnGap;
                }

                const float saveX = buttonsRight - saveW;
                const bool saveDisabled = g_passInput.empty();
                if (DrawBtn2(pDevice, g_pFont, saveX, pwrY, saveW, pwrH, uiScale,
                    "Save",
                    saveDisabled ? 0x66FF505E : COL_ACCENT,
                    COL_ACCENT_H,
                    saveDisabled ? 0x88FFFFFF : 0xFFFFFFFF,
                    mx, my, lmbClicked, saveDisabled))
                {
                    SavePasswordFromEditor();
                    lmbClicked = false;
                }

                const float pwfX = col1X + cardPadX;
                const float pwfW = saveX - btnGap - pwfX;
                const float eyeW = 42.0f * uiScale;
                const float eyeX = pwfX + pwfW - eyeW;
                const bool overEye = Hit(mx, my, eyeX, pwrY, eyeW, pwrH);
                const bool overField = Hit(mx, my, pwfX, pwrY, pwfW, pwrH);

                if (lmbClicked)
                {
                    if (overEye)
                    {
                        g_showPassPlain = !g_showPassPlain;
                    }
                    else
                    {
                        if (overField && !g_passFocused)
                            g_caretTick = GetTickCount();
                        g_passFocused = overField;
                    }
                }

                DrawUtils::DrawRoundedRect(pDevice, pwfX, pwrY, pwfW, pwrH, 8.0f * uiScale, COL_INPUT_BG);
                DrawUtils::DrawRoundedBorder(pDevice, pwfX, pwrY, pwfW, pwrH, 8.0f * uiScale, 1.0f * uiScale,
                    g_passFocused ? COL_ACCENT : 0x1FFFFFFF);

                const float txtX = pwfX + 14.0f * uiScale;
                const float txtMaxW = pwfW - eyeW - 18.0f * uiScale;
                std::string shownText;
                if (g_passInput.empty())
                {
                    const char* ph = ModuriNav::Label("Password");
                    DrawTextRaw(g_pFont, ph, txtX + (g_passFocused ? 4.0f * uiScale : 0.0f), pwrY, txtMaxW, pwrH,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                        g_passFocused ? 0x809A9DAA : COL_MUTED);
                }
                else
                {
                    shownText = g_showPassPlain ? g_passInput : std::string(g_passInput.size(), '*');
                    // Show tail if password is longer than field width
                    while (shownText.size() > 1 && MeasureTextRaw(g_pFont, shownText.c_str()) > txtMaxW)
                        shownText.erase(shownText.begin());
                    DrawTextRaw(g_pFont, shownText.c_str(), txtX, pwrY, txtMaxW, pwrH,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
                }

                if (g_passFocused && (((GetTickCount() - g_caretTick) / 530u) & 1u) == 0)
                {
                    const float caretX = g_passInput.empty()
                        ? txtX
                        : (std::min)(txtX + txtMaxW, txtX + MeasureTextRaw(g_pFont, shownText.c_str()) + 2.0f * uiScale);
                    const float caretH = 22.0f * uiScale;
                    DrawUtils::DrawFilledBox(pDevice, caretX, pwrY + (pwrH - caretH) * 0.5f, 2.0f * uiScale, caretH, COL_TEXT);
                }

                DrawEyeIcon(pDevice, eyeX + eyeW * 0.5f, pwrY + pwrH * 0.5f, uiScale,
                    g_showPassPlain, overEye ? COL_TEXT : COL_MUTED);
            }
            curY += cardH;

            // Optional pending capture bar if a newly typed login password is ready
            if (AutoLoginEngine::HasPendingPrompt())
            {
                curY += 12.0f * uiScale;
                const float bannerH = 48.0f * uiScale;
                const float saveBtnW = (std::max)(74.0f * uiScale, MeasureTextLabel(g_pSmallFont, "Save") + 28.0f * uiScale);
                const float disBtnW  = (std::max)(78.0f * uiScale, MeasureTextLabel(g_pSmallFont, "Never") + 28.0f * uiScale);
                DrawUtils::DrawRoundedRect(pDevice, col1X, curY, pageW, bannerH, 8.0f * uiScale, COL_CARD_BG);
                DrawUtils::DrawRoundedRect(pDevice, col1X, curY + 6.0f * uiScale, 3.0f * uiScale, bannerH - 12.0f * uiScale, 1.5f * uiScale, COL_GREEN);
                DrawTextStr(g_pSmallFont, "Captured login password ready", col1X + 16.0f * uiScale, curY,
                    pageW - saveBtnW - disBtnW - 42.0f * uiScale, bannerH,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_GREEN);

                const float bH = 32.0f * uiScale;
                const float bY = curY + (bannerH - bH) * 0.5f;
                if (DrawBtn2(pDevice, g_pSmallFont, col1X + pageW - saveBtnW - disBtnW - 22.0f * uiScale, bY, saveBtnW, bH, uiScale,
                    "Save", COL_ACCENT, COL_ACCENT_H, 0xFFFFFFFF, mx, my, lmbClicked))
                {
                    AutoLoginEngine::AcceptPendingCapture();
                }
                if (DrawBtn2(pDevice, g_pSmallFont, col1X + pageW - disBtnW - 12.0f * uiScale, bY, disBtnW, bH, uiScale,
                    "Never", COL_BTN_BG, COL_BTN_HOV, COL_TEXT, mx, my, lmbClicked))
                {
                    AutoLoginEngine::RejectPendingCapture(true);
                }
                curY += bannerH;
            }

            // Build flat saved accounts list (active account pinned first)
            struct ListItem
            {
                std::string serverKey;
                std::string displayName;
                std::string nickname;
                bool enabled = true;
                bool isCurrent = false;
            };
            std::vector<ListItem> items;
            for (const auto& srv : Vault::Servers())
            {
                for (const auto& acc : srv.accounts)
                {
                    if (acc.dpapiHex.empty()) continue;
                    ListItem li;
                    li.serverKey = srv.serverKey;
                    li.displayName = !srv.displayName.empty() ? srv.displayName : srv.serverKey;
                    li.nickname = acc.nickname;
                    li.enabled = acc.enabled;
                    li.isCurrent = session.valid() &&
                                   (_stricmp(acc.nickname.c_str(), session.nickname.c_str()) == 0) &&
                                   (Vault::FindServer(session.serverKey, session.ipPort) == &srv);
                    items.push_back(std::move(li));
                }
            }
            std::stable_sort(items.begin(), items.end(), [](const ListItem& a, const ListItem& b) {
                return a.isCurrent && !b.isCurrent;
            });

            // Section heading: SAVED ACCOUNTS · N
            curY += 26.0f * uiScale;
            const char* secBase = ModuriNav::Label("SAVED ACCOUNTS");
            const float secBaseW = MeasureTextRaw(g_pSmallFont, secBase);
            DrawTextRaw(g_pSmallFont, secBase, col1X, curY, secBaseW + 6.0f * uiScale, 24.0f * uiScale,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            const float hdrDot = 3.5f * uiScale;
            const float hdrDotX = col1X + secBaseW + 9.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, hdrDotX, curY + (24.0f * uiScale - hdrDot) * 0.5f,
                hdrDot, hdrDot, hdrDot * 0.5f, COL_MUTED);
            char cntTxt[16];
            std::snprintf(cntTxt, sizeof(cntTxt), "%d", static_cast<int>(items.size()));
            DrawTextRaw(g_pSmallFont, cntTxt, hdrDotX + hdrDot + 9.0f * uiScale, curY, 60.0f * uiScale, 24.0f * uiScale,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            curY += 28.0f * uiScale;

            const float lockH = 30.0f * uiScale;
            const float lockGap = 22.0f * uiScale;
            const float maxListBot = panelBottomY - lockH - lockGap - 18.0f * uiScale;
            const float accH = 76.0f * uiScale;
            float lockY = curY;

            if (items.empty())
            {
                DrawTextStr(g_pSmallFont, "No saved passwords yet.", col1X, curY + 8.0f * uiScale, pageW, 28.0f * uiScale,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_SUBTLE);
                lockY = curY + 46.0f * uiScale + lockGap;
            }
            else
            {
                const float totalH = static_cast<float>(items.size()) * accH;
                const float availH = (std::max)(accH, maxListBot - curY);
                const float listH = (std::min)(totalH, availH);
                const float listTop = curY;
                const float listBot = listTop + listH;
                const float maxScroll = (std::max)(0.0f, totalH - listH);
                g_accountsScrollY = std::clamp(g_accountsScrollY, 0.0f, maxScroll);

                DWORD prevScissor = 0;
                RECT prevScissorRc{};
                pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &prevScissor);
                pDevice->GetScissorRect(&prevScissorRc);
                RECT clipRc{ LONG(col1X - 4.0f * uiScale), LONG(listTop), LONG(col1X + pageW + 4.0f * uiScale), LONG(listBot) };
                pDevice->SetScissorRect(&clipRc);
                pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);

                const float rightPad = (maxScroll > 1.0f) ? 14.0f * uiScale : 0.0f;
                float rowY = listTop - g_accountsScrollY;

                std::string toggleSrv, toggleNick;
                bool toggleTarget = false;
                std::string deleteSrv, deleteNick;

                for (size_t idx = 0; idx < items.size(); ++idx)
                {
                    const auto& it = items[idx];
                    if (rowY + accH >= listTop && rowY <= listBot)
                    {
                        const bool inClip = (my >= listTop && my <= listBot);
                        const bool overRow = inClip && Hit(mx, my, col1X, rowY, pageW - rightPad, accH);
                        if (overRow)
                            DrawUtils::DrawFilledBox(pDevice, col1X, rowY, pageW - rightPad, accH, 0x0AFFFFFF);
                        DrawUtils::DrawFilledBox(pDevice, col1X, rowY + accH - uiScale, pageW - rightPad, uiScale, 0x12FFFFFF);

                        const bool confirming = (g_confirmDelSrv == it.serverKey && g_confirmDelNick == it.nickname);
                        float rightLimit = col1X + pageW - rightPad;

                        if (confirming)
                        {
                            const float btnH = 42.0f * uiScale;
                            const float btnY = rowY + (accH - btnH) * 0.5f;
                            const float keepW = (std::max)(74.0f * uiScale, MeasureTextLabel(g_pFont, "Keep") + 28.0f * uiScale);
                            const float delW  = (std::max)(82.0f * uiScale, MeasureTextLabel(g_pFont, "Delete") + 28.0f * uiScale);
                            const float keepX = rightLimit - keepW;
                            const float delX  = keepX - 10.0f * uiScale - delW;

                            if (DrawBtn2(pDevice, g_pFont, keepX, btnY, keepW, btnH, uiScale,
                                "Keep", COL_BTN_BG, COL_BTN_HOV, COL_TEXT, mx, my, inClip && lmbClicked))
                            {
                                g_confirmDelSrv.clear();
                                g_confirmDelNick.clear();
                            }
                            if (DrawBtn2(pDevice, g_pFont, delX, btnY, delW, btnH, uiScale,
                                "Delete", COL_ACCENT, COL_ACCENT_H, 0xFFFFFFFF, mx, my, inClip && lmbClicked))
                            {
                                deleteSrv = it.serverKey;
                                deleteNick = it.nickname;
                                g_confirmDelSrv.clear();
                                g_confirmDelNick.clear();
                            }

                            const float qW = MeasureTextLabel(g_pSmallFont, "Delete this password?");
                            const float qX = delX - 12.0f * uiScale - qW;
                            if (qX > col1X + 120.0f * uiScale)
                            {
                                DrawTextStr(g_pSmallFont, "Delete this password?", qX, rowY, qW + 4.0f * uiScale, accH,
                                    DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_DANGER_Q);
                                rightLimit = qX - 12.0f * uiScale;
                            }
                            else
                            {
                                rightLimit = delX - 12.0f * uiScale;
                            }
                        }
                        else
                        {
                            const float trashW = 38.0f * uiScale;
                            const float trashX = rightLimit - trashW;
                            const bool overTrash = inClip && Hit(mx, my, trashX, rowY + 12.0f * uiScale, trashW, accH - 24.0f * uiScale);
                            DrawTrashIcon(pDevice, trashX + trashW * 0.5f, rowY + accH * 0.5f, uiScale,
                                overTrash ? COL_ACCENT : 0xFF6E7180);
                            if (overTrash && lmbClicked)
                            {
                                g_confirmDelSrv = it.serverKey;
                                g_confirmDelNick = it.nickname;
                            }

                            const float onOffRight = trashX - 12.0f * uiScale;
                            if (ModuriNav::SettingsRows::onOff(pDevice, g_pSmallFont, onOffRight, rowY + accH * 0.5f,
                                it.enabled, mx, my, inClip && lmbClicked, uiScale))
                            {
                                toggleSrv = it.serverKey;
                                toggleNick = it.nickname;
                                toggleTarget = !it.enabled;
                            }
                            rightLimit = onOffRight - 134.0f * uiScale;
                        }

                        // Left: Server name (22px) + Nickname (17px muted) below
                        const float textW = (std::max)(40.0f * uiScale, rightLimit - col1X);
                        const float mid = rowY + accH * 0.5f;
                        DrawTextRaw(g_pFont, TrimToWidth(g_pFont, it.displayName, textW).c_str(),
                            col1X, mid - 25.0f * uiScale, textW, 27.0f * uiScale,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                            it.enabled ? COL_TEXT : COL_MUTED);
                        DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, it.nickname, textW).c_str(),
                            col1X, mid + 2.0f * uiScale, textW, 23.0f * uiScale,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                            it.enabled ? COL_MUTED : 0xFF6B6F7D);
                    }
                    rowY += accH;
                }

                pDevice->SetScissorRect(&prevScissorRc);
                pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, prevScissor);

                if (maxScroll > 1.0f)
                {
                    const float sbW = 4.0f * uiScale;
                    const float sbX = col1X + pageW - sbW;
                    const float thumbH = (std::max)(26.0f * uiScale, listH * (listH / totalH));
                    const float thumbY = listTop + (g_accountsScrollY / maxScroll) * (listH - thumbH);
                    DrawUtils::DrawFilledBox(pDevice, sbX, listTop, sbW, listH, 0x16FFFFFF);
                    DrawUtils::DrawFilledBox(pDevice, sbX, thumbY, sbW, thumbH, 0x66FFFFFF);
                }

                if (!toggleSrv.empty())
                {
                    Vault::SetAccountEnabled(toggleSrv, toggleNick, toggleTarget);
                    SettingsMenu::ShowToast("Saved", 1000);
                }
                if (!deleteSrv.empty())
                {
                    Vault::DeleteAccount(deleteSrv, deleteNick);
                    SettingsMenu::ShowToast("Account deleted", 1200);
                }

                lockY = listBot + lockGap;
            }

            // .lock: subtle inline padlock + privacy line (no card/border)
            DrawLockIcon(pDevice, col1X + 10.0f * uiScale, lockY + lockH * 0.5f, uiScale * 0.88f, COL_SUBTLE);
            const char* lockMsg = ModuriNav::Label("Saved only on this PC, encrypted for your Windows user.");
            DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, lockMsg, pageW - 28.0f * uiScale).c_str(),
                col1X + 28.0f * uiScale, lockY, pageW - 28.0f * uiScale, lockH,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_SUBTLE);
        }

        if (ModuriNav::FooterReset())
        {
            Vault::ResetSettingsDefaults();
            AutoLoginEngine::ClearWrongPasswordPause();
            SettingsMenu::ShowToast("Reset!", 1000);
        }

        DrawUtils::DrawVectorCursor(pDevice, mx, my, uiScale);
    }
}

namespace SettingsMenu
{
    void Open(float /*x*/, float /*y*/)
    {
        ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Count);
        g_isOpen = true;
        g_passFocused = false;
        g_editPw = false;
        g_confirmDelSrv.clear();
        g_confirmDelNick.clear();
        g_wasLmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        g_wasEscDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        g_freezeOwned = true;
    }

    void OpenTab(int tabIndex)
    {
        ModuriNav::SettingsRows::second = (tabIndex != 0);
        Open(-1.0f, -1.0f);
    }

    void Close()
    {
        if (!g_isOpen) return;
        g_isOpen = false;
        g_activeSlider = -1;
        ClearPassInput();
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

    void Shutdown()
    {
        Close();
        ReleaseResources();
    }

    void ShowToast(const std::string& text, DWORD durationMs)
    {
        g_toastText = text;
        g_toastUntil = GetTickCount() + durationMs;
    }

    bool HandleWndProc(HWND /*hWnd*/, UINT msg, WPARAM wParam, LPARAM /*lParam*/)
    {
        if (!g_isOpen)
            return false;

        if (msg == WM_MOUSEWHEEL)
        {
            POINT pt{};
            HWND window=ModuriNav::Find::window();
            RECT client{};
            if(GetCursorPos(&pt) && ScreenToClient(window,&pt) && GetClientRect(window,&client)){
                const float scale=ModuriNav::WindowScale(float(client.right),float(client.bottom));
                if(pt.x<ModuriNav::WindowX(float(client.right),scale)+ModuriNav::RailWidth*scale)return false;
            }
            const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            g_accountsScrollY -= static_cast<float>(delta) * 0.35f;
            if (g_accountsScrollY < 0.0f) g_accountsScrollY = 0.0f;
            return true;
        }

        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)
        {
            if (wParam == VK_F8 || wParam == VK_SNAPSHOT || (msg == WM_SYSKEYDOWN && wParam == VK_RETURN))
                return false;

            if (g_passFocused)
            {
                if (wParam == VK_BACK)
                {
                    if (!g_passInput.empty()) g_passInput.pop_back();
                    g_caretTick = GetTickCount();
                    return true;
                }
                if (wParam == VK_RETURN)
                {
                    SavePasswordFromEditor();
                    return true;
                }
                if (wParam == 'V' && (GetAsyncKeyState(VK_CONTROL) & 0x8000))
                {
                    std::string clip = ReadClipboardAscii();
                    for (char c : clip)
                    {
                        if (g_passInput.size() < 128) g_passInput.push_back(c);
                    }
                    if (!clip.empty()) SecureZeroMemory(clip.data(), clip.size());
                    g_caretTick = GetTickCount();
                    return true;
                }
                if (wParam == VK_ESCAPE)
                {
                    g_passFocused = false;
                    return true;
                }
            }
            return true;
        }

        if (msg == WM_KEYUP || msg == WM_SYSKEYUP)
        {
            if (wParam == VK_ESCAPE)
                return true;
            return false;
        }

        if (msg == WM_CHAR)
        {
            if (g_passFocused)
            {
                unsigned char ch = static_cast<unsigned char>(wParam & 0xFF);
                if (ch >= 0x20 && ch <= 0x7E && g_passInput.size() < 128)
                {
                    g_passInput.push_back(static_cast<char>(ch));
                    g_caretTick = GetTickCount();
                }
            }
            return true;
        }

        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN || msg == WM_MOUSEMOVE)
            return true;

        return false;
    }

    void OnLostDevice()
    {
        ReleaseResources();
    }

    void OnResetDevice()
    {
    }

    void RenderOverlay(IDirect3DDevice9* pDevice)
    {
        if (!pDevice) return;

        const bool hasToast = (!g_toastText.empty() && GetTickCount() <= g_toastUntil);
        const bool hasBar   = (!g_isOpen && AutoLoginEngine::HasPendingPrompt());
        if (!g_isOpen && !hasToast && !hasBar)
            return;

        D3DVIEWPORT9 vp{};
        if (FAILED(pDevice->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240)
            return;

        EnsureStateBlock(pDevice);
        if (g_stateBlock) g_stateBlock->Capture();

        DrawUtils::Setup2DRenderState(pDevice);

        if (g_isOpen)
            RenderMenu(pDevice, vp);
        else if (hasBar)
            RenderSaveBar(pDevice, vp);

        if (hasToast)
            RenderToast(pDevice, vp);

        if (g_stateBlock) g_stateBlock->Apply();
        DrawUtils::InvalidateRenderWareCache();
    }
}

extern "C" __declspec(dllexport) const ModuriNav::ModuriDynamicModInfo* __cdecl Moduri_GetModInfo()
{
    static ModuriNav::ModuriDynamicModInfo info = {
        1,
        "autologin",
        "AutoLogin",
        "AutoLogin",
        false,
        &SettingsMenu::Open,
        &SettingsMenu::Close,
        &SettingsMenu::IsOpen,
        nullptr
    };
    return &info;
}
