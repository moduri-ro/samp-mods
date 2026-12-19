#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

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

struct ServerSessionInfo
{
    std::string serverKey;   // Canonical key: lowercase "host:port" (domain preferred if launched with domain)
    std::string displayName; // Friendly server title (m_szHostname stripped of color codes, or serverKey)
    std::string ipPort;      // Resolved "ip:port" (if known)
    std::string nickname;    // Current player nickname
    bool valid() const { return !serverKey.empty() && !nickname.empty(); }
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
    static int GetCurrentDialogId();
    static bool ReadActiveDialogInfo(void*& outDlg, int& outId, int& outStyle, std::string& outCaption, std::string& outText);
    static bool IsChatInputOpen();
    static bool IsScoreboardOpen();
    static bool IsSAMPFUNCSConsoleOpen();
    static bool IsPauseMenuOpen();
    static bool IsInputActive();

    static bool RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static void ProcessChatCommands();
    static void ShutdownHooks();
    static bool AddChatMessage(const char* message, DWORD color = 0xFFFFFFFF);
    static void GetCommandDiag(int& outVer, uintptr_t& outInputPtr, int& outCmdCount, bool& outAdded, bool& outSendHook);

    static void ToggleCursor(bool bShow);
    static void FreezeGameControls(bool freeze);

    // Dialog hook addresses
    static uintptr_t GetDialogShowAddr();
    static uintptr_t GetDialogCloseAddr();
    static uintptr_t GetDialogHideAddr();

    // Direct SA-MP CDXUTEditBox read/write + Dialogs.asi interop
    static bool SetEditboxText(void* pDialog, const char* ansiText);
    static bool GetEditboxText(void* pDialog, char* outBuf, int outSize);
    static bool TrySetDialogsAsiInput(const char* ansiText);
    static bool TryGetDialogsAsiInput(char* outBuf, int outSize);
    static bool TryGetDialogsAsiAutoLoginCheck(int dialogId, bool& outVisible, bool& outChecked);

    // Server & player identity (command line + live CNetGame / CPlayerPool memory)
    static ServerSessionInfo GetSessionInfo();
    static std::string StripSampColors(const char* raw);
};
