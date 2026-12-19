#include "plugin.h"
#include "CPad.h"
#include "RenderWare.h"
#include "AutoLoginEngine.h"
#include "SampUtils.h"
#include "SettingsMenu.h"
#include "Vault.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include <cstdio>
#include <cstring>

namespace
{
    HWND g_hWnd = nullptr;
    WNDPROC g_origWndProc = nullptr;
    bool g_cmdsRegistered = false;
    DWORD g_lastCmdTryTick = 0;

    void __cdecl Cmd_AutoLogin(const char* params)
    {
        if (params && params[0])
        {
            while (*params == ' ') ++params;
            if (_stricmp(params, "on") == 0)
            {
                Vault::Settings().enabled = true;
                Vault::SaveSettings();
                SettingsMenu::ShowToast("AutoLogin ON", 1200);
                return;
            }
            if (_stricmp(params, "off") == 0)
            {
                Vault::Settings().enabled = false;
                Vault::SaveSettings();
                SettingsMenu::ShowToast("AutoLogin OFF", 1200);
                return;
            }
            if (_stricmp(params, "save") == 0)
            {
                if (AutoLoginEngine::HasPendingPrompt())
                    AutoLoginEngine::AcceptPendingCapture();
                else
                    SettingsMenu::OpenTab(1);
                return;
            }
            if (_stricmp(params, "list") == 0 || _stricmp(params, "accounts") == 0)
            {
                SettingsMenu::OpenTab(1);
                return;
            }
        }
        SettingsMenu::Toggle();
    }

    void __cdecl Cmd_Mods(const char*)
    {
        if (HMODULE hMgr = GetModuleHandleA("ModManager.asi"))
        {
            if (auto fn = reinterpret_cast<void(__cdecl*)(float, float)>(ModuriNav::ResumeEntry(hMgr)))
            {
                fn(-1.0f, -1.0f);
                return;
            }
        }
        SettingsMenu::Toggle();
    }

    void WriteStatusLine(const char* stage)
    {
        HMODULE mod = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&WriteStatusLine), &mod))
            return;
        wchar_t path[MAX_PATH] = {};
        DWORD len = GetModuleFileNameW(mod, path, MAX_PATH);
        if (!len || len >= MAX_PATH) return;
        wchar_t* leaf = wcsrchr(path, L'\\');
        if (!leaf) return;
        wcscpy_s(leaf + 1, path + MAX_PATH - (leaf + 1), L"AutoLogin.log");

        int ver = 0, cmdCount = -1;
        uintptr_t inputPtr = 0;
        bool added = false, sendHook = false;
        SampUtils::GetCommandDiag(ver, inputPtr, cmdCount, added, sendHook);

        SYSTEMTIME t{};
        GetLocalTime(&t);
        char line[256];
        int n = std::snprintf(line, sizeof(line),
            "%04u-%02u-%02u %02u:%02u:%02u stage=%s ver=%d input=0x%08X cmds=%d added=%d sendHook=%d\r\n",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
            stage, ver, static_cast<unsigned>(inputPtr), cmdCount, added ? 1 : 0, sendHook ? 1 : 0);
        if (n <= 0 || n >= static_cast<int>(sizeof(line))) return;

        HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(h, line, static_cast<DWORD>(n), &written, nullptr);
        CloseHandle(h);
    }

    void EnsureCommands()
    {
        if (g_cmdsRegistered)
            return;
        const DWORD now = GetTickCount();
        if (now - g_lastCmdTryTick < 500)
            return;
        g_lastCmdTryTick = now;
        if (!SampUtils::IsSampInitialized())
            return;

        SampUtils::RegisterChatCommand("autologin", Cmd_AutoLogin);
        if (!GetModuleHandleA("ModManager.asi"))
        {
            SampUtils::RegisterChatCommand("mods", Cmd_Mods);
            SampUtils::RegisterChatCommand("moduri", Cmd_Mods);
        }
        g_cmdsRegistered = true;
        WriteStatusLine("cmds_registered");
    }

    LRESULT CALLBACK Hooked_WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (SettingsMenu::HandleWndProc(hWnd, msg, wParam, lParam))
            return 0;

        if (g_origWndProc)
            return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
        return DefWindowProcA(hWnd, msg, wParam, lParam);
    }

    void EnsureWndProcHook()
    {
        if (g_origWndProc || !SampUtils::IsSampInitialized())
            return;

        HWND hwnd = RsGlobal.ps ? RsGlobal.ps->window : nullptr;
        if (!hwnd)
            hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (!hwnd)
            return;

        g_hWnd = hwnd;
        g_origWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hooked_WndProc)));
    }

    DWORD g_lastTickFrame = 0;

    void RunFrameTick()
    {
        const DWORD frame = *reinterpret_cast<const DWORD*>(0x00B7CB4C); // CTimer::m_FrameCounter
        if (frame != 0 && frame == g_lastTickFrame)
            return;
        g_lastTickFrame = frame;

        EnsureCommands();
        SampUtils::ProcessChatCommands();
        EnsureWndProcHook();
        AutoLoginEngine::Tick();
        ModuriWelcome::Update();

        if (SettingsMenu::IsOpen())
        {
            CPad::NewKeyState.esc = 0;
            CPad::OldKeyState.esc = 0;
        }
    }

    void ShutdownAll()
    {
        if (g_hWnd && g_origWndProc)
        {
            SetWindowLongPtrA(g_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
            g_origWndProc = nullptr;
            g_hWnd = nullptr;
        }
        AutoLoginEngine::Shutdown();
        SampUtils::ShutdownHooks();
        SettingsMenu::Shutdown();
        ModuriNav::detail::Shutdown();
    }
}

class AutoLoginPlugin
{
public:
    AutoLoginPlugin()
    {
        plugin::Events::initRwEvent += []() {
            Vault::Load();
            AutoLoginEngine::Initialize();
            WriteStatusLine("init_rw");
        };

        plugin::Events::processScriptsEvent += []() {
            RunFrameTick();
        };

        plugin::Events::drawAfterFadeEvent += []() {
            RunFrameTick();
            IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
            if (!pDevice) return;
            SettingsMenu::RenderOverlay(pDevice);
        };

        plugin::Events::d3dLostEvent += []() {
            SettingsMenu::OnLostDevice();
        };

        plugin::Events::d3dResetEvent += []() {
            SettingsMenu::OnResetDevice();
        };

        plugin::Events::shutdownRwEvent += []() {
            ShutdownAll();
        };
    }

    ~AutoLoginPlugin()
    {
        ShutdownAll();
    }
} g_autoLoginPlugin;
