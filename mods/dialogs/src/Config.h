#pragma once
#include <cstdint>
#include <string>

struct SavedDialogData
{
    int selectedIndex = 0;
    float scrollY = 0.0f;
    std::string inputText;
};

class Config
{
public:
    static void Load();
    static void Save();
    static void ResetToDefault();
    static const std::string& GetIniPath();

    static bool GetEnabled();
    static void SetEnabled(bool val);

    static int GetLanguage(); // 0 = EN, 1 = RO
    static void SetLanguage(int val);

    static int GetThemeStyle(); // 0 = MODURI Dark, 1 = Midnight Glass, 2 = Compact Slate
    static void SetThemeStyle(int val);

    static void GetAccentColor(int& r, int& g, int& b);
    static void SetAccentColor(int r, int g, int b);

    static int GetFontSize(); // 13..26 (21 matches /mods)
    static void SetFontSize(int val);

    static int GetOpacity(); // 65..100
    static void SetOpacity(int val);

    static int GetBackdropDim(); // 0..70
    static void SetBackdropDim(int val);

    static int GetSearchMode(); // 0 = Ctrl+F/Icon, 1 = Smart Auto (12+), 2 = Always On, 3 = Off
    static void SetSearchMode(int val);

    static bool GetAnimations();
    static void SetAnimations(bool val);

    static bool GetSaveDialogData();
    static void SetSaveDialogData(bool val);

    static bool GetShowInputLang();
    static void SetShowInputLang(bool val);

    static bool GetShowDialogId();
    static void SetShowDialogId(bool val);

    static bool GetRememberPos();
    static void SetRememberPos(bool val);

    // Per-dialog remembered input / selection
    static uint64_t MakeDialogKey(int dialogId, const std::string& strippedCaption);
    static bool TryGetSavedDialogData(uint64_t key, SavedDialogData& outData);
    static void SaveDialogDataEntry(uint64_t key, const SavedDialogData& data);

    static const std::string& GetAsiDir();
};
