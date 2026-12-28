#pragma once
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>

class DialogRenderer
{
public:
    static void Initialize();
    static void Shutdown();

    static void OnLostDevice();
    static void OnResetDevice();

    // Called from CDialog hooks
    static void OnDialogShow(void* pDialog, int id, int style, const char* szCaption,
                             const char* szText, const char* szButton1, const char* szButton2);
    static void OnDialogClose(void* pDialog, char button);
    static void OnDialogHide();

    // Called from drawAfterFadeEvent; renders custom dialog if active
    static bool Render();

    // Called from CDialog::Draw detour; returns true to suppress SA-MP's stock DXUT draw
    static bool ShouldSuppressStockDialog();

    // Called from WndProc hook; returns true if message was consumed
    static bool HandleWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

    // True while our custom dialog is actively visible and intercepting input
    static bool IsCustomDialogVisible();

    // True when DialogRenderer currently holds parsed dialog data
    static bool HasActiveDialog();

    // Diagnostic pointer helper for logging
    static void LogDiagnostics(const char* fmt, ...);

    // Force layout rebuild on next frame (called when SettingsMenu changes font/theme/etc.)
    static void InvalidateLayout();

    // Suppresses GTA ESC pause menu briefly right after closing a dialog with ESC
    static bool ShouldSuppressEscPause();

    // Hook setter for calling original CDialog::Close
    using FnDialogClose = void(__cdecl*)(void* pDialog, char button);
    static void SetOriginalCloseFn(FnDialogClose fn);

    // Interop helpers for external mods (e.g. AutoLogin.asi)
    static bool SetExternalInputText(const char* text);
    static bool GetExternalInputText(char* outBuf, int outSize);
};
