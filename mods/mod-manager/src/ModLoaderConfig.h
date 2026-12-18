#pragma once
#include <string>
#include <vector>

struct ManagedModEntry
{
    std::string folderName;     // Exact folder name on disk inside modloader/
    std::string lowerName;      // Lowercase key stored in modloader.ini IgnoreMods
    bool        hasAsi = false; // Contains .asi/.dll -> restart required to unload/load
    bool        enabled = true;
    bool        initialEnabled = true;
};

class ModLoaderConfig
{
public:
    static void Initialize();
    static void Refresh(bool captureInitial = false);

    static bool IsModLoaderAvailable();
    static const std::string& GetModLoaderIniPath();
    static const std::string& GetActiveProfile();

    static std::vector<ManagedModEntry>& GetEntries();
    static bool ToggleMod(size_t index);
    static bool EnableAllMods();
    static bool HasPendingRestartChanges();
    static int  GetPendingRestartCount();

private:
    static bool SaveIgnoreList();
};
