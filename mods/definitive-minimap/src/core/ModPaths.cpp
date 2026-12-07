#include "pch.h"
#include "ModPaths.h"

#include <Windows.h>
#include <cstring>

namespace
{
    std::string GetModuleDirectory()
    {
        char path[MAX_PATH]{};
        HMODULE module = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCSTR>(&GetModuleDirectory), &module))
            return {};

        GetModuleFileNameA(module, path, MAX_PATH);
        std::string full(path);
        const auto slash = full.find_last_of("\\/");
        if (slash == std::string::npos)
            return {};
        return full.substr(0, slash + 1);
    }

    std::string GetExeDirectory()
    {
        char path[MAX_PATH]{};
        GetModuleFileNameA(NULL, path, MAX_PATH);
        std::string full(path);
        const auto slash = full.find_last_of("\\/");
        if (slash == std::string::npos)
            return {};
        return full.substr(0, slash + 1);
    }

    bool DirectoryExists(const std::string& path)
    {
        DWORD attr = GetFileAttributesA(path.c_str());
        return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
    }

    bool JoinPath(char* out, size_t cap, const std::string& base, const char* relative)
    {
        if (!out || cap == 0 || !relative)
            return false;
        const int written = sprintf_s(out, cap, "%s%s", base.c_str(), relative);
        return written > 0;
    }
}

namespace ModPaths
{
    std::string GetPluginDirectory()
    {
        return GetModuleDirectory();
    }

    std::string GetGameDirectory()
    {
        return GetExeDirectory();
    }

    std::string GetModDataDirectory()
    {
        // 0. Directly in plugin directory itself (e.g. modloader\ASI mods (by moduri.ro)\DefinitiveMinimap\)
        std::string direct = GetPluginDirectory();
        if (DirectoryExists(direct + "shaders") || 
            GetFileAttributesA((direct + "map.txd").c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            return direct;
        }

        // 1. DefinitiveMinimap in plugin directory (e.g. modloader folder or game root)
        std::string path = GetPluginDirectory() + "DefinitiveMinimap\\";
        if (DirectoryExists(path))
            return path;

        // 2. DefinitiveMinimap in game root directory (e.g. <GTA SA>\DefinitiveMinimap\)
        path = GetGameDirectory() + "DefinitiveMinimap\\";
        if (DirectoryExists(path))
            return path;

        // 3. Fallback to The-Definitive-UI.SA in plugin directory
        path = GetPluginDirectory() + "The-Definitive-UI.SA\\";
        if (DirectoryExists(path))
            return path;

        // 4. Fallback to The-Definitive-UI.SA in game root directory
        path = GetGameDirectory() + "The-Definitive-UI.SA\\";
        if (DirectoryExists(path))
            return path;

        std::string def = GetGameDirectory() + "DefinitiveMinimap\\";
        if (!def.empty())
            return def;

        return GetPluginDirectory() + "DefinitiveMinimap\\";
    }

    std::string GetShaderDirectory()
    {
        return GetModDataDirectory() + "shaders\\";
    }

    bool BuildModPath(char* out, size_t cap, const char* relativePath)
    {
        return JoinPath(out, cap, GetModDataDirectory(), relativePath);
    }

    bool BuildShaderPath(char* out, size_t cap, const char* fileName)
    {
        return JoinPath(out, cap, GetShaderDirectory(), fileName);
    }
}
