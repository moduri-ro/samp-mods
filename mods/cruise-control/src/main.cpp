#include "plugin.h"
#include "CPad.h"
#include "CVehicle.h"
#include "CPlayerPed.h"
#include "CMenuManager.h"
#include "common.h"
#include <safetyhook.hpp>
#include "Config.h"
#include "SettingsMenu.h"
#include "SampUtils.h"
#include "DrawUtils.h"
#include "Control.h"
namespace SettingsMenu {bool NeedsRender();}
namespace Cruise {
static std::wstring path;
static void profile(bool write){
    auto field=[&](const wchar_t* name,auto& value){
        if(write) WritePrivateProfileStringW(L"Cruise",name,std::to_wstring(int(value)).c_str(),path.c_str());
        else {int v=GetPrivateProfileIntW(L"Cruise",name,int(value),path.c_str());
            if constexpr(sizeof(value)==1) value=v!=0; else value=v;}
    };
    auto& c=g_cfg;
    field(L"Enabled",c.enabled); field(L"HoldThrottle",c.full); field(L"AutoW",c.autoW);
    field(L"Background",c.background); field(L"Key",c.key); field(L"Minimum",c.minimum);
    field(L"Indicator",c.indicator);
    if(!Allowed(c.key)) c.key=VK_OEM_PLUS;
    if(c.minimum<5||c.minimum>100)c.minimum=5;
}
void Save(){profile(true);}
static SafetyHookInline gasHook,walkHook;
static CVehicle* car;
static CPed* runner;
static DWORD stamp,start;
static Watch watch;
static short throttle;
static int target;
static float health;
static SpeedHold hold;
static CVehicle* armed;
static bool requestRun;
void Cancel(){
    car=nullptr; runner=nullptr; throttle=0; armed=nullptr; requestRun=false;
}
static bool focus(){
    DWORD pid=0; GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    return pid==GetCurrentProcessId();
}
static short __fastcall gas(CPad* p,void*){
    short raw=gasHook.thiscall<short>(p);
    if(car && throttle>raw && p==CPad::GetPad(0) && !p->DisablePlayerControls &&
       GetTickCount()-stamp<250 && !p->GetBrake() && !p->GetHandBrake()) return throttle;
    return raw;
}
static short __fastcall walk(CPad* p,void*){
    short raw=walkHook.thiscall<short>(p);
    if(runner && !raw && p==CPad::GetPad(0) && !p->DisablePlayerControls &&
       GetTickCount()-stamp<250 && focus())return -128;
    return raw;
}
static void __cdecl menu(const char*){SettingsMenu::Toggle();}
static void __cdecl run(const char*){
    bool stop=runner||requestRun;
    Cancel(); requestRun=!stop && focus();
}
static void registerCommands(){
    static bool menuOk=false,runOk=false;
    static DWORD last;
    if((menuOk&&runOk)||GetTickCount()-last<1000)return;
    last=GetTickCount();
    if(!SampUtils::IsSampAvailable())return;
    if(!menuOk)menuOk=SampUtils::RegisterChatCommand("cruisemod",menu);
    if(!runOk)runOk=SampUtils::RegisterChatCommand("run",run);
}
static bool down(int key){return GetAsyncKeyState(key)<0;}
static void tick(){
    registerCommands();
    DWORD now=GetTickCount();
    bool fg=focus();
    static bool prevKey,prevW,prevFocus;
    static DWORD focusChanged;
    if(fg!=prevFocus)focusChanged=now;
    // Windows shows the desktop cursor during task switching and briefly on return.
    bool switching=car&&g_cfg.background&&(!fg||down(VK_MENU)||now-focusChanged<400);
    bool key=fg&&down(g_cfg.key),w=fg&&down('W');
    bool pressed=key&&!prevKey&&prevFocus, released=prevW&&!w&&prevFocus&&fg;
    bool tap=w&&!prevW&&prevFocus;
    if(fg && (down(VK_MENU)||down(VK_CONTROL))){
        armed=nullptr; tap=pressed=released=false;
    }
    prevKey=key; prevW=w; prevFocus=fg;
    static ChatGuard guard;
    if(!car&&!runner&&!requestRun&&!pressed&&!armed&&!(tap&&g_cfg.autoW)){
        guard={};
        return;
    }
    bool chat=false;
    bool input=SampUtils::IsInputActive(&chat);

    const unsigned stopKeys=fg ? (unsigned(down(VK_ESCAPE))|down('F')<<1|down(VK_RETURN)<<2|
                                  down(VK_SPACE)<<3|down('S')<<4) : 0;
    bool typing=guard.update(chat,stopKeys);
    if(typing){
        armed=nullptr;
        tap=pressed=released=false;
        if(!car && (chat || !requestRun))return Cancel();
    }
    CPad* p=CPad::GetPad(0);
    CPed* ped=FindPlayerPed(-1);
    if(!g_cfg.enabled||!ped||ped->m_fHealth<=0||!p||p->DisablePlayerControls||
       FrontEndMenuManager.m_bMenuActive||SettingsMenu::IsOpen()||
       (!fg&&(!car||!g_cfg.background))||((runner||car)&&now-stamp>=(switching?1500u:250u))||
       (input&&!chat)||(!switching&&!typing&&(SampUtils::IsSampCursorActive()||SampUtils::IsScoreboardOpen()))||
       (stopKeys & ~guard.held))
        return Cancel();
    stamp=now;
    auto* v=FindPlayerVehicle(-1,false);
    if(runner||requestRun){
        if(!walkHook||v||ped->bInVehicle||!fg||pressed||w||down('A')||down('D')||
           down(VK_LBUTTON)||down(VK_RBUTTON)||down(VK_SHIFT)||down('C')||
           p->GetPedWalkLeftRight()||walkHook.thiscall<short>(p))return Cancel();
        auto pos=ped->GetPosition();
        if(requestRun){
            requestRun=false; runner=ped; start=now; watch={now,pos.x,pos.y,0};
        }
        if(ped!=runner||now-start>=30000||watch.blocked(now,pos.x,pos.y,0,true))Cancel();
        return;
    }
    if(!gasHook||!v||!v->m_matrix||v->m_pDriver!=ped||!v->bEngineOn||
       v->m_fHealth<=250||v->GetUp().z<.45f||p->GetBrake()||p->GetHandBrake()||
       (car&&car!=v)||(armed&&armed!=v))return Cancel();
    int type=v->GetVehicleAppearance();
    if(type!=VEHICLE_APPEARANCE_AUTOMOBILE&&type!=VEHICLE_APPEARANCE_BIKE)return Cancel();
    auto f=v->GetForward(), vel=v->m_vecMoveSpeed;
    // Match Speedometer / Bugged GetPlayerSpeed(playerid, 0) horizontal km/h while rejecting reverse.
    float horiz=sqrtf(vel.x*vel.x+vel.y*vel.y);
    float fwd=f.x*vel.x+f.y*vel.y;
    float speed=(fwd<0.f?-horiz:horiz)*100.f*1.6f;
    auto pos=v->GetPosition();
    const auto action=inputAction(car!=nullptr,armed!=nullptr,g_cfg.autoW,pressed,tap,released);
    if(action==Action::Cancel)return Cancel();
    if(action==Action::Arm){
        // Give the pedal back to the driver and capture the new speed on release.
        Cancel();
        armed=v;
        return;
    }
    if(!car){
        if(action!=Action::Engage)return;
        armed=nullptr;
        if(speed<g_cfg.minimum){
            if(pressed && g_cfg.indicator)SettingsMenu::ShowToast("Below minimum speed");
            return;
        }
        car=v; target=lockSpeed(speed); hold={65.f,now}; health=v->m_fHealth; armed=nullptr;
        watch={now,pos.x,pos.y,speed};
    }
    if(speed<2.5f||v->m_fHealth<health-.1f||watch.blocked(now,pos.x,pos.y,speed,false)||
       (v->m_pDamageEntity&&v->m_fDamageIntensity>1.f&&
        fabsf(v->m_vecLastCollisionImpactVelocity.z)<.65f))return Cancel();
    health=v->m_fHealth;
    throttle=hold.update(target,speed,g_cfg.full,now);
}
static void render(){
    bool show=g_cfg.indicator&&(car||runner);
    if(!show&&!SettingsMenu::NeedsRender())return;
    auto* d=*reinterpret_cast<IDirect3DDevice9**>(0xC97C28);
    if(!d||FAILED(d->TestCooperativeLevel()))return;
    IDirect3DStateBlock9* state=nullptr;
    if(FAILED(d->CreateStateBlock(D3DSBT_ALL,&state)))return;
    if(SUCCEEDED(state->Capture())){
        DrawUtils::Setup2DRenderState(d);
        if(SettingsMenu::IsOpen())SettingsMenu::Render(d);
        else if(show){
            char label[48]; sprintf_s(label,"CRUISE  %d KM/H",target);
            SettingsMenu::Indicator(d,runner?"AUTO RUN":g_cfg.full?"HOLD W":label);
        }else SettingsMenu::RenderToastOnly(d);
        state->Apply(); DrawUtils::InvalidateRwCache();
    }
    state->Release();
}
static struct Init {
    Init(){
        plugin::Events::initRwEvent+=[]{
            HMODULE mod=nullptr; wchar_t buf[MAX_PATH]={};
            GetModuleHandleExW(6,reinterpret_cast<LPCWSTR>(&g_cfg),&mod);
            if(!mod||GetModuleFileNameW(mod,buf,MAX_PATH)>=MAX_PATH)return;
            path=buf; path=path.substr(0,path.rfind(L'.'))+L".ini"; profile(false);
            gasHook=safetyhook::create_inline((void*)0x5403F0,gas);
            walkHook=safetyhook::create_inline((void*)0x53FD30,walk);
        };
        plugin::Events::processScriptsEvent+=tick;
        plugin::Events::drawAfterFadeEvent+=render;
        plugin::Events::d3dLostEvent+=SettingsMenu::OnLostDevice;
        plugin::Events::d3dResetEvent+=SettingsMenu::OnResetDevice;
        plugin::Events::shutdownRwEvent+=[]{Cancel();SettingsMenu::OnLostDevice();};
    }
} init;
}

extern "C" __declspec(dllexport) int __cdecl Cruise_Key(){
    return Cruise::g_cfg.key;
}
