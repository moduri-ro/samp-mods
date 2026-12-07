#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include "ModLoaderConfig.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace
{
    std::string g_gameRoot;
    std::string g_modloaderDir;
    std::string g_modloaderIniPath;
    std::string g_activeProfile = "Default";
    std::string g_selfFolderLower;
    bool g_modloaderFound = false;

    std::vector<ManagedModEntry> g_entries;
    std::unordered_map<std::string, bool> g_initialState;

    std::string Trim(const std::string& s)
    {
        size_t a = 0;
        while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
            ++a;
        size_t b = s.size();
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
            --b;
        return s.substr(a, b - a);
    }

    std::string ToLower(const std::string& s)
    {
        std::string out = s;
        for (char& c : out)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }

    bool EndsWithInsensitive(const std::string& s, const char* suffix)
    {
        std::string sl = ToLower(s);
        std::string su = ToLower(suffix);
        if (sl.size() < su.size()) return false;
        return sl.compare(sl.size() - su.size(), su.size(), su) == 0;
    }

    bool FolderContainsBinary(const std::string& dir, int depth)
    {
        if (depth < 0) return false;
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = FindFirstFileA((dir + "\\*").c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE)
            return false;

        bool found = false;
        do
        {
            if (fd.cFileName[0] == '.' && (fd.cFileName[1] == '\0' || (fd.cFileName[1] == '.' && fd.cFileName[2] == '\0')))
                continue;

            std::string name(fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                if (depth > 0 && FolderContainsBinary(dir + "\\" + name, depth - 1))
                {
                    found = true;
                    break;
                }
            }
            else
            {
                if (EndsWithInsensitive(name, ".asi") || EndsWithInsensitive(name, ".dll"))
                {
                    found = true;
                    break;
                }
            }
        } while (FindNextFileA(hFind, &fd));

        FindClose(hFind);
        return found;
    }

    void DetectPaths()
    {
        char exePath[MAX_PATH] = {};
        GetModuleFileNameA(NULL, exePath, MAX_PATH);
        char* slash = strrchr(exePath, '\\');
        if (slash) *(slash + 1) = '\0';
        g_gameRoot = exePath;
        g_modloaderDir = g_gameRoot + "modloader";
        g_modloaderIniPath = g_modloaderDir + "\\modloader.ini";

        DWORD attr = GetFileAttributesA(g_modloaderDir.c_str());
        g_modloaderFound = (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));

        // Identify which top-level modloader subfolder hosts ModManager.asi so we never disable ourselves
        HMODULE hSelf = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(&ModLoaderConfig::Initialize), &hSelf) && hSelf)
        {
            char modPath[MAX_PATH] = {};
            GetModuleFileNameA(hSelf, modPath, MAX_PATH);
            std::string fullLower = ToLower(modPath);
            std::string prefixLower = ToLower(g_modloaderDir + "\\");
            if (fullLower.rfind(prefixLower, 0) == 0)
            {
                std::string rel = fullLower.substr(prefixLower.size());
                size_t nextSlash = rel.find('\\');
                g_selfFolderLower = (nextSlash != std::string::npos) ? rel.substr(0, nextSlash) : rel;
            }
        }
    }

    std::string ReadActiveProfileAndIgnores(std::unordered_set<std::string>& outIgnored)
    {
        outIgnored.clear();
        std::string profile = "Default";

        std::ifstream in(g_modloaderIniPath);
        if (!in.is_open())
            return profile;

        std::vector<std::string> lines;
        std::string line;
        while (std::getline(in, line))
            lines.push_back(line);
        in.close();

        // Pass 1: find active profile from [Folder.Config]
        std::string curSec;
        for (const auto& raw : lines)
        {
            std::string t = Trim(raw);
            if (t.empty() || t[0] == ';' || t[0] == '#') continue;
            if (t.front() == '[' && t.back() == ']')
            {
                curSec = ToLower(Trim(t.substr(1, t.size() - 2)));
                continue;
            }
            if (curSec == "folder.config")
            {
                size_t eq = t.find('=');
                if (eq != std::string::npos)
                {
                    std::string k = ToLower(Trim(t.substr(0, eq)));
                    std::string v = Trim(t.substr(eq + 1));
                    if (k == "profile" && !v.empty())
                        profile = v;
                }
            }
        }

        // Pass 2: read [Profiles.<Profile>.IgnoreMods]
        const std::string targetSec = ToLower("Profiles." + profile + ".IgnoreMods");
        curSec.clear();
        for (const auto& raw : lines)
        {
            std::string t = Trim(raw);
            if (t.empty() || t[0] == ';' || t[0] == '#') continue;
            if (t.front() == '[' && t.back() == ']')
            {
                curSec = ToLower(Trim(t.substr(1, t.size() - 2)));
                continue;
            }
            if (curSec == targetSec)
            {
                outIgnored.insert(ToLower(t));
            }
        }

        return profile;
    }

    bool ShouldSkipFolder(const std::string& lowerName)
    {
        if (lowerName.empty() || lowerName[0] == '.')
            return true;
        if (lowerName == "_ignore" || lowerName == "asi mods (by moduri.ro)")
            return true;
        if (!g_selfFolderLower.empty() && lowerName == g_selfFolderLower)
            return true;
        return false;
    }
    bool SyncProperShadersPlugin(bool properShadersEnabled)
    {
        const std::string pluginsIniPath = g_modloaderDir + "\\.data\\plugins\\plugins.ini";
        if (GetFileAttributesA(pluginsIniPath.c_str()) == INVALID_FILE_ATTRIBUTES)
            return true; // No plugins.ini present

        std::vector<std::string> origLines;
        {
            std::ifstream in(pluginsIniPath);
            if (!in.is_open())
                return false;
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                origLines.push_back(line);
            }
        }

        std::vector<std::string> outLines;
        bool inPriority = false;
        bool foundPriority = false;
        bool wroteEntry = false;

        for (const auto& raw : origLines)
        {
            std::string t = Trim(raw);
            if (!t.empty() && t.front() == '[' && t.back() == ']')
            {
                if (inPriority && !properShadersEnabled && !wroteEntry)
                {
                    outLines.push_back("gta3.propershaders=0");
                    wroteEntry = true;
                }
                std::string secLower = ToLower(Trim(t.substr(1, t.size() - 2)));
                inPriority = (secLower == "priority");
                if (inPriority) foundPriority = true;
                outLines.push_back(raw);
                continue;
            }

            if (inPriority && !t.empty() && t[0] != ';' && t[0] != '#')
            {
                size_t eq = t.find('=');
                if (eq != std::string::npos)
                {
                    std::string k = ToLower(Trim(t.substr(0, eq)));
                    if (k == "gta3.propershaders")
                    {
                        if (!properShadersEnabled && !wroteEntry)
                        {
                            outLines.push_back("gta3.propershaders=0");
                            wroteEntry = true;
                        }
                        continue; // Skip old line (or remove when re-enabled)
                    }
                }
            }

            outLines.push_back(raw);
        }

        if (!properShadersEnabled && !wroteEntry)
        {
            if (!foundPriority)
            {
                if (!outLines.empty() && !outLines.back().empty())
                    outLines.push_back("");
                outLines.push_back("[Priority]");
            }
            outLines.push_back("gta3.propershaders=0");
        }

        std::ofstream out(pluginsIniPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return false;
        for (const auto& l : outLines)
            out << l << "\r\n";
        return out.good();
    }
}

void ModLoaderConfig::Initialize()
{
    DetectPaths();
    Refresh(true);
}

void ModLoaderConfig::Refresh(bool captureInitial)
{
    g_entries.clear();
    if (!g_modloaderFound)
        return;

    std::unordered_set<std::string> ignored;
    g_activeProfile = ReadActiveProfileAndIgnores(ignored);

    WIN32_FIND_DATAA fd{};
    HANDLE hFind = FindFirstFileA((g_modloaderDir + "\\*").c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE)
        return;

    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        if (fd.cFileName[0] == '.' && (fd.cFileName[1] == '\0' || (fd.cFileName[1] == '.' && fd.cFileName[2] == '\0')))
            continue;

        std::string folderName(fd.cFileName);
        std::string lowerName = ToLower(folderName);
        if (ShouldSkipFolder(lowerName))
            continue;

        ManagedModEntry e;
        e.folderName = folderName;
        e.lowerName = lowerName;
        e.hasAsi = FolderContainsBinary(g_modloaderDir + "\\" + folderName, 2);
        e.enabled = (ignored.find(lowerName) == ignored.end());

        if (captureInitial || g_initialState.find(lowerName) == g_initialState.end())
            g_initialState[lowerName] = e.enabled;

        e.initialEnabled = g_initialState[lowerName];
        g_entries.push_back(std::move(e));
    } while (FindNextFileA(hFind, &fd));

    FindClose(hFind);

    // Sort: ASI/Graphics mods first (Proper Shaders pinned at top), then pure asset mods alphabetically
    std::sort(g_entries.begin(), g_entries.end(), [](const ManagedModEntry& a, const ManagedModEntry& b) {
        if (a.hasAsi != b.hasAsi)
            return a.hasAsi > b.hasAsi;
        const bool aPs = (a.lowerName.find("proper shaders") != std::string::npos);
        const bool bPs = (b.lowerName.find("proper shaders") != std::string::npos);
        if (aPs != bPs)
            return aPs > bPs;
        return a.lowerName < b.lowerName;
    });
}

bool ModLoaderConfig::IsModLoaderAvailable() { return g_modloaderFound; }
const std::string& ModLoaderConfig::GetModLoaderIniPath() { return g_modloaderIniPath; }
const std::string& ModLoaderConfig::GetActiveProfile() { return g_activeProfile; }
std::vector<ManagedModEntry>& ModLoaderConfig::GetEntries() { return g_entries; }

bool ModLoaderConfig::ToggleMod(size_t index)
{
    if (index >= g_entries.size())
        return false;
    g_entries[index].enabled = !g_entries[index].enabled;
    return SaveIgnoreList();
}

bool ModLoaderConfig::EnableAllMods()
{
    for (auto& e : g_entries)
        e.enabled = true;
    return SaveIgnoreList();
}

bool ModLoaderConfig::HasPendingRestartChanges()
{
    return GetPendingRestartCount() > 0;
}

int ModLoaderConfig::GetPendingRestartCount()
{
    int count = 0;
    for (const auto& e : g_entries)
    {
        if (e.enabled != e.initialEnabled)
            ++count;
    }
    return count;
}

bool ModLoaderConfig::SaveIgnoreList()
{
    if (!g_modloaderFound)
        return false;

    std::unordered_set<std::string> managedSet;
    std::vector<std::string> disabledManaged;
    for (const auto& e : g_entries)
    {
        managedSet.insert(e.lowerName);
        if (!e.enabled)
            disabledManaged.push_back(e.lowerName);
    }

    const std::string targetSecHeader = "[Profiles." + g_activeProfile + ".IgnoreMods]";
    const std::string targetSecLower  = ToLower("Profiles." + g_activeProfile + ".IgnoreMods");

    std::vector<std::string> origLines;
    {
        std::ifstream in(g_modloaderIniPath);
        if (in.is_open())
        {
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                origLines.push_back(line);
            }
        }
    }

    std::vector<std::string> outLines;
    bool foundSection = false;
    bool inTargetSec = false;
    std::vector<std::string> preservedForeignEntries;

    auto flushTargetEntries = [&]() {
        for (const auto& f : preservedForeignEntries)
            outLines.push_back(f);
        for (const auto& d : disabledManaged)
            outLines.push_back(d);
        preservedForeignEntries.clear();
    };

    for (const auto& raw : origLines)
    {
        std::string t = Trim(raw);
        if (!t.empty() && t.front() == '[' && t.back() == ']')
        {
            if (inTargetSec)
            {
                flushTargetEntries();
                outLines.push_back("");
                inTargetSec = false;
            }
            std::string secLower = ToLower(Trim(t.substr(1, t.size() - 2)));
            if (secLower == targetSecLower)
            {
                foundSection = true;
                inTargetSec = true;
                outLines.push_back(raw);
                continue;
            }
        }

        if (inTargetSec)
        {
            if (t.empty())
                continue;
            if (t[0] == ';' || t[0] == '#')
            {
                preservedForeignEntries.push_back(raw);
                continue;
            }
            std::string itemLower = ToLower(t);
            if (managedSet.find(itemLower) == managedSet.end())
            {
                preservedForeignEntries.push_back(raw);
            }
            continue;
        }

        outLines.push_back(raw);
    }

    if (inTargetSec)
    {
        flushTargetEntries();
    }
    else if (!foundSection)
    {
        if (!outLines.empty() && !outLines.back().empty())
            outLines.push_back("");
        outLines.push_back(targetSecHeader);
        outLines.push_back("_ignore");
        for (const auto& d : disabledManaged)
            outLines.push_back(d);
    }

    const std::string tmpPath = g_modloaderIniPath + ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return false;
        for (size_t i = 0; i < outLines.size(); ++i)
        {
            out << outLines[i] << "\r\n";
        }
        out.flush();
        if (!out.good())
            return false;
    }

    if (!MoveFileExA(tmpPath.c_str(), g_modloaderIniPath.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        // Fallback direct write
        std::ofstream out(g_modloaderIniPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return false;
        for (const auto& l : outLines)
            out << l << "\r\n";
        DeleteFileA(tmpPath.c_str());
    }

    // Keep ModLoader's gta3.propershaders.dll plugin in sync with the Proper Shaders folder toggle
    for (const auto& e : g_entries)
    {
        if (e.lowerName.find("proper shaders") != std::string::npos ||
            e.lowerName.find("propershaders") != std::string::npos)
        {
            SyncProperShadersPlugin(e.enabled);
            break;
        }
    }

    return true;
}
