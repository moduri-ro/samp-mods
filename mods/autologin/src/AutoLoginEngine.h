#pragma once
#include <windows.h>
#include <string>
#include "SampUtils.h"

struct PendingCaptureInfo
{
    bool valid = false;
    bool readyToPrompt = false;
    bool autoSaveAfterConfirm = false;
    bool isUpdate = false;
    DWORD captureTick = 0;
    DWORD promptStartTick = 0;
    ServerSessionInfo session;
    std::string dpapiHex;
};

class AutoLoginEngine
{
public:
    static void Initialize();
    static void Shutdown();
    static void Tick();

    // Pending captured password actions (used by Save Bar, hotkeys, and /autologin menu)
    static bool HasPendingPrompt();
    static const PendingCaptureInfo& GetPendingCapture();
    static bool AcceptPendingCapture();
    static void RejectPendingCapture(bool neverAskAgain);

    // Wrong-password guard reset (e.g. after user updates password in /autologin)
    static void ClearWrongPasswordPause();
    static bool IsWrongPasswordPaused();

    // Cached current session info (refreshed automatically)
    static ServerSessionInfo GetSession();

    // Dialogs.asi opt-in checkbox IPC (returns true when Dialogs.asi should show "Remember password")
    static bool QueryDialogCheckbox(int dialogId, int style, const char* szCaption,
                                    const char* szText, const char* szButton1, bool* outIsUpdate);
};
