#include "SampFixesCommon.h"

// ----------------------------------------------------------------------------
// Live Transparent ESC Menu & Work-in-Background (Anti-AFK)
// ----------------------------------------------------------------------------
// Mirrors SA-MP Addon's non-pausing transparent ESC + background sync:
//   - Keeps CTimer::m_UserPause = 0 so CWorld / SA-MP CNetGame::Process keep
//     running while ESC is open (no AFK hourglass, live moving 3D world).
//   - Keeps WinMain calling Idle() when Alt-Tabbed / minimized without touching
//     0x748054 (preserving Borderless.asi's signature check), throttling to
//     ~35 FPS when unfocused so GPU usage stays near zero.
//   - Draws a sleek translucent backdrop over the live 3D scene instead of the
//     opaque black screen + static artwork (except on MENUPAGE_MAP = 5).
//   - Hides native GTA HUD while ESC is open, locks pad/camera input while in
//     ESC or unfocused, and cleanly mutes GTA + SA-MP BASS audio when inactive.
// ----------------------------------------------------------------------------
static void* g_origFrontEndProcess   = nullptr;
static void* g_origCTextGet          = nullptr;
static void* g_origProcessMenuOption = nullptr;

// Custom ESC Pause Menu ("Settings moduri.ro", removes useless Brief/Stats/Start New Game)
#pragma pack(push, 1)
struct GtaMenuEntry
{
    uint8_t  action;
    char     gxtKey[8];
    uint8_t  saveSlot;
    int8_t   targetMenu;
    uint8_t  pad;
    uint16_t x;
    uint16_t y;
    uint8_t  align;
    uint8_t  padEnd;
};
static_assert(sizeof(GtaMenuEntry) == 18, "GtaMenuEntry size mismatch");

struct GtaMenuScreen
{
    char         screenName[8];
    int8_t       previousPage;
    int8_t       parentEntry;
    GtaMenuEntry entries[12];
};
static_assert(sizeof(GtaMenuScreen) == 0xE2, "GtaMenuScreen size mismatch");
#pragma pack(pop)

static constexpr uint8_t kMenuActionModuriSettings = 99;
static bool  g_bCustomEscApplied      = false;
static bool  g_bPendingOpenModuriMenu = false;
static DWORD g_pendingOpenModuriTick  = 0;

struct ModuriOpenEntry
{
    const char* dllName;
    const char* procName;
};

static const ModuriOpenEntry kModuriOpenOrder[] = {
    { "ModManager.asi",        "Moduri_OpenModManagerSettings" },
    { "CardHUD.asi",           "Moduri_OpenHudSettings" },
    { "DefinitiveMinimap.asi", "Moduri_OpenMinimapSettings" },
    { "Speedometer.asi",       "Moduri_OpenSpeedoSettings" },
    { "MapaPeM.asi",           "Moduri_OpenMapSettings" },
    { "Dialogs.asi",           "Moduri_OpenDialogsSettings" },
    { "EnhancedGrass.asi",     "Moduri_OpenGrassSettings" },
    { "PoliceLights.asi",      "Moduri_OpenPoliceLightsSettings" },
    { "Neon.asi",              "Moduri_OpenNeonSettings" },
    { "Borderless.asi",        "Moduri_OpenBorderlessSettings" },
};

static bool HasAnyModuriSettingsHub()
{
    for (const auto& entry : kModuriOpenOrder)
    {
        HMODULE h = GetModuleHandleA(entry.dllName);
        if (h && GetProcAddress(h, entry.procName))
            return true;
    }
    return false;
}

static bool OpenModuriSettingsHub()
{
    using OpenFn = void(__cdecl*)(float, float);
    for (const auto& entry : kModuriOpenOrder)
    {
        HMODULE h = GetModuleHandleA(entry.dllName);
        if (!h) continue;
        OpenFn fn = nullptr;
        if (_stricmp(entry.dllName, "ModManager.asi") == 0)
            fn = reinterpret_cast<OpenFn>(GetProcAddress(h, "Moduri_ResumeSettings"));
        if (!fn)
            fn = reinterpret_cast<OpenFn>(GetProcAddress(h, entry.procName));
        if (fn)
        {
            fn(-1.0f, -1.0f);
            return true;
        }
    }
    return false;
}

static GtaMenuScreen* GetActiveMenuScreens()
{
    // Read live aScreens base pointer from CMenuManager::DrawStandardMenu
    // (0x00579566: 8A 91 <disp32> = mov dl, [ecx + aScreens]).
    // ModLoader relocates aScreens to a heap copy and patches this disp32!
    const uint8_t* insn = reinterpret_cast<const uint8_t*>(0x00579566);
    if (insn[0] == 0x8A && insn[1] == 0x91)
    {
        uintptr_t ptr = *reinterpret_cast<const uintptr_t*>(0x00579568);
        if (IsLikelyUserPtr(reinterpret_cast<const void*>(ptr)))
            return reinterpret_cast<GtaMenuScreen*>(ptr);
    }
    return reinterpret_cast<GtaMenuScreen*>(0x008CE008);
}

static const char* __fastcall Hook_CText_Get(void* thisPtr, void* /*edx*/, const char* key);
static void __fastcall Hook_ProcessMenuOptions(void* thisPtr, void* /*edx*/, char input, char* exit, char enter);

static void ApplyCustomEscPauseMenuOnce()
{
    if (!g_bCustomEscMenu || g_bCustomEscApplied)
        return;

    // Keep GTA SA's stock Pause Menu (Start New Game / Load Game / Stats) intact in Singleplayer
    if (!GetModuleHandleA("samp.dll"))
    {
        g_bCustomEscApplied = true;
        return;
    }

    // Wait until game is loaded (guarantees samp.dll & ModLoader startup patches are finished)
    if (*reinterpret_cast<uint8_t*>(0x00BA6831) != 0)
        return;

    GtaMenuScreen* screens = GetActiveMenuScreens();
    GtaMenuScreen& pause   = screens[41]; // MENUPAGE_PAUSE_MENU

    DWORD oldProt = 0;
    if (!VirtualProtect(screens, sizeof(GtaMenuScreen) * 42, PAGE_READWRITE, &oldProt))
        return;

    memset(pause.entries, 0, sizeof(pause.entries));

    auto setEntry = [&](int idx, uint8_t action, const char* gxt, int8_t target, uint16_t x, uint16_t y)
    {
        GtaMenuEntry& e = pause.entries[idx];
        e.action     = action;
        strncpy(e.gxtKey, gxt, 7);
        e.gxtKey[7]  = '\0';
        e.saveSlot   = 11; // MENUENTRY_BUTTON
        e.targetMenu = target;
        e.pad        = 0;
        e.x          = x;
        e.y          = y;
        e.align      = 3; // center
        e.padEnd     = 0;
    };

    const bool hasHub = HasAnyModuriSettingsHub();
    int idx = 0;
    setEntry(idx++, 54, "FEP_RES",  0, 320, 155); // Resume
    setEntry(idx++,  5, "FEH_MAP",  5,   0,   0); // Map
    setEntry(idx++,  5, "FEP_OPT", 33,   0,   0); // Options
    if (hasHub)
        setEntry(idx++, kMenuActionModuriSettings, "MOD_SET", 0, 0, 0); // Settings moduri.ro
    const int quitIdx = idx;
    setEntry(idx++,  5, "FEP_QUI", 35,   0,   0); // Quit Game

    // Update parentEntry indices on sub-pages so pressing Back highlights the right row
    screens[5].parentEntry  = 1;                      // MENUPAGE_MAP -> Map
    screens[33].parentEntry = 2;                      // MENUPAGE_OPTIONS -> Options
    screens[35].parentEntry = static_cast<int8_t>(quitIdx); // MENUPAGE_EXIT -> Quit Game

    VirtualProtect(screens, sizeof(GtaMenuScreen) * 42, oldProt, &oldProt);

    // Hook DrawStandardMenu's CText::Get call site (0x00579D73) AND ProcessMenuOptions (0x0057B66F)
    // AFTER ModLoader has finished loading so we chain cleanly on top of std.text.dll / modloader!
    if (!g_origCTextGet)
    {
        if (PatchRel32Call(reinterpret_cast<void*>(0x00579D73), &Hook_CText_Get, &g_origCTextGet))
            Log("[SampFixes] CustomEscMenu: hooked DrawStandardMenu CText::Get at 0x00579D73 (orig=%p).\n", g_origCTextGet);
    }
    if (!g_origProcessMenuOption)
    {
        if (PatchRel32Call(reinterpret_cast<void*>(0x0057B66F), &Hook_ProcessMenuOptions, &g_origProcessMenuOption))
            Log("[SampFixes] CustomEscMenu: hooked ProcessMenuOptions at 0x0057B66F (orig=%p).\n", g_origProcessMenuOption);
    }

    // Force GetNumberOfMenuOptions() cache refresh
    *reinterpret_cast<int32_t*>(0x008CDFF0) = -1;
    g_bCustomEscApplied = true;
    Log("[SampFixes] CustomEscMenu applied @ %p (%d entries, moduriHub=%d).\n",
        screens, idx, hasHub ? 1 : 0);
}

static void* g_origDrawFrontEnd = nullptr;
static DWORD g_aaToastUntilTick = 0;
static bool  g_aaWasOnAA        = false;

static void RenderAaLockedToast(IDirect3DDevice9* pDev)
{
    if (!pDev) return;

    struct ToastColorVtx { float x, y, z, rhw; D3DCOLOR color; };
    struct ToastTexVtx   { float x, y, z, rhw; D3DCOLOR color; float u, v; };

    static IDirect3DDevice9*  s_cachedDev  = nullptr;
    static IDirect3DTexture9* s_pToastTex  = nullptr;
    static int                s_texW       = 0;
    static int                s_texH       = 0;
    static int                s_builtScale = 0;

    D3DVIEWPORT9 vp = {};
    if (FAILED(pDev->GetViewport(&vp)) || vp.Width == 0 || vp.Height == 0)
        return;

    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float uiScale = std::clamp(screenH / 1080.0f, 0.70f, 2.50f);
    const int   fontPx  = (std::max)(12, static_cast<int>(16.0f * uiScale + 0.5f));

    if (s_cachedDev != pDev)
    {
        if (s_pToastTex) { s_pToastTex->Release(); s_pToastTex = nullptr; }
        s_cachedDev = pDev;
        s_builtScale = 0;
    }

    if (!s_pToastTex || s_builtScale != fontPx)
    {
        if (s_pToastTex) { s_pToastTex->Release(); s_pToastTex = nullptr; }
        s_texW = 0; s_texH = 0;

        static const char* kMsg = "Anti-Aliasing stays OFF with Proper Shaders (SMAA is used instead)";
        HDC hdc = CreateCompatibleDC(nullptr);
        if (!hdc) return;
        HFONT hFont = CreateFontA(
            -fontPx, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
        if (!hFont) { DeleteDC(hdc); return; }

        HGDIOBJ oldFont = SelectObject(hdc, hFont);
        RECT rcMeas = { 0, 0, 0, 0 };
        DrawTextA(hdc, kMsg, -1, &rcMeas, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        const int pad = 4;
        const int tw = (std::max)(1L, rcMeas.right - rcMeas.left) + pad * 2;
        const int th = (std::max)(1L, rcMeas.bottom - rcMeas.top) + pad * 2;

        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = tw;
        bmi.bmiHeader.biHeight = -th;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* pBits = nullptr;
        HBITMAP hBmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
        if (hBmp && pBits)
        {
            HGDIOBJ oldBmp = SelectObject(hdc, hBmp);
            memset(pBits, 0, static_cast<size_t>(tw) * static_cast<size_t>(th) * 4);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(255, 255, 255));
            RECT rcDraw = { pad, pad, tw, th };
            DrawTextA(hdc, kMsg, -1, &rcDraw, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
            GdiFlush();

            IDirect3DTexture9* pNewTex = nullptr;
            if (SUCCEEDED(pDev->CreateTexture(static_cast<UINT>(tw), static_cast<UINT>(th), 1, 0,
                                              D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pNewTex, nullptr)) && pNewTex)
            {
                D3DLOCKED_RECT lr = {};
                if (SUCCEEDED(pNewTex->LockRect(0, &lr, nullptr, 0)))
                {
                    const BYTE* src = static_cast<const BYTE*>(pBits);
                    BYTE* dstBase = static_cast<BYTE*>(lr.pBits);
                    for (int y = 0; y < th; ++y)
                    {
                        DWORD* dstRow = reinterpret_cast<DWORD*>(dstBase + y * lr.Pitch);
                        for (int x = 0; x < tw; ++x)
                        {
                            const DWORD a = src[(y * tw + x) * 4 + 1];
                            dstRow[x] = (a << 24) | 0x00E8E8F0u;
                        }
                    }
                    pNewTex->UnlockRect(0);
                    s_pToastTex  = pNewTex;
                    s_texW       = tw;
                    s_texH       = th;
                    s_builtScale = fontPx;
                }
                else
                {
                    pNewTex->Release();
                }
            }
            SelectObject(hdc, oldBmp);
        }
        if (hBmp) DeleteObject(hBmp);
        SelectObject(hdc, oldFont);
        DeleteObject(hFont);
        DeleteDC(hdc);
    }

    if (!s_pToastTex || s_texW <= 0 || s_texH <= 0)
        return;

    IDirect3DStateBlock9* pSB = nullptr;
    if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &pSB)) || !pSB)
        return;
    pSB->Capture();

    pDev->SetVertexShader(nullptr);
    pDev->SetPixelShader(nullptr);
    pDev->SetTexture(0, nullptr);
    pDev->SetTexture(1, nullptr);
    pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ZENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0Fu);

    const float padX   = 18.0f * uiScale;
    const float toastW = (std::max)(120.0f * uiScale, static_cast<float>(s_texW) + padX * 2.0f);
    const float toastH = (std::max)(34.0f * uiScale, static_cast<float>(s_texH) + 10.0f * uiScale);
    const float toastX = (screenW - toastW) * 0.5f;
    const float toastY = screenH - 60.0f * uiScale;

    const D3DCOLOR colBg     = D3DCOLOR_ARGB(242, 21, 21, 31);   // COL_BTN_HOV (#15151F)
    const D3DCOLOR colBorder = D3DCOLOR_ARGB(255, 139, 92, 246); // COL_PURPLE (#8B5CF6)

    // 1px purple border box + inner dark fill
    const ToastColorVtx borderQuad[4] = {
        { toastX - 0.5f,          toastY - 0.5f,          0.0f, 1.0f, colBorder },
        { toastX + toastW - 0.5f, toastY - 0.5f,          0.0f, 1.0f, colBorder },
        { toastX - 0.5f,          toastY + toastH - 0.5f, 0.0f, 1.0f, colBorder },
        { toastX + toastW - 0.5f, toastY + toastH - 0.5f, 0.0f, 1.0f, colBorder }
    };
    const ToastColorVtx fillQuad[4] = {
        { toastX + 1.0f - 0.5f,          toastY + 1.0f - 0.5f,          0.0f, 1.0f, colBg },
        { toastX + toastW - 1.0f - 0.5f, toastY + 1.0f - 0.5f,          0.0f, 1.0f, colBg },
        { toastX + 1.0f - 0.5f,          toastY + toastH - 1.0f - 0.5f, 0.0f, 1.0f, colBg },
        { toastX + toastW - 1.0f - 0.5f, toastY + toastH - 1.0f - 0.5f, 0.0f, 1.0f, colBg }
    };

    pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, borderQuad, sizeof(ToastColorVtx));
    pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, fillQuad, sizeof(ToastColorVtx));

    const float tx = toastX + (toastW - static_cast<float>(s_texW)) * 0.5f - 0.5f;
    const float ty = toastY + (toastH - static_cast<float>(s_texH)) * 0.5f - 0.5f;
    const ToastTexVtx texQuad[4] = {
        { tx,                           ty,                           0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f },
        { tx + static_cast<float>(s_texW), ty,                           0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 0.0f },
        { tx,                           ty + static_cast<float>(s_texH), 0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 1.0f },
        { tx + static_cast<float>(s_texW), ty + static_cast<float>(s_texH), 0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 1.0f }
    };
    pDev->SetTexture(0, s_pToastTex);
    pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    pDev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    pDev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    pDev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    pDev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, texQuad, sizeof(ToastTexVtx));

    pSB->Apply();
    pSB->Release();
    InvalidateRwD3D9ShaderCache();
}

static void __fastcall Hook_DrawFrontEnd(void* thisPtr, void* /*edx*/)
{
    InterlockedIncrement(&g_mainLoopHeartbeat);
    if (g_mainThreadId == 0)
        g_mainThreadId = GetCurrentThreadId();
    if (g_origDrawFrontEnd)
        reinterpret_cast<void(__thiscall*)(void*)>(g_origDrawFrontEnd)(thisPtr);

    __try
    {
        if (!thisPtr || !IsProperShadersDepthBufferActive())
            return;

        const uint8_t* menu = reinterpret_cast<const uint8_t*>(thisPtr);
        const int8_t  page     = *reinterpret_cast<const int8_t*>(menu + 0x15D);
        const int32_t entryIdx = *reinterpret_cast<const int32_t*>(menu + 0x54);

        bool onAA = false;
        if (page >= 0 && page < 42 && entryIdx >= 0 && entryIdx < 12)
        {
            const GtaMenuScreen* screens = GetActiveMenuScreens();
            // Action 44 (FED_AAS on Page 27 FEH_DIS) = Display Setup -> Anti-Aliasing
            onAA = (screens[page].entries[entryIdx].action == 44);
        }

        const DWORD now = GetTickCount();
        static bool s_prevActionDown = false;
        const bool actionDown = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RETURN) |
                                  GetAsyncKeyState(VK_LEFT) | GetAsyncKeyState(VK_RIGHT)) & 0x8000) != 0;
        const bool actionPressed = actionDown && !s_prevActionDown;
        s_prevActionDown = actionDown;

        if (onAA && (!g_aaWasOnAA || actionPressed))
            g_aaToastUntilTick = now + 3500u;
        g_aaWasOnAA = onAA;

        if (g_aaToastUntilTick != 0)
        {
            if (static_cast<int32_t>(g_aaToastUntilTick - now) > 0)
            {
                IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
                if (pDev && IsLikelyUserPtr(pDev))
                    RenderAaLockedToast(pDev);
            }
            else
            {
                g_aaToastUntilTick = 0;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static const char* __fastcall Hook_CText_Get(void* thisPtr, void* /*edx*/, const char* key)
{
    if (key && key[0] == 'M' && strcmp(key, "MOD_SET") == 0)
        return "Mod Settings";

    using TextGetFn = const char* (__thiscall*)(void*, const char*);
    return reinterpret_cast<TextGetFn>(g_origCTextGet)(thisPtr, key);
}

static void __fastcall Hook_ProcessMenuOptions(void* thisPtr, void* /*edx*/, char input, char* exit, char enter)
{
    if (g_bCustomEscMenu && enter != 0 && thisPtr)
    {
        const int8_t  page     = *reinterpret_cast<int8_t*>(reinterpret_cast<uint8_t*>(thisPtr) + 0x15D);
        const int32_t entryIdx = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(thisPtr) + 0x54);
        if (page == 41 && entryIdx >= 0 && entryIdx < 12)
        {
            const GtaMenuScreen* screens = GetActiveMenuScreens();
            if (screens[41].entries[entryIdx].action == kMenuActionModuriSettings)
            {
                // Request clean ESC shutdown, then open MODURI.RO settings hub on next tick
                *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(thisPtr) + 0x32) = 1;
                g_bPendingOpenModuriMenu = true;
                g_pendingOpenModuriTick  = GetTickCount();
                return;
            }
        }
    }

    if (g_origProcessMenuOption)
    {
        using ProcOptFn = void(__thiscall*)(void*, char, char*, char);
        reinterpret_cast<ProcOptFn>(g_origProcessMenuOption)(thisPtr, input, exit, enter);
    }
}

// Camera Zoom Persistence (TheCamera.m_nPedZoom 0x00B6F0F0, m_nCarZoom 0x00B6F0DC)
static bool     g_bCameraZoomApplied    = false;
static DWORD    g_cameraPedReadyTick    = 0;
static DWORD    g_lastCameraPollTick    = 0;
static uint32_t g_lastObservedPedZoom   = 0xFFFFFFFFu;
static uint32_t g_lastObservedCarZoom   = 0xFFFFFFFFu;

static void UpdateRememberCameraZoom()
{
    if (!g_bRememberCameraZoom)
        return;

    using FindPlayerPedFn = void* (__cdecl*)(int);
    const bool gameLoaded = (*reinterpret_cast<uint8_t*>(0x00BA6831) == 0);
    void* ped = gameLoaded ? reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0) : nullptr;
    if (!ped)
    {
        // Disconnected or loading: arm re-apply on next spawn
        if (g_bCameraZoomApplied)
        {
            if (g_lastObservedPedZoom <= 3u) g_nSavedPedZoom = static_cast<int>(g_lastObservedPedZoom);
            if (g_lastObservedCarZoom <= 5u) g_nSavedCarZoom = static_cast<int>(g_lastObservedCarZoom);
        }
        g_bCameraZoomApplied = false;
        g_cameraPedReadyTick = 0;
        return;
    }

    const DWORD now = GetTickCount();
    uint32_t* pCarZoom = reinterpret_cast<uint32_t*>(0x00B6F0DC);
    uint32_t* pPedZoom = reinterpret_cast<uint32_t*>(0x00B6F0F0);

    if (!g_bCameraZoomApplied)
    {
        if (g_cameraPedReadyTick == 0)
        {
            g_cameraPedReadyTick = now;
            return;
        }
        // Wait briefly for SA-MP spawn/camera init so our restored zoom sticks
        if (now - g_cameraPedReadyTick < 800)
            return;

        if (g_nSavedPedZoom >= 0 && g_nSavedPedZoom <= 3)
            *pPedZoom = static_cast<uint32_t>(g_nSavedPedZoom);
        if (g_nSavedCarZoom >= 0 && g_nSavedCarZoom <= 5)
            *pCarZoom = static_cast<uint32_t>(g_nSavedCarZoom);

        g_lastObservedPedZoom = *pPedZoom;
        g_lastObservedCarZoom = *pCarZoom;
        g_bCameraZoomApplied  = true;
        g_lastCameraPollTick  = now;
        Log("[SampFixes] CameraZoom restored: Ped=%u Car=%u\n", g_lastObservedPedZoom, g_lastObservedCarZoom);
        return;
    }

    if (now - g_lastCameraPollTick < 400)
        return;
    g_lastCameraPollTick = now;

    const uint32_t curPed = *pPedZoom;
    const uint32_t curCar = *pCarZoom;
    char valBuf[16];

    if (curPed <= 3u && curPed != g_lastObservedPedZoom)
    {
        g_lastObservedPedZoom = curPed;
        g_nSavedPedZoom       = static_cast<int>(curPed);
        snprintf(valBuf, sizeof(valBuf), "%u", curPed);
        WritePrivateProfileStringA("CameraFix", "PedCameraZoom", valBuf, g_iniPath);
        Log("[SampFixes] CameraZoom saved: Ped=%u\n", curPed);
    }
    if (curCar <= 5u && curCar != g_lastObservedCarZoom)
    {
        g_lastObservedCarZoom = curCar;
        g_nSavedCarZoom       = static_cast<int>(curCar);
        snprintf(valBuf, sizeof(valBuf), "%u", curCar);
        WritePrivateProfileStringA("CameraFix", "CarCameraZoom", valBuf, g_iniPath);
        Log("[SampFixes] CameraZoom saved: Car=%u\n", curCar);
    }
}

// ----------------------------------------------------------------------------
// Built-in /recon [seconds] & Smart Disconnect Helper (SA-MP 0.3.7-R1)
// Inspired by Shad0w's samp-recon; adds:
//   - /recon [0..120] instant reconnect without closing the game (default 3s)
//   - 1-time safe auto-retry (6s) on "CONNECTION REJECTED: Unacceptable NickName"
//     (handles ghost session after fast reconnect/crash; never loops)
//   - Throttled chat tip on "The server didn't respond" / "Server closed" / "Lost connection"
// ----------------------------------------------------------------------------
static uint8_t*       g_pSampBaseRecon       = nullptr;
static void*          g_origChatAddEntry     = nullptr;
static volatile LONG  g_reconRejoinAt        = 0;
static int            g_reconAutoRetryCount  = 0;
static DWORD          g_reconLastHintTick    = 0;
static bool           g_bInChatAddEntryHook  = false;
static bool           g_bReconInstalled      = false;

static void ReconPrintChat(const char* text)
{
    if (!g_pSampBaseRecon || !text)
        return;
    __try {
        void* chat = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0E4);
        if (!chat) return;
        typedef void(__thiscall* AddEntryFn)(void*, int, const char*, const char*, DWORD, DWORD);
        AddEntryFn fn = reinterpret_cast<AddEntryFn>(
            g_origChatAddEntry ? g_origChatAddEntry : (g_pSampBaseRecon + 0x64010));
        fn(chat, 8, text, nullptr, 0xFFE8E8F0, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void TriggerReconWithDelay(DWORD delayMs, const char* customMsg)
{
    if (!g_pSampBaseRecon)
        return;
    __try {
        void* ng = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0F8); // CNetGame*
        if (!ng || !IsLikelyUserPtr(ng))
            return;

        typedef void(__thiscall* RestartGameFn)(void*);
        typedef void(__thiscall* RakDisconnectFn)(void*, unsigned int, unsigned char);

        reinterpret_cast<RestartGameFn>(g_pSampBaseRecon + 0xA060)(ng); // CNetGame::ShutdownForRestart
        void** rak = *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ng) + 0x3C9);
        if (rak && IsLikelyUserPtr(rak))
        {
            void** vtbl = *reinterpret_cast<void***>(rak);
            if (vtbl && IsLikelyUserPtr(vtbl))
                reinterpret_cast<RakDisconnectFn>(vtbl[2])(rak, 500, 0);
        }

        if (customMsg && customMsg[0])
        {
            ReconPrintChat(customMsg);
        }
        else
        {
            char msg[96];
            unsigned sec = static_cast<unsigned>(delayMs / 1000u);
            snprintf(msg, sizeof(msg), "{A78BFA}[moduri.ro]{E8E8F0} Reconnecting in %u second%s...",
                sec, (sec == 1u) ? "" : "s");
            ReconPrintChat(msg);
        }

        DWORD at = GetTickCount() + delayMs;
        if (at == 0) at = 1;
        InterlockedExchange(&g_reconRejoinAt, static_cast<LONG>(at));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void __cdecl Cmd_DrawDistance(const char* params)
{
    if (params)
    {
        while (*params == ' ') ++params;
        if (*params >= '0' && *params <= '9')
        {
            int val = 0;
            while (*params >= '0' && *params <= '9' && val <= 1000)
                val = val * 10 + (*params++ - '0');
            // Shortcut: 1..4 maps to 10/35/65/100%, 0 or 5..100 sets exact percentage
            int pct = val;
            if (val == 1) pct = 10;
            else if (val == 2) pct = 35;
            else if (val == 3) pct = 65;
            else if (val == 4) pct = 100;
            pct = std::clamp(pct, 0, 100);
            ApplyDrawDistancePercent(pct, true);
            char msg[160];
            snprintf(msg, sizeof(msg),
                "[moduri.ro] Draw Distance set to %d%% (%s). Saved to SampFixes.ini.",
                pct, GetDrawDistanceLabel(pct));
            AddSampChatMessage(msg, 0xFFFF505E);
            return;
        }
    }
    char msg[192];
    snprintf(msg, sizeof(msg),
        "[moduri.ro] Draw Distance: %d%% (%s). Use /mods -> Draw distance or /dd 0..100 (1=10%%, 2=35%%, 3=65%%, 4=100%%)",
        g_nDrawDistance, GetDrawDistanceLabel(g_nDrawDistance));
    AddSampChatMessage(msg, 0xFFFF505E);
}

static void __cdecl Cmd_Recon(const char* params)
{
    DWORD delayMs = 3000;
    if (params)
    {
        DWORD n = 0;
        int digits = 0;
        while (*params == ' ') ++params;
        while (*params >= '0' && *params <= '9' && digits < 4)
        {
            n = n * 10u + static_cast<DWORD>(*params++ - '0');
            ++digits;
        }
        if (digits > 0)
        {
            if (n > 120u) n = 120u;
            delayMs = n * 1000u;
        }
    }
    g_reconAutoRetryCount = 0;
    TriggerReconWithDelay(delayMs, nullptr);
}

static void __fastcall Hook_CChat_AddEntry(
    void* self, void* /*edx*/, int type, const char* text, const char* prefix, DWORD color, DWORD prefixColor)
{
    typedef void(__thiscall* AddEntryFn)(void*, int, const char*, const char*, DWORD, DWORD);
    if (g_origChatAddEntry)
        reinterpret_cast<AddEntryFn>(g_origChatAddEntry)(self, type, text, prefix, color, prefixColor);

    if (!g_bEnableRecon || g_bInChatAddEntryHook || !text || !text[0])
        return;

    g_bInChatAddEntryHook = true;
    __try {
        if (strstr(text, "Connected to ") != nullptr)
        {
            // Successfully joined server — re-arm single auto-retry for future ghost sessions
            g_reconAutoRetryCount = 0;
        }
        else if (strstr(text, "CONNECTION REJECTED: Unacceptable NickName") != nullptr)
        {
            if (g_reconAutoRetryCount < 1 && g_reconRejoinAt == 0)
            {
                ++g_reconAutoRetryCount;
                DWORD at = GetTickCount() + 6000u;
                if (at == 0) at = 1;
                InterlockedExchange(&g_reconRejoinAt, static_cast<LONG>(at));
                ReconPrintChat("{A78BFA}[moduri.ro]{E8E8F0} Ghost session detected - auto-reconnecting in 6s... (use {A78BFA}/recon{E8E8F0} anytime)");
            }
        }
        else if (strstr(text, "The server didn't respond.") != nullptr ||
                 strstr(text, "Server closed the connection.") != nullptr ||
                 strstr(text, "Lost connection to the server.") != nullptr)
        {
            const DWORD now = GetTickCount();
            if (g_reconLastHintTick == 0 || (now - g_reconLastHintTick) >= 30000u)
            {
                g_reconLastHintTick = now;
                ReconPrintChat("{A78BFA}[moduri.ro]{E8E8F0} Tip: use {A78BFA}/recon{E8E8F0} to reconnect faster without restarting the game.");
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_bInChatAddEntryHook = false;
}

static void UpdateReconTimer()
{
    if (!g_bReconInstalled || !g_pSampBaseRecon)
        return;

    LONG at = g_reconRejoinAt;
    if (at != 0 && static_cast<LONG>(GetTickCount() - static_cast<DWORD>(at)) >= 0)
    {
        InterlockedExchange(&g_reconRejoinAt, 0);
        __try {
            void* ng = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0F8);
            if (ng && IsLikelyUserPtr(ng))
                *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ng) + 0x3BD) = 9; // GAMESTATE_WAIT_CONNECT
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

void InstallReconFeature(HMODULE hSamp)
{
    if (!hSamp || g_bReconInstalled)
        return;

    const uint8_t* base = reinterpret_cast<const uint8_t*>(hSamp);
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    if (nt->OptionalHeader.AddressOfEntryPoint != 0x31DF13u)
        return; // 0.3.7-R1 only

    g_pSampBaseRecon = reinterpret_cast<uint8_t*>(hSamp);

    // Wait briefly until SA-MP initializes CNetGame & CInput
    void* input = nullptr;
    for (int i = 0; i < 120 && !g_bShuttingDown; ++i)
    {
        void* ng = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0F8);
        input    = *reinterpret_cast<void**>(g_pSampBaseRecon + 0x21A0E8);
        if (ng && input)
            break;
        Sleep(100);
    }
    if (!input || g_bShuttingDown)
        return;

    typedef void(__cdecl* CmdProc)(const char*);
    typedef void(__thiscall* AddCommandFn)(void*, const char*, CmdProc);
    reinterpret_cast<AddCommandFn>(g_pSampBaseRecon + 0x65AD0)(input, "dd", &Cmd_DrawDistance);
    if (g_bEnableRecon)
    {
        reinterpret_cast<AddCommandFn>(g_pSampBaseRecon + 0x65AD0)(input, "recon", &Cmd_Recon);
        InstallJumpHook(g_pSampBaseRecon + 0x64010, &Hook_CChat_AddEntry, &g_origChatAddEntry, 5);
    }
    g_bReconInstalled = true;
    Log("[SampFixes] Registered /dd%s (SA-MP 0.3.7-R1).\n", g_bEnableRecon ? " and /recon" : "");
}

static void EnsureRadarEnabledOnceAfterSpawn()
{
    static bool  s_done = false;
    static DWORD s_spawnSeenTick = 0;
    if (s_done)
        return;

    const bool gameLoaded = (*reinterpret_cast<const uint8_t*>(0x00BA6831) == 0);
    const bool menuActive = (*reinterpret_cast<const uint8_t*>(0x00BA67A4) != 0);
    if (!gameLoaded || menuActive)
        return;

    using FindPlayerPedFn = void* (__cdecl*)(int);
    void* ped = reinterpret_cast<FindPlayerPedFn>(0x0056E210)(0);
    if (!ped)
        return;

    const DWORD now = GetTickCount();
    if (s_spawnSeenTick == 0)
    {
        s_spawnSeenTick = now;
        return;
    }
    if (now - s_spawnSeenTick < 2500)
        return;

    s_done = true;

    __try
    {
        uint8_t* pShowHud   = reinterpret_cast<uint8_t*>(0x00BA6769); // FrontEndMenuManager.m_bPrefsShowHud
        int*     pRadarMode = reinterpret_cast<int*>(0x00BA676C);     // FrontEndMenuManager.m_nPrefsRadarMode (0=Map&Blips, 1=Blips, 2=Off)
        bool changed = false;
        if (*pRadarMode == 2)
        {
            *pRadarMode = 0;
            changed = true;
        }
        if (*pShowHud == 0)
        {
            *pShowHud = 1;
            changed = true;
        }
        if (changed)
        {
            using SaveSettingsFn = void(__thiscall*)(void*);
            reinterpret_cast<SaveSettingsFn>(0x0057C660)(reinterpret_cast<void*>(0x00BA6748));
            Log("[SampFixes] Detected GTA SA RadarMode=OFF or ShowHud=0 after spawn; restored to Map & Blips + HUD ON.\n");

            char lang[8] = {};
            const bool isRo = (GetEnvironmentVariableA("MODURI_UI_LANG", lang, sizeof(lang)) > 0 && _stricmp(lang, "RO") == 0);
            AddSampChatMessage(
                isRo ? "[SampFixes] Miniharta/HUD-ul era pe OFF in setarile GTA SA - reactivat automat."
                     : "[SampFixes] GTA SA Radar/HUD was OFF in game settings - auto-enabled (Map & Blips).",
                0xFFA78BFA);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static int __fastcall Hook_FrontEndProcess(void* thisPtr, void* /*edx*/)
{
    bool suppressEsc = false;
    if (HMODULE hMM = GetModuleHandleA("ModManager.asi"))
    {
        using SuppressFn = bool(__cdecl*)();
        if (auto fn = reinterpret_cast<SuppressFn>(GetProcAddress(hMM, "Moduri_ShouldSuppressEscPause")))
            suppressEsc = fn();
    }
    const bool wasMenuInactive = (*reinterpret_cast<const uint8_t*>(0x00BA67A4) == 0);
    if (suppressEsc && wasMenuInactive)
    {
        *reinterpret_cast<int16_t*>(0x00B72CA0) = 0;        // CPad ESC key
        *reinterpret_cast<uint8_t*>(0x00BA6748 + 0x33) = 0; // m_bActivateMenuNextFrame
    }

    int ret = 0;
    InterlockedIncrement(&g_mainLoopHeartbeat);
    if (g_mainThreadId == 0)
        g_mainThreadId = GetCurrentThreadId();
    if (g_origFrontEndProcess)
    {
        using ProcessFn = int(__thiscall*)(void*);
        ret = reinterpret_cast<ProcessFn>(g_origFrontEndProcess)(thisPtr);
    }

    if (suppressEsc && wasMenuInactive && *reinterpret_cast<uint8_t*>(0x00BA67A4) != 0)
    {
        *reinterpret_cast<uint8_t*>(0x00BA67A4) = 0;
        *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;
    }

    ApplyCustomEscPauseMenuOnce();

    if (*reinterpret_cast<uint8_t*>(0x00BA67A4) == 0)
    {
        g_aaToastUntilTick = 0;
        g_aaWasOnAA = false;
    }

    if (g_bPendingOpenModuriMenu && *reinterpret_cast<uint8_t*>(0x00BA67A4) == 0)
    {
        const DWORD now = GetTickCount();
        const bool lmbStillDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (now - g_pendingOpenModuriTick >= 60 && !lmbStillDown)
        {
            g_bPendingOpenModuriMenu = false;
            OpenModuriSettingsHub();
        }
    }

    UpdateRememberCameraZoom();
    EnsureRadarEnabledOnceAfterSpawn();
    UpdateReconTimer();

    // Car Speed FPS Fix (Junior_Djjr): scales gHandlingDataMgr wheel drag (+4) by CTimer::ms_fTimeStep / 1.66666f
    // so vehicles don't decelerate overly fast at >30 FPS (zero water/swimming side-effects).
    if (g_bCarSpeedFpsFix)
    {
        __try {
            uintptr_t handlingBase = *reinterpret_cast<const uintptr_t*>(0x005B7273);
            if (handlingBase >= 0x10000u && handlingBase <= 0xFFFE0000u)
            {
                const float timeStep = *reinterpret_cast<const float*>(0x00B7CB5C); // CTimer::ms_fTimeStep
                const float ratio = std::clamp(timeStep / 1.66666f, 0.05f, 1.5f);
                *reinterpret_cast<float*>(handlingBase + 4u) = 0.9f * ratio;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // Native Infinite Run (CWorld::Players[0].m_bDoesNotGetTired @ 0x00B7CEE4):
    // disables sprint stamina drain without changing run speed at all.
    if (g_bInfiniteRun)
    {
        *reinterpret_cast<uint8_t*>(0x00B7CEE4) = 1;
    }

    return ret;
}

static WNDPROC g_origMapZoomWndProc = nullptr;
static HWND    g_mapZoomHwnd        = nullptr;

static LRESULT CALLBACK Hook_MapZoomWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (g_bMapZoomFix && msg == WM_MOUSEWHEEL)
    {
        __try {
            // FrontEndMenuManager: m_bMenuActive @ 0x00BA67A4, m_nCurrentMenuPage @ 0x00BA68A5 (5 = MAP), m_fMapZoom @ 0x00BA67AC
            if (*reinterpret_cast<const uint8_t*>(0x00BA67A4) != 0 &&
                *reinterpret_cast<const int8_t*>(0x00BA68A5) == 5)
            {
                const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                if (delta != 0)
                {
                    float& zoom = *reinterpret_cast<float*>(0x00BA67AC);
                    const float steps = static_cast<float>(delta) / static_cast<float>(WHEEL_DELTA);
                    zoom = std::clamp(zoom + steps * 65.0f, 300.0f, 1100.0f);
                    return 0;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (g_origMapZoomWndProc)
        return CallWindowProcA(g_origMapZoomWndProc, hWnd, msg, wParam, lParam);
    return DefWindowProcA(hWnd, msg, wParam, lParam);
}

bool EnsureMapZoomWndProcHook()
{
    if (!g_bMapZoomFix)
        return true;
    if (g_origMapZoomWndProc)
        return true;
    HWND hWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if (!hWnd || !IsWindow(hWnd))
        return false;
    WNDPROC cur = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(hWnd, GWLP_WNDPROC));
    if (cur && cur != Hook_MapZoomWndProc)
    {
        g_origMapZoomWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Hook_MapZoomWndProc)));
        g_mapZoomHwnd = hWnd;
        Log("[SampFixes] Installed ESC Map zoom WndProc hook (hwnd=%p).\n", hWnd);
        return true;
    }
    return false;
}

void InstallPauseAndAntiAfkFixes()
{
    // Show a clean bottom toast popup in the ESC menu when hovering/clicking Anti-Aliasing
    // while Proper Shaders' depth buffer locks MSAA OFF.
    if (!g_origDrawFrontEnd &&
        PatchRel32Call(reinterpret_cast<void*>(0x0053EB8C), &Hook_DrawFrontEnd, &g_origDrawFrontEnd))
    {
        Log("[SampFixes] Hooked CMenuManager::DrawFrontEnd at 0x0053EB8C (orig=%p).\n", g_origDrawFrontEnd);
    }

    if (!g_bRememberCameraZoom && !g_bCustomEscMenu && !g_bEnableRecon && !g_bCarSpeedFpsFix && !g_bInfiniteRun)
        return;

    // Hook FrontEndMenuManager.Process() call inside CGame::Process (0x0053BF44)
    // (chains cleanly with FakeESC.asi when both are installed)
    if (PatchRel32Call(reinterpret_cast<void*>(0x0053BF44), &Hook_FrontEndProcess, &g_origFrontEndProcess))
        Log("[SampFixes] Hooked FrontEndMenuManager::Process at 0x0053BF44 (orig=%p).\n", g_origFrontEndProcess);
}

