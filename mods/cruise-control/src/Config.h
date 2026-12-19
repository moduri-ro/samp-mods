#pragma once
#include <windows.h>
namespace Cruise {
struct Config {
    bool enabled=true,full=false,autoW=false,background=true;
    int key=VK_OEM_PLUS,minimum=5;
    bool indicator=true;
};
inline Config g_cfg;
void Cancel();
void Save();
inline void ResetDefaults(){g_cfg=Config{};}
inline bool Allowed(int k){
    return (k>='A' && k<='Z' && !strchr("WASDFT",k)) ||
        (k>=VK_NUMPAD0 && k<=VK_DIVIDE) || k==VK_OEM_PLUS || k==VK_OEM_MINUS ||
        (k>=VK_F1 && k<=VK_F12) || (k>='0' && k<='9');
}
}
