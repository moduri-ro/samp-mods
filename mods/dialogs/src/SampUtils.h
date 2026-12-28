#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

struct ActiveDialogSignature
{
    int id = -1;
    int style = 0;
    uintptr_t textPtr = 0;
    size_t textLen = 0;
    uint64_t contentHash = 0;

    bool operator==(const ActiveDialogSignature& o) const
    {
        return id == o.id && style == o.style && textPtr == o.textPtr &&
               textLen == o.textLen && contentHash == o.contentHash;
    }
    bool operator!=(const ActiveDialogSignature& o) const { return !(*this == o); }
};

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

    // Fallback CDialog memory inspection (handles SA-MP Addon / samp.asi when CDialog::Show is bypassed)
    static bool ReadActiveDialogSignature(void* pDialog, ActiveDialogSignature& outSig);
    static bool ReadActiveDialogInfo(void* pDialog, int& outId, int& outStyle,
                                     std::string& outCaption, std::string& outText,
                                     std::string& outButton1, std::string& outButton2);
};
