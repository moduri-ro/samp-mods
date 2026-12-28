#define NOMINMAX
#include "plugin.h"
#include "CMenuManager.h"
#include "CPad.h"
#include "../../enhanced-grass/src/SampUtils.h"
#include "../../../shared/ModuriNav.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <safetyhook.hpp>
#include <ctime>
#include <commctrl.h>
#pragma comment(lib,"comctl32.lib")
#include "Scrollback.h"
#include <shlobj.h>
#include "Options.h"
#include "Links.h"
#include <shellapi.h>
#pragma comment(lib,"shell32.lib")

namespace {
namespace nav=ModuriNav;
using namespace channels;
constexpr const char* names[]={"SMS / PM","Faction  /f /r /d","Walkie Talkie  /wt","Ads  /ad + NR trade","Whisper  /w","Live / News","Admin  /a","Announcements  /anno","Clan  /c","Marry  /y","Keywords","Helper  /e","Newbie  /n"};
static_assert(Keywords::count==composerOptions::channelCount);
static_assert(std::size(names)==composerOptions::channelCount);
constexpr const char* faces[]={"Inter","Arial","Segoe UI","Tahoma","Classic","Calibri","Verdana","Trebuchet MS","Consolas","Georgia","Cambria","Corbel","Candara"};
constexpr int fontCount=int(std::size(faces));
bool fontOpen=false,chatEnabled=true,saveLogs=true,resumeWithoutLogging=false,combineStaff=false;
constexpr DWORD ink=0xfffafafd, muted=0xffc7cad4;
int pageLines=15,tabScale=110;
int messageAnimation=0,scrollbarMode=0;
float composerScale=1;
bool reopen=false,moreSettings=false;
int factionCommand=0,staffCommand=0;
constexpr const char* factionList[]={"/f ","/r "};
constexpr const char* staffList[]={"/a ","/e "};
bool channelVisible(int id){return !combineStaff || id!=Keywords::helperIndex+1;}
const char* channelDesc(int i){return i==Keywords::staffIndex && combineStaff?"Staff  /a /e":names[i];}
void syncPrefixes(){
    composerOptions::prefixes[2]=factionList[factionCommand];
    composerOptions::prefixes[7]=combineStaff?staffList[staffCommand]:"/a ";
    composerOptions::prefixes[12]="/e ";
}
int mask=15,face=1,selected=0,textSize=17;
int visibleMask(){return combineStaff?(mask&~(1<<Keywords::helperIndex)):mask;}
void applyStaffMode();
bool emoji=true,showCopyColor=true,showInsert=true;
unsigned iconMask=defaultIcons;
composerOptions::PendingCommand pendingVerb;
bool guide=false,settings=false,picker=false,down=false,escape=false;
bool arranging=false;
composerOptions::OrderScroll orderScroll;
int orderWheel=0;
std::string tabNames[Keywords::count];
const char* title(int i);
int movedTab=0;
std::string ini;
ID3DXFont *windowTitle=nullptr,*groupFont=nullptr,*ui=nullptr,*caption=nullptr,*body=nullptr,*chip=nullptr,*regular=nullptr,*tiny=nullptr,*bold=nullptr,*hint=nullptr;
IDirect3DStateBlock9* state=nullptr;
int pixels=0,loaded=-1;
float u,mx,my,menuY=0,windowScale=1;
bool click;
IDirect3DDevice9* dev;
DWORD refreshed=0;
History snapshot{};

uintptr_t owner=0;

namespace keywordEditor {extern int channel;void loadRules();void open(int);}
void load() {
    char path[MAX_PATH]{};
    if(!GetModuleFileNameA(nav::GetSelfModule(),path,MAX_PATH)) return;
    ini=path;
    ini=ini.substr(0,ini.find_last_of("\\/")+1)+"Chat.ini";
    chatEnabled=GetPrivateProfileIntA("Chat","Enabled",1,ini.c_str())!=0;
    std::vector<char> domains(32768);
    GetPrivateProfileStringA("Chat","IgnoredDomains","",domains.data(),DWORD(domains.size()),ini.c_str());
    links::ignored.load(domains.data());
    resumeWithoutLogging=!chatEnabled;
    saveLogs=GetPrivateProfileIntA("Chat","SaveLogs",1,ini.c_str())!=0;
    char history[4096]{};
    GetPrivateProfileStringA("Suggestions","Usage","",history,sizeof history,ini.c_str());
    composerOptions::usage.load(history);
    char orderText[128]{};
    GetPrivateProfileStringA("Chat","TabOrder","",orderText,sizeof orderText,ini.c_str());
    composerOptions::order.load(orderText);
    keywordEditor::loadRules();
    emoji=GetPrivateProfileIntA("Chat","Emoji",1,ini.c_str())!=0;
    iconMask=GetPrivateProfileIntA("Chat","MessageIcons",defaultIcons,ini.c_str())&allIcons;
    showCopyColor=GetPrivateProfileIntA("Chat","CopyColor",1,ini.c_str())!=0;
    showInsert=GetPrivateProfileIntA("Chat","InsertIntoChat",1,ini.c_str())!=0;
    pageLines=std::clamp(int(GetPrivateProfileIntA("Chat","Lines",15,ini.c_str())),composerOptions::minLines,composerOptions::maxLines);
    tabScale=std::clamp(int(GetPrivateProfileIntA("Chat","TabScale",110,ini.c_str())),90,130);
    messageAnimation=std::clamp(int(GetPrivateProfileIntA("Chat","MessageAnimation",0,ini.c_str())),0,4);
    scrollbarMode=std::clamp(int(GetPrivateProfileIntA("Chat","Scrollbar",0,ini.c_str())),0,2);
    mask=GetPrivateProfileIntA("Chat","Channels",15,ini.c_str())&((1<<composerOptions::channelCount)-1);
    combineStaff=GetPrivateProfileIntA("Chat","CombineStaff",0,ini.c_str())!=0;
    factionCommand=GetPrivateProfileIntA("Chat","FactionCommand",0,ini.c_str())==1;
    staffCommand=GetPrivateProfileIntA("Chat","StaffCommand",0,ini.c_str())&1;
    applyStaffMode();
    syncPrefixes();
    face=std::clamp(int(GetPrivateProfileIntA("Chat","Font",1,ini.c_str())),0,fontCount-1);
    textSize=std::clamp(int(GetPrivateProfileIntA("Chat","TextSize",17,ini.c_str())),composerOptions::minText,composerOptions::maxText);
}
void save() {
    WritePrivateProfileStringA("Chat","IgnoredDomains",links::ignored.encode().c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","Enabled",chatEnabled?"1":"0",ini.c_str());
    WritePrivateProfileStringA("Chat","SaveLogs",saveLogs?"1":"0",ini.c_str());
    WritePrivateProfileStringA("Chat","Emoji",emoji?"1":"0",ini.c_str());
    WritePrivateProfileStringA("Chat","MessageIcons",std::to_string(iconMask).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","CopyColor",showCopyColor?"1":"0",ini.c_str());
    WritePrivateProfileStringA("Chat","InsertIntoChat",showInsert?"1":"0",ini.c_str());
    syncPrefixes();
    WritePrivateProfileStringA("Chat","CombineStaff",combineStaff?"1":"0",ini.c_str());
    WritePrivateProfileStringA("Chat","FactionCommand",std::to_string(factionCommand).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","StaffCommand",std::to_string(staffCommand).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","Lines",std::to_string(pageLines).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","TabScale",std::to_string(tabScale).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","MessageAnimation",std::to_string(messageAnimation).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","Scrollbar",std::to_string(scrollbarMode).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","Channels",std::to_string(mask).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","TabOrder",composerOptions::order.encode().c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","Font",std::to_string(face).c_str(),ini.c_str());
    WritePrivateProfileStringA("Chat","TextSize",std::to_string(textSize).c_str(),ini.c_str());
    if(!(visibleMask()&selected)) selected=0;
}
bool compatible() {
    return !GetModuleHandleA("_chat.asi") && SampUtils::GetSampVersion()!=SampVersion::Unknown;
}
bool dirty=true;
#include "SessionLog.h"
void applyStaffMode(){
    scrollback.combineStaff=combineStaff;
    scrollback.refilter();
    dirty=true;
}
#include "Native.h"
#include "SizeCommands.h"
#include "History.h"
#include "Draft.h"
// Only record transitions. Never include player names, messages or drafts.
void menuEvent(const char* reason) {
    if(ini.empty()) return;
    if(auto f=fopen((ini.substr(0,ini.size()-3)+"log").c_str(),"a")){
        SYSTEMTIME t{};GetLocalTime(&t);
        fprintf(f,"%02d:%02d:%02d menu %s (order=%d editor=%d font=%d)\n",
            t.wHour,t.wMinute,t.wSecond,reason,int(arranging),keywordEditor::channel,int(fontOpen));
        fclose(f);
    }
}
void holdCamera() {
    // The edit box already owns SA-MP cursor mode while the gear is open.
    if(settings) SampUtils::ToggleCursor(true);
    else if(!picker || !current.typing) return;
    auto& mouse=CPad::NewMouseControllerState;
    mouse.x=mouse.y=mouse.z=0.f;
    mouse.lmb=mouse.rmb=0;
    CPad::ClearMouseHistory();
}
void closeMenu() {
    if(!settings) return;
    menuEvent("close");
    CPad::ClearMouseHistory();
    keywordEditor::open(-1);
    arranging=fontOpen=guide=settings=false;
    orderScroll={};orderWheel=0;
    nav::NotifyMenuClosed();
    SampUtils::ToggleCursor(false);
}
void openMenu(float,float) {
    if(!compatible()) return;
    nav::CloseAnyOpenMenu();
    settings=true;
    menuEvent("open");
    down=true;
    SampUtils::ToggleCursor(true);
}
bool isOpen(){return settings;}
void __cdecl settingsCommand(const char*) {
    if(settings || nav::IsAnyMenuOpen()){
        closeMenu();
        nav::CloseAnyOpenMenu();
        return;
    }
    if(auto manager=GetModuleHandleA("ModManager.asi")){
        using OpenFn=void(__cdecl*)(float,float);
        if(auto resume=reinterpret_cast<OpenFn>(nav::ResumeEntry(manager))){
            resume(-1.f,-1.f);
            return;
        }
    }
    openMenu(0,0);
}
void registerSettingsCommands(){
    static bool registered=false;
    if(registered) return;
    // The hub owns these aliases when installed. Queue only once per process.
    if(!GetModuleHandleA("ModManager.asi")){
        Native native{};
        if(!captureNative(native)) return;
        SampUtils::RegisterChatCommand("mods",settingsCommand);
        SampUtils::RegisterChatCommand("moduri",settingsCommand);
    }
    registered=true;
}
void release() {
    drewChat=drewEdit=false;
    atlas.clear();
    draft.clear();
    nav::detail::ClearFontAtlases();
    for(auto** f:{&windowTitle,&groupFont,&ui,&caption,&body,&chip,&regular,&tiny,&bold,&hint}) if(*f){(*f)->Release(); *f=nullptr;}
    if(state){state->Release();state=nullptr;}
}
bool prepare() {
    const int size=std::clamp(int(textSize*u+.5f),8,80);
    static float scale=0,previousUI=0,previousWindow=0;
    if(pixels!=size || loaded!=face || scale!=u || previousUI!=composerScale || previousWindow!=windowScale) release();
    previousWindow=windowScale;
    previousUI=composerScale;
    scale=u;
    pixels=size; loaded=face;
    if(!state && FAILED(dev->CreateStateBlock(D3DSBT_ALL,&state))) return false;
    if(FAILED(state->Capture())) return false;
    ModuriFont::EnsureInterLoaded();
    auto font=[](ID3DXFont*& f,int h,const char* name,int weight) {
        if(!f) D3DXCreateFontA(dev,h,0,weight,1,FALSE,DEFAULT_CHARSET,OUT_TT_PRECIS,
            ANTIALIASED_QUALITY,DEFAULT_PITCH,name,&f);
    };
    font(windowTitle,-int(nav::HeadingFont*windowScale+.5f),"Inter",FW_SEMIBOLD);
    font(groupFont,-int(21*windowScale+.5f),"Inter",FW_SEMIBOLD);
    font(ui,-int(nav::MainFont*windowScale+.5f),"Inter",FW_NORMAL);
    font(caption,-int(nav::CaptionFont*windowScale+.5f),"Inter",FW_NORMAL);
    font(body,-size,face==4?"Arial":faces[face],FW_BOLD);
    float sampleScale=composerScale*(composerScale<=1.85f?2:1);
    font(chip,-int(12.5f*sampleScale+.5f),"Arial",FW_BOLD);
    font(regular,-int(14*sampleScale+.5f),"Arial",FW_NORMAL);
    font(tiny,-int(12.5f*sampleScale+.5f),"Arial",FW_NORMAL);
    font(bold,-int(14*sampleScale+.5f),"Arial",FW_BOLD);

    font(hint,-int(15*sampleScale+.5f),"Arial",FW_NORMAL);
    return true;
}
bool hit(float x,float y,float w,float h){return mx>=x && mx<x+w && my>=y && my<y+h;}
void box(float x,float y,float w,float h,DWORD c){nav::detail::FillRect(dev,x*u,(y+menuY)*u,w*u,h*u,c);}
void label(ID3DXFont* f,const char* s,float x,float y,float w,float h,DWORD col,bool center=false) {
    y+=menuY;
    RECT r{LONG(x*u),LONG(y*u),LONG((x+w)*u),LONG((y+h)*u)};
    nav::Text(f,nullptr,s,-1,&r,DT_SINGLELINE|DT_VCENTER|(center?DT_CENTER:DT_LEFT),col);
}
bool button(const char* s,float x,float y,float w,bool active=false) {
    bool over=hit(x,y,w,30);
    box(x,y,w,30,over?0xf1393b49:active?0xf3262530:0xe2191a22);
    if(active) box(x,y+28,w,2,nav::Accent);
    label(caption,s,x,y,w,30,active||over?ink:muted,true);
    return over && click;
}
const char* tr(const char* en,const char* ro){return nav::Romanian()?ro:en;}
#include "KeywordEditor.h"
void tabOrderMenu(float x,float w){
    const auto order=composerOptions::order;
    const int active=visibleMask();
    auto& scroll=orderScroll;
    int total=0;
    for(int id=1;id<=composerOptions::channelCount;++id)if(channelVisible(id))++total;
    scroll.layout(total);
    if(scroll.limit){
        bool over=hit(x,scroll.top,w,scroll.height);
        if(over){
            nav::Find::save(L"Moduri.Menu.OverList.1",1u);
            scroll.wheel(orderWheel);
        }else scroll.partial=0;
        float track=x+w-16;
        bool hover=hit(track,scroll.top,16,scroll.height);
        if(!(GetAsyncKeyState(VK_LBUTTON)&0x8000))scroll.grip=-1;
        if(hover && click){
            float inside=my-scroll.position();
            scroll.grip=inside>=0 && inside<scroll.thumb()?inside:scroll.thumb()/2;
        }
        bool dragging=scroll.grip>=0;
        if(dragging){scroll.drag(my);click=false;}
        box(track+6,scroll.top,4,scroll.height,0x24ffffff);
        box(track+(hover||dragging?3.f:5.f),scroll.position(),hover||dragging?10.f:6.f,scroll.thumb(),
            dragging?nav::Accent:hover?ink:0xff858895);
        std::string range=std::to_string(scroll.first+1)+" - "+std::to_string(scroll.first+scroll.capacity)+" / "+std::to_string(total);
        label(caption,range.c_str(),x+w-118,870,118,30,muted,true);
        w-=20;
    }
    label(caption,tr("Move active tabs with the arrows. Chat stays first.",
        "Muta tab-urile active cu sagetile. Chat ramane primul."),x,134,w,30,muted);
    static std::vector<nav::detail::NavVertex2D> arrows;
    arrows.clear();
    int row=0,revealRow=-1;
    // Show enabled rows in the same order as the strip. One press moves one row.
    for(bool enabled:{true,false})for(int pos=1;pos<=composerOptions::channelCount;++pos){
        int id=order.ids[pos],bit=1<<(id-1);
        if(!channelVisible(id) || bool(active&bit)!=enabled)continue;
        int index=row++;
        if(index<scroll.first || index>=scroll.first+scroll.capacity)continue;
        float y=float(scroll.top+scroll.pitch*(index-scroll.first));
        if(id==movedTab){
            box(x,y,w,56,0x14ff505e);
            box(x,y,3,56,nav::Accent);
        }
        box(x,y+56,w,1,0x1affffff);
        label(ui,title(id),x+10,y+1,w-334,29,enabled?ink:muted);
        label(caption,channelDesc(id-1),x+10,y+29,w-334,24,muted);
        float right=x+w;
        if(button(enabled?"ON":"OFF",right-316,y+13,54,enabled)){
            if(!enabled && id==Keywords::keywordsIndex+1 && scrollback.keywords.rules[id-1].empty())
                keywordEditor::open(id-1);
            else {mask^=bit;save();}
            movedTab=0;return;
        }
        if(button(tr("Rename","Nume"),right-256,y+13,84)){
            keywordEditor::open(id-1);
            keywordEditor::renaming=true;
            keywordEditor::input=title(id);
            return;
        }
        if(button(tr("Filters","Filtre"),right-166,y+13,76)){
            keywordEditor::open(id-1);return;
        }
        for(int step:{-1,1}){
            float bx=right-(step<0?84:40);
            bool canMove=enabled && order.adjacent(pos,step,active);
            bool hover=canMove && hit(bx,y+9,40,38);
            if(canMove)box(bx,y+9,40,38,hover?0xff393b49:0xff22232c);
            nav::CategoryIcon(arrows,step<0?7:8,(bx+20)*u,(menuY+y+28)*u,u,
                              canMove?(hover?nav::Accent:ink):0xff41434d);
            if(hover && click && composerOptions::order.move(pos,step,active)){
                revealRow=index+step;
                movedTab=id;save();
            }
        }
    }
    if(revealRow>=0)scroll.reveal(revealRow);
    if(!arrows.empty()){
        nav::detail::BeginFlat(dev);
        dev->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(arrows.size()/3),arrows.data(),sizeof(arrows[0]));
    }
    if(button(tr("Reset order","Reseteaza ordinea"),x,870,194)){
        composerOptions::order.load({});movedTab=0;scroll={};save();
    }
}
void rounded(float,float,float,float,float,DWORD,int);
#include "ChatSettings.h"
#include "ChatWindow.h"
void menu(float width,float height,bool pressed) {
    if(!arranging)orderScroll={};
    float left=0,top=0;
    if(!chatWindow(width,height,pressed,left,top)) return;
    if(nav::Find::tab>=0){keywordEditor::open(-1);guide=arranging=fontOpen=false;}
    const bool home=!guide && keywordEditor::channel<0;
    const float w=home?544.f:452.f;
    float x=left+nav::ContentInset()+(900-nav::ContentInset()-w)/2;
    menuY=top+74;
    my-=menuY;
    if(home) chatSettings(x,w);
    else if(keywordEditor::channel>=0) keywordEditor::draw(x,w);
    else {
    label(ui,tr("Chat settings","Setari chat"),x,36,280,36,ink);
    if(button(guide?tr("Back","Inapoi"):tr("Controls","Comenzi"),x+w-132,39,132,guide)){guide=!guide;fontOpen=false;}
    if(guide){
        float y=96;
        auto shortcut=[&](const char* key,const char* en,const char* ro){
            if(key[0]!='/'){
                box(x,y,116,32,0xff353642);
                box(x+1,y+1,114,30,0xff191a22);
            }
            label(ui,key,x,y,116,32,key[0]=='/'?nav::Accent:ink,key[0]!='/');
            label(ui,tr(en,ro),x+130,y,322,32,ink);
            y+=49;
        };
        shortcut("T / F6","Open chat","Deschide chatul");
        shortcut("Tab","Complete or switch tabs","Completeaza sau schimba fila");
        shortcut(tr("Up / Down","Sus / Jos"),"Select a suggestion","Selecteaza o sugestie");
        shortcut("Enter","Send or accept selected command","Trimite sau accepta selectia");
        shortcut(tr("Right click","Click dreapta"),"Choose Copy chat text on a line","Alege Copiaza textul pe un rand");
        shortcut("Ctrl + V","Paste into chat","Lipeste in chat");
        shortcut("PgUp / PgDn","Scroll chat history","Deruleaza istoricul");
        shortcut("Esc","Dismiss menu or close input","Inchide meniul sau chatul");
        y+=20;
        shortcut("/fontsize","Text size (10-40)","Marime text (10-40)");
        shortcut("/pagesize","Chat lines (5-30)","Randuri chat (5-30)");
        shortcut("/timestamp","Toggle local time","Arata sau ascunde ora locala");
        shortcut("/mods","Open mod settings","Deschide setarile modurilor");
        shortcut("/c","Clan chat","Chatul clanului");
        shortcut("/f /r","Faction chat","Chatul factiunii");
        shortcut("/y","Marriage chat","Chat de cuplu");
        shortcut("/d","Department chat","Chatul departamentelor");
    }
    }
    my+=menuY;menuY=0;
    for(int i=0;i<16;++i) {
        box(mx,my+i,1+i*.7f,1.1f,0xff121217);
        if(i>2 && i<14) box(mx+1,my+i,i*.65f-1,1.1f,ink);
    }
}
#include "TabClicks.h"
#include "Composer.h"
#include "Context.h"
void draw() {
    tabClicks::resetFrame();
    drewChat=drewEdit=false;
    if(!compatible()) {sizeCommands::detach();closeMenu();return;}
    if(ini.empty()) load();
    registerSettingsCommands();
    if(!chatEnabled)sizeCommands::detach();
    if(!chatEnabled && !settings) return;
    HWND hwnd=*reinterpret_cast<HWND*>(0xC97C1C);
    const bool focused=hwnd && GetForegroundWindow()==hwnd;
    if(focused)tabClicks::pumpCopy(hwnd);
    if(atlas.dragging && (!focused || settings || FrontEndMenuManager.m_bMenuActive ||
                         !(GetAsyncKeyState(VK_LBUTTON)&0x8000)))tabClicks::stopDrag();
    // Esc must still work when a history snapshot or the D3D preview fails.
    if(FrontEndMenuManager.m_bMenuActive){if(focused) closeMenu();return;}
    bool esc=settings && focused && (GetAsyncKeyState(VK_ESCAPE)&0x8000)!=0;
    if(esc && !escape){
        if(keywordEditor::channel>=0) keywordEditor::open(-1);
        else if(arranging) arranging=false;
        else if(guide) guide=false;
        else if(fontOpen) fontOpen=false;
        else closeMenu();
        escape=true;
        return;
    }
    escape=esc;
    {
        Native next{};
        bool validCapture=captureNative(next);
        if(!validCapture){
            if(!settings){traceDisplay("native unavailable",focused);return;}
            next={};
        }
        if(validCapture && !pendingVerb.name.empty() && pendingVerb.finish(next.typing,GetTickCount())){
            if(!WritePrivateProfileStringA("Suggestions","Usage",composerOptions::usage.encode().c_str(),ini.c_str()))
                menuEvent("suggestion history write failed");
        }
        reopen=next.typing && !current.typing;
        current=next;
        if(atlas.dragging && (!current.typing || !current.mode))tabClicks::stopDrag();
        if(validCapture && chatEnabled){
            prepareHooks();
            if(chatDraw)sizeCommands::attach(next.input);
            if(owner!=uintptr_t(next.chat) || !refreshed || GetTickCount()-refreshed>=40){
                History buffer;
                bool ok=readHistory(next.chat,buffer);
                static bool historyFailed=false;
                if(historyFailed!=(!ok) && settings) menuEvent(ok?"history recovered":"history unavailable");
                historyFailed=!ok;
                if(ok) updateHistory(buffer,uintptr_t(next.chat),
                    messageAnimation && !settings && current.mode && !scrollback.offset ? GetTickCount64() : 0);
                else if(!settings) return;
                refreshed=GetTickCount();
            }
        }
        if(settings || !current.typing || !current.mode){
            if(!tabClicks::contextText.empty())tabClicks::traceRight("dismiss","chat-hidden",tabClicks::contextPoint);
            tabClicks::contextText.clear();
            tabClicks::rightPress={};
        }
        if(!settings && !current.typing) {if(draft.text[0])draft.clear();picker=false;down=true;tabClicks::choice=-1;tabClicks::key=0;tabClicks::pending=false;}
        if(!settings && !current.mode && !current.typing) return;
    }
    POINT p{};
    RECT client{};
    static bool wasFocused=false;
    const bool interactive=focused && !IsIconic(hwnd);
    if(interactive!=wasFocused){
        tabClicks::cancelInput();
        down=true;
        moreSettings=false;
    }
    wasFocused=interactive;
    if(!hwnd || IsIconic(hwnd)) {traceDisplay("minimized",false);return;}
    if(!GetClientRect(hwnd,&client) || !client.right || !client.bottom){
        traceDisplay("client unavailable",interactive);return;
    }
    dev=static_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    D3DVIEWPORT9 vp{};
    if(!dev || FAILED(dev->GetViewport(&vp)) || !vp.Width || !vp.Height){
        traceDisplay("viewport unavailable",interactive);return;
    }
    float baseScale=nav::Scale(float(vp.Width),float(vp.Height));
    windowScale=nav::WindowScale(float(vp.Width),float(vp.Height));
    composerScale=std::min({std::max(.85f,baseScale*tabScale/100.f),(vp.Width-48.f)/560.f,vp.Height/760.f});
    u=settings?baseScale:composerScale;
    const bool pointer=interactive && GetCursorPos(&p) && ScreenToClient(hwnd,&p);
    mx=p.x*(float(vp.Width)/client.right)/u;
    my=p.y*(float(vp.Height)/client.bottom)/u;
    if(!pointer) mx=my=-1000;
    bool pressed=pointer && (settings || current.typing) && (GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
    click=pressed && !down; down=!pointer || pressed;
    if(chatEnabled || settings) tabClicks::attach(hwnd);
    if(interactive && !settings && current.typing) {
        tabClicks::sx=float(vp.Width)/client.right/u;
        tabClicks::sy=float(vp.Height)/client.bottom/u;
        if(tabClicks::window) {
            click=tabClicks::pending;
            if(click){mx=tabClicks::point.x*tabClicks::sx;my=tabClicks::point.y*tabClicks::sy;}
        }
    }
    tabClicks::pending=false;
    u=baseScale;
    if(!prepare() || !ui || !caption || !windowTitle || !groupFont){
        traceDisplay("resources unavailable",interactive);return;
    }
    if(interactive) holdCamera();
    const bool previewReady=body && chip && regular && tiny && bold && hint;
    if(settings || previewReady) {
        dev->SetVertexShader(nullptr);
        dev->SetPixelShader(nullptr);
        dev->SetRenderState(D3DRS_ZENABLE,FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
        dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        dev->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
        dev->SetRenderState(D3DRS_FOGENABLE,FALSE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
        dev->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
        dev->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
        if(previewReady && chatEnabled && chatDraw && current.mode && atlas.build()) {
                int oldPage=current.page;
                int pitch=std::max(atlas.line,(current.bottom-12)/oldPage);
                int maxLines=std::max(1,int((vp.Height-110*composerScale-28)/pitch));
                current.page=std::min(pageLines,maxLines);
                current.scroll=scrollback.offset;
                current.bottom=12+current.page*pitch;
            }
        if(settings) {
            int savedTab=selected;
            selected=keywordEditor::channel<0 || keywordEditor::renaming?0:1<<keywordEditor::channel;
            drewChat=previewReady && chatEnabled && atlas.paint(vp.Width);
            if(drewChat){
                float oldX=mx,oldY=my;
                bool oldClick=click;
                mx=my=-100;
                click=picker=false;
                tabClicks::key=0;
                current.rect.left=40;
                current.text[0]=0;
                current.caret=current.anchor=0;
                u=composerScale;
                composer(vp.Width/u,vp.Height/u,ComposerMode::Preview);
                u=baseScale;
                mx=oldX;my=oldY;click=oldClick;
            }
            selected=savedTab;
            mx*=u/windowScale;my*=u/windowScale;
            u=windowScale;
            menu(vp.Width/u,vp.Height/u,pressed);
            u=baseScale;
        } else {
            if(current.typing) {
                u=composerScale;
                if(interactive && reopen && selected && !current.text[0])
                    tabClicks::replaceCommand(composerOptions::prefixes[composerOptions::index(selected)]);
                // SA-MP can keep its edit box open while the other monitor has focus.
                composer(vp.Width/u,vp.Height/u,interactive?ComposerMode::Interactive:ComposerMode::Background);
                u=baseScale;
            }
            drewChat=atlas.paint(vp.Width,0,pointer && current.typing && !picker && tabClicks::contextText.empty(),
                p.x*tabClicks::sx*composerScale,p.y*tabClicks::sy*composerScale);
            if(pointer && current.typing && current.mode && !atlas.dragging)
                tabClicks::pollRight((GetAsyncKeyState(VK_RBUTTON)&0x8000)!=0,p);
            if(interactive && current.typing && !tabClicks::contextText.empty()){
                u=composerScale;
                tabClicks::drawContext(vp.Width/u,vp.Height/u);
                u=baseScale;
            }
            if(GetTickCount64()<tabClicks::copy.noticeUntil){
                auto text=tabClicks::copy.success?tr("Copied","Copiat"):tr("Copy failed","Copiere esuata");
                RECT bounds{};
                ui->DrawTextA(nullptr,text,-1,&bounds,DT_CALCRECT|DT_SINGLELINE,0);
                float width=std::max(120.f,bounds.right/u+36.f);
                float x=(vp.Width/u-width)*.5f,y=vp.Height/u-60;
                box(x,y,width,32,0xed16171b);
                label(ui,text,x,y,width,32,ink,true);
            }
        }
    }
    state->Apply();
    const bool barHidden=drewChat && hideNativeScroll(current.chat);
    if(!settings)traceDisplay("frame",interactive,vp.Width,vp.Height,barHidden);
    if(interactive && moreSettings && !settings && !pressed) {
        moreSettings=picker=false;
        if(current.typing) {
            SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,1);
            SendMessageW(hwnd,WM_KEYUP,VK_ESCAPE,0xc0000001);
        }
        openMenu(0,0);
    }
    for(uintptr_t addr=0x8E2440;addr<=0x8E2450;addr+=4) *reinterpret_cast<DWORD*>(addr)=0xffffffff;
}
struct Plugin {
    Plugin() {
        plugin::Events::drawingEvent+=draw;
        plugin::Events::d3dLostEvent+=[]{release();traceDisplay("device lost",false);};
        plugin::Events::d3dResetEvent+=[]{release();traceDisplay("device reset",false);};
        plugin::Events::shutdownRwEvent+=[]{sizeCommands::detach();sessionLog.close();tabClicks::detach();closeMenu();release();editDraw.reset();chatDraw.reset();nav::detail::Shutdown();};
    }
} instance;
}
extern "C" __declspec(dllexport) const ModuriNav::ModuriDynamicModInfo* __cdecl Moduri_GetModInfo() {
    static const ModuriNav::ModuriDynamicModInfo info{1,"chat","Chat","Chat",false,openMenu,closeMenu,isOpen,nullptr};
    return compatible()?&info:nullptr;
}
