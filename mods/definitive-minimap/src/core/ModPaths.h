#pragma once

#include <string>

namespace ModPaths
{
    std::string GetPluginDirectory();
    std::string GetGameDirectory();
    std::string GetModDataDirectory();
    std::string GetShaderDirectory();

    bool BuildModPath(char* out, size_t cap, const char* relativePath);
    bool BuildShaderPath(char* out, size_t cap, const char* fileName);
}
