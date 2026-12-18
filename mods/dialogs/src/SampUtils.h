#pragma once
#include <windows.h>
#include <cstdint>

enum class SampVersion
{
    Unknown,
    R1,
    R2,
    R3,
    R4,
    R4_2,
    R5,
    DL
};

class SampUtils
{
public:
    static SampVersion GetSampVersion();
    static bool IsSampAvailable();
    static bool IsSampInitialized();

    static uintptr_t GetSampBase();
    static void* GetDialogPtr();
    static bool IsDialogActive();
    static bool IsChatInputOpen();
    static bool IsScoreboardOpen();
    static bool IsSAMPFUNCSConsoleOpen();
    static bool IsInputActive();

    static bool RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static void ProcessChatCommands();
    static bool AddChatMessage(const char* message, DWORD color = 0xFFFFFFFF);

    static void SetCursorMode(int mode, bool immediately);
    static void ToggleCursor(bool bShow);
    static void FreezeGameControls(bool freeze);

    // Function addresses for hooks (resolved via table + signature fallback)
    static uintptr_t GetDialogDrawAddr();
    static uintptr_t GetDialogShowAddr();
    static uintptr_t GetDialogCloseAddr();
    static uintptr_t GetDialogHideAddr();

    // Sync modified editbox/listbox values back into SA-MP's internal CDXUT controls before CDialog::Close
    static bool SetEditboxText(void* pDialog, const char* ansiText);
    static bool SetListboxSelectedIndex(void* pDialog, int index);
};
