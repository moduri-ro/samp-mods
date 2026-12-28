#include "plugin.h"
#include "Config.h"
#include "DialogRenderer.h"
#include "SampUtils.h"
#include "SettingsMenu.h"
#include "RenderWare.h"
#include "CPad.h"
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <vector>
#include <safetyhook.hpp>
#include <windows.h>

namespace
{
    HWND g_hWnd = nullptr;
    WNDPROC g_origWndProc = nullptr;
    bool g_dialogHooksInstalled = false;
    bool g_sharedEvents = false;
    unsigned g_traceRemaining = 0;
    std::string g_tracePath;

    void Trace(const char* event)
    {
        if (!g_traceRemaining) return;
        --g_traceRemaining;
        FILE* file = nullptr;
        if (fopen_s(&file, g_tracePath.c_str(), "a") == 0)
        {
            fprintf(file, "%lu pid=%lu %s\n", GetTickCount(), GetCurrentProcessId(), event);
            fclose(file);
        }
    }
    int g_framesAfterSamp = 0;
    bool g_settingsRenderedBeforePresent = false;
    bool g_fallbackRenderInScene = false;

    safetyhook::InlineHook g_hookDialogDraw;
    safetyhook::InlineHook g_hookDialogShow;
    safetyhook::InlineHook g_hookDialogClose;
    safetyhook::InlineHook g_hookDialogHide;

    uintptr_t g_hookedAddrDraw  = 0;
    uintptr_t g_hookedAddrShow  = 0;
    uintptr_t g_hookedAddrClose = 0;
    uint8_t   g_expectedDrawBytes[5] = {};
    uint8_t   g_expectedShowBytes[5] = {};
    DWORD     g_lastHookIntegrityCheckTick = 0;

    bool g_hasSyncedSig = false;
    ActiveDialogSignature g_lastSyncedSig{};

    void RecordSyncedDialog(void* pThis)
    {
        ActiveDialogSignature sig{};
        if (SampUtils::ReadActiveDialogSignature(pThis, sig))
        {
            g_lastSyncedSig = sig;
            g_hasSyncedSig = true;
        }
        else
        {
            g_hasSyncedSig = false;
        }
    }

    void SyncDialogFromMemory(void* pThis)
    {
        if (!Config::GetEnabled() || !pThis)
            return;

        ActiveDialogSignature sig{};
        if (!SampUtils::ReadActiveDialogSignature(pThis, sig))
        {
            if (g_hasSyncedSig || DialogRenderer::HasActiveDialog())
            {
                g_hasSyncedSig = false;
                DialogRenderer::OnDialogHide();
            }
            return;
        }

        if (g_hasSyncedSig && DialogRenderer::HasActiveDialog() && sig == g_lastSyncedSig)
            return;

        int id = -1, style = 0;
        std::string caption, text, btn1, btn2;
        if (SampUtils::ReadActiveDialogInfo(pThis, id, style, caption, text, btn1, btn2))
        {
            g_lastSyncedSig = sig;
            g_hasSyncedSig = true;
            Trace("show fallback");
            DialogRenderer::OnDialogShow(pThis, id, style, caption.c_str(), text.c_str(), btn1.c_str(), btn2.c_str());
        }
    }

    void __fastcall Hooked_CDialog_Draw(void* pThis, void* /*edx*/)
    {
        SyncDialogFromMemory(pThis);
        const bool custom = DialogRenderer::ShouldSuppressStockDialog();
        static int lastDraw = -1;
        if (g_traceRemaining && lastDraw != int(custom))
        {
            lastDraw = int(custom);
            Trace(custom ? "draw custom" : "draw stock");
        }
        if (custom)
        {
            if (g_fallbackRenderInScene)
                return;

            IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
            const bool needScene = (pDevice && *reinterpret_cast<uint8_t*>(0xC97C54) == 0);
            const HRESULT hrBegin = needScene ? pDevice->BeginScene() : S_OK;
            const bool sceneBegun = needScene && SUCCEEDED(hrBegin);

            if (needScene && FAILED(hrBegin))
            {
                g_fallbackRenderInScene = true;
                DialogRenderer::LogDiagnostics("[Dialogs] Present BeginScene failed (0x%08X), falling back to drawAfterFadeEvent",
                                               static_cast<unsigned>(hrBegin));
                return;
            }

            const bool drewCustom = DialogRenderer::Render();
            if (drewCustom && SettingsMenu::IsOpen() && !g_settingsRenderedBeforePresent)
            {
                SettingsMenu::Render();
                g_settingsRenderedBeforePresent = true;
            }

            if (sceneBegun)
                pDevice->EndScene();

            if (drewCustom)
                return;
        }

        if (g_hookDialogDraw)
            g_hookDialogDraw.thiscall<void>(pThis);
    }

    void __fastcall Hooked_CDialog_Show(void* pThis, void* /*edx*/, int id, int style,
                                        const char* szCaption, const char* szText,
                                        const char* szButton1, const char* szButton2, BOOL bServerside)
    {
        static thread_local bool s_inShow = false;
        if (s_inShow)
        {
            if (g_hookDialogShow)
                g_hookDialogShow.thiscall<void>(pThis, id, style, szCaption, szText, szButton1, szButton2, bServerside);
            return;
        }
        s_inShow = true;
        if (g_hookDialogShow)
            g_hookDialogShow.thiscall<void>(pThis, id, style, szCaption, szText, szButton1, szButton2, bServerside);

        Trace("show direct");
        DialogRenderer::OnDialogShow(pThis, id, style, szCaption, szText, szButton1, szButton2);
        RecordSyncedDialog(pThis);
        s_inShow = false;
    }

    void __fastcall Hooked_CDialog_Close(void* pThis, void* /*edx*/, char button)
    {
        g_hasSyncedSig = false;
        DialogRenderer::OnDialogClose(pThis, button);
        if (g_hookDialogClose)
            g_hookDialogClose.thiscall<void>(pThis, button);
    }

    void __fastcall Hooked_CDialog_Hide(void* pThis, void* /*edx*/)
    {
        g_hasSyncedSig = false;
        DialogRenderer::OnDialogHide();
        if (g_hookDialogHide)
            g_hookDialogHide.thiscall<void>(pThis);
    }

    void __cdecl OrigCloseBridge(void* pDialog, char button)
    {
        if (g_hookDialogClose)
            g_hookDialogClose.thiscall<void>(pDialog, button);
        else if (const uintptr_t addr = SampUtils::GetDialogCloseAddr())
            reinterpret_cast<void(__thiscall*)(void*, char)>(addr)(pDialog, button);
    }

    LRESULT CALLBACK Hooked_WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (SettingsMenu::IsOpen())
        {
            if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)
            {
                if (wParam == VK_F8 || wParam == VK_SNAPSHOT || (msg == WM_SYSKEYDOWN && wParam == VK_RETURN))
                    return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
                return 0;
            }
            if (msg == WM_KEYUP || msg == WM_SYSKEYUP)
            {
                if (wParam == VK_ESCAPE)
                    return 0;
                return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
            }
            if (msg == WM_CHAR || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
                msg == WM_RBUTTONDOWN || msg == WM_MOUSEWHEEL || msg == WM_MOUSEMOVE)
            {
                return 0;
            }
        }
        else if (DialogRenderer::HandleWndProc(hWnd, msg, wParam, lParam))
        {
            return 0;
        }

        if (g_origWndProc)
            return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
        return DefWindowProcA(hWnd, msg, wParam, lParam);
    }

    void EnsureWndProcHook()
    {
        if (g_origWndProc)
            return;
        if (!SampUtils::IsSampInitialized())
            return;
        if (g_framesAfterSamp < 45 && !SampUtils::IsDialogActive())
            return;

        HWND hwnd = RsGlobal.ps ? RsGlobal.ps->window : nullptr;
        if (!hwnd)
            hwnd = *reinterpret_cast<HWND*>(0xC97C1C);
        if (!hwnd)
            return;

        g_hWnd = hwnd;
        g_origWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hooked_WndProc)));
        DialogRenderer::LogDiagnostics("[Dialogs] Installed WndProc hook: prev=%p ours=%p cur=%p",
                                       g_origWndProc, &Hooked_WndProc,
                                       reinterpret_cast<void*>(GetWindowLongPtrA(g_hWnd, GWLP_WNDPROC)));
    }

    bool SafeRead5Bytes(uintptr_t addr, uint8_t out[5])
    {
        __try
        {
            memcpy(out, reinterpret_cast<const void*>(addr), 5);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    void EnsureDialogHooks()
    {
        if (!SampUtils::IsSampAvailable())
            return;

        // Wait until SA-MP (and SA-MP Addon / samp.asi, if installed) has initialized g_pDialog
        // so we chain cleanly on top of any samp.asi patches instead of being overwritten by them.
        if (!SampUtils::IsSampInitialized())
            return;

        if (g_dialogHooksInstalled)
        {
            // Self-heal check (every 500ms): re-chain if SA-MP Addon (samp.asi) overwrote
            // CDialog::Draw or CDialog::Show with its own raw JMP.
            const DWORD now = GetTickCount();
            if ((now - g_lastHookIntegrityCheckTick) >= 500)
            {
                g_lastHookIntegrityCheckTick = now;

                auto checkHook = [](uintptr_t addr, uint8_t expected[5], safetyhook::InlineHook& hook,
                                    void* detour, const char* tag) {
                    if (!addr) return;
                    uint8_t curBytes[5] = {};
                    if (!SafeRead5Bytes(addr, curBytes) || memcmp(curBytes, expected, 5) == 0)
                        return;

                    bool isSampAddon = false;
                    if (curBytes[0] == 0xE9)
                    {
                        int32_t rel = 0;
                        memcpy(&rel, curBytes + 1, 4);
                        const uintptr_t jmpTarget = addr + 5 + rel;
                        HMODULE hOwner = nullptr;
                        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                               reinterpret_cast<LPCSTR>(jmpTarget), &hOwner) && hOwner)
                        {
                            HMODULE hSampAddon = GetModuleHandleA("samp.asi");
                            isSampAddon = (hSampAddon && hOwner == hSampAddon);
                        }
                    }

                    if (isSampAddon)
                    {
                        static std::vector<safetyhook::InlineHook> s_retiredHooks;
                        auto newHook = safetyhook::create_inline(reinterpret_cast<void*>(addr), detour);
                        if (newHook)
                        {
                            s_retiredHooks.push_back(std::move(hook));
                            char msg[64];
                            snprintf(msg, sizeof(msg), "restored %s after Addon", tag);
                            Trace(msg);
                            hook = std::move(newHook);
                            SafeRead5Bytes(addr, expected);
                        }
                    }
                    else
                    {
                        char msg[64];
                        snprintf(msg, sizeof(msg), "%s bytes %02X %02X %02X %02X %02X",
                                 tag, curBytes[0], curBytes[1], curBytes[2], curBytes[3], curBytes[4]);
                        Trace(msg);
                        memcpy(expected, curBytes, 5);
                    }
                };

                checkHook(g_hookedAddrDraw, g_expectedDrawBytes, g_hookDialogDraw, reinterpret_cast<void*>(Hooked_CDialog_Draw), "draw");
                if (!g_sharedEvents)
                    checkHook(g_hookedAddrShow, g_expectedShowBytes, g_hookDialogShow, reinterpret_cast<void*>(Hooked_CDialog_Show), "show");
            }
            return;
        }

        const uintptr_t addrDraw  = SampUtils::GetDialogDrawAddr();
        const uintptr_t addrShow  = SampUtils::GetDialogShowAddr();
        const uintptr_t addrClose = SampUtils::GetDialogCloseAddr();
        const uintptr_t addrHide  = SampUtils::GetDialogHideAddr();

        if (!addrDraw || !addrShow || !addrClose)
            return;

        static DWORD retryAt = 0;
        const DWORD now = GetTickCount();
        if (retryAt && LONG(now - retryAt) < 0) return;
        retryAt = now + 500;
        if (!g_hookDialogDraw)
            g_hookDialogDraw = safetyhook::create_inline(reinterpret_cast<void*>(addrDraw), Hooked_CDialog_Draw);
        if (!g_hookDialogDraw) { Trace("draw install failed"); return; }

        // Only one plugin should restore the shared callbacks after Addon replaces them.
        // Older AutoLogin builds and standalone installs keep the direct path.
        auto login = GetModuleHandleA("AutoLogin.asi");
        using EnsureEvents = bool(__cdecl*)();
        auto ensure = login ? reinterpret_cast<EnsureEvents>(GetProcAddress(login, "Moduri_AutoLogin_EnsureDialogEventsV1")) : nullptr;
        if (ensure && !g_hookDialogShow && !g_hookDialogClose && !g_hookDialogHide)
        {
            if (!ensure()) { Trace("waiting for shared events"); return; }
            g_hookedAddrDraw = addrDraw;
            SafeRead5Bytes(addrDraw, g_expectedDrawBytes);
            g_lastHookIntegrityCheckTick = GetTickCount();
            DialogRenderer::SetOriginalCloseFn(&OrigCloseBridge);
            g_sharedEvents = g_dialogHooksInstalled = true;
            Trace("shared events ready");
            return;
        }
        if (!g_hookDialogShow)
            g_hookDialogShow = safetyhook::create_inline(reinterpret_cast<void*>(addrShow), Hooked_CDialog_Show);
        if (!g_hookDialogClose)
            g_hookDialogClose = safetyhook::create_inline(reinterpret_cast<void*>(addrClose), Hooked_CDialog_Close);
        if (addrHide && !g_hookDialogHide)
            g_hookDialogHide = safetyhook::create_inline(reinterpret_cast<void*>(addrHide), Hooked_CDialog_Hide);
        if (!g_hookDialogShow || !g_hookDialogClose) { Trace("direct install failed"); return; }
        Trace("direct events ready");

        g_hookedAddrDraw  = addrDraw;
        g_hookedAddrShow  = addrShow;
        g_hookedAddrClose = addrClose;
        SafeRead5Bytes(addrDraw, g_expectedDrawBytes);
        SafeRead5Bytes(addrShow, g_expectedShowBytes);
        g_lastHookIntegrityCheckTick = GetTickCount();

        DialogRenderer::SetOriginalCloseFn(&OrigCloseBridge);
        g_dialogHooksInstalled = true;
    }

    void ShutdownAll()
    {
        g_sharedEvents = false;
        if (g_hWnd && g_origWndProc)
        {
            SetWindowLongPtrA(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
            g_origWndProc = nullptr;
            g_hWnd = nullptr;
        }
        g_hookDialogDraw.reset();
        g_hookDialogShow.reset();
        g_hookDialogClose.reset();
        g_hookDialogHide.reset();
        g_dialogHooksInstalled = false;

        SettingsMenu::Shutdown();
        DialogRenderer::Shutdown();
    }
}

extern "C" __declspec(dllexport) void __cdecl Moduri_Dialogs_ShowV1(void* dlg, int id, int style,
    const char* caption, const char* body, const char* first, const char* second)
{
    if (!g_sharedEvents) return;
    Trace("show shared");
    DialogRenderer::OnDialogShow(dlg, id, style, caption, body, first, second);
    RecordSyncedDialog(dlg);
}

extern "C" __declspec(dllexport) void __cdecl Moduri_Dialogs_CloseV1(void* dlg, char button)
{
    if (!g_sharedEvents) return;
    g_hasSyncedSig = false;
    DialogRenderer::OnDialogClose(dlg, button);
}

extern "C" __declspec(dllexport) void __cdecl Moduri_Dialogs_HideV1()
{
    if (!g_sharedEvents) return;
    g_hasSyncedSig = false;
    DialogRenderer::OnDialogHide();
}

class DialogsPlugin
{
public:
    DialogsPlugin()
    {
        plugin::Events::initRwEvent += []() {
            Config::Load();
            g_tracePath = Config::GetIniPath() + ".trace";
            if (GetFileAttributesA(g_tracePath.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                g_traceRemaining = 80;
                Trace(GetModuleHandleA("samp.asi") ? "start Addon" : "start");
            }
            DialogRenderer::Initialize();
            SettingsMenu::Initialize();
            EnsureDialogHooks();
        };

        plugin::Events::gameProcessEvent += []() {
            EnsureDialogHooks();
            SettingsMenu::Process();

            if (DialogRenderer::ShouldSuppressEscPause() || SettingsMenu::ShouldSuppressEscPause())
            {
                CPad::NewKeyState.esc = 0;
                CPad::OldKeyState.esc = 0;
            }
        };

        plugin::Events::drawAfterFadeEvent += []() {
            EnsureDialogHooks();
            if (SampUtils::IsSampInitialized())
                ++g_framesAfterSamp;
            EnsureWndProcHook();

            g_settingsRenderedBeforePresent = false;
            const bool dialogOnTop = !g_fallbackRenderInScene && DialogRenderer::ShouldSuppressStockDialog();
            if (g_fallbackRenderInScene)
                DialogRenderer::Render();

            if (SettingsMenu::IsOpen() && !dialogOnTop)
            {
                SettingsMenu::Render();
                g_settingsRenderedBeforePresent = true;
            }
        };

        plugin::Events::d3dLostEvent += []() {
            DialogRenderer::OnLostDevice();
            SettingsMenu::OnLostDevice();
        };

        plugin::Events::d3dResetEvent += []() {
            DialogRenderer::OnResetDevice();
            SettingsMenu::OnResetDevice();
        };

        plugin::Events::shutdownRwEvent += []() {
            ShutdownAll();
        };
    }

    ~DialogsPlugin()
    {
        ShutdownAll();
    }
} g_dialogsPlugin;
