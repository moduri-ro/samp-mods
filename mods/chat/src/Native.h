// Called on the game thread. Only the two display routines are intercepted.
// SA-MP owns the edit control, input focus, recall, command dispatch and network.
struct Native {
    uintptr_t input{};
    History* chat{};
    uintptr_t edit{};
    int bottom{},page{},mode{},scroll{},caret{},anchor{},first{};
    RECT rect{};
    wchar_t text[257]{};
    bool typing{},timestamps{};
};
Native current{};
safetyhook::InlineHook chatDraw,editDraw;
bool drewChat=false,drewEdit=false;
// SA-MP creates the DXUT scrollbar visible. Its stock draw routine normally
// updates visibility, but we skip that routine when the custom history paints.
// Check the control's SetVisible implementation before touching its flag.
bool hideNativeScroll(History* chat) {
    __try {
        auto bar=*reinterpret_cast<unsigned char**>(reinterpret_cast<uintptr_t>(chat)+0x11e);
        if(!bar)return false;
        auto setter=(*reinterpret_cast<unsigned char***>(bar))[0x40/sizeof(void*)];
        constexpr unsigned char setVisible[]={0x8a,0x44,0x24,0x04,0x88,0x41,0x04,0xc2,0x04,0x00};
        if(!setter || memcmp(setter,setVisible,sizeof setVisible))return false;
        if(bar[4]==1)bar[4]=0;
        return bar[4]==0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void __fastcall drawMessages(History* self,void*) {
    if(!drewChat || self!=current.chat) chatDraw.thiscall<void>(self);
}
// DXUT positions sprites, text and the caret relative to its dialog origin.
// Keep its edit layout and IME updates running, but offset only the stock
// edit paint. No dependency on D3D device identity or sprite flush state.
int* dialogOrigin(uintptr_t edit) {
    __try {
        auto dialog=*reinterpret_cast<uintptr_t*>(edit+0x18);
        if(!dialog) return nullptr;
        auto origin=reinterpret_cast<int*>(dialog+0x116);
        if(*origin < -8192 || *origin > 8192) return nullptr;
        return origin;
    } __except(EXCEPTION_EXECUTE_HANDLER){return nullptr;}
}
void drawOffscreen(int* origin,void* self,void* device,float elapsed) {
    int saved=*origin;
    __try {
        *origin=-16384;
        editDraw.thiscall<void>(self,device,elapsed);
    } __finally {
        *origin=saved;
    }
}
bool nativePaintMoved=false;
void __fastcall drawInput(void* self,void*,void* device,float elapsed) {
    auto origin=drewEdit && uintptr_t(self)==current.edit ? dialogOrigin(current.edit) : nullptr;
    if(!origin) {
        editDraw.thiscall<void>(self,device,elapsed);
        return;
    }
    drawOffscreen(origin,self,device,elapsed);
    nativePaintMoved=true;
}
void logComposer() {
    static int last=-1;
    int status=!drewEdit?0:nativePaintMoved?2:1;
    if(last==status) return;
    last=status;
    if(auto f=fopen((ini.substr(0,ini.size()-3)+"log").c_str(),"a")) {
        fprintf(f,"Composer: %s\n",status==2?"custom, native paint moved":status?"custom, awaiting native paint":"stock fallback");
        fclose(f);
    }
}
// Record display transitions only. Never log text, commands or window titles.
void traceDisplay(const char* stage,bool focused,DWORD w=0,DWORD h=0,bool barHidden=false) {
    if(ini.empty())return;
    static const char* previous=nullptr;
    static DWORD width=0,height=0;
    static int flags=-1;
    int now=int(focused)|int(current.typing)<<1|int(drewChat)<<2|int(drewEdit)<<3;
    if(barHidden)now|=16;
    if(flags==now && width==w && height==h && previous && !strcmp(previous,stage))return;
    flags=now;width=w;height=h;previous=stage;
    if(auto f=fopen((ini.substr(0,ini.size()-3)+"log").c_str(),"a")){
        fprintf(f,"%lu %s focus=%d typing=%d customHistory=%d customInput=%d stockBarHidden=%d viewport=%lux%lu\n",
            GetTickCount(),stage,int(focused),int(current.typing),int(drewChat),int(drewEdit),int(bool(now&16)),w,h);
        fclose(f);
    }
}
uintptr_t nativeChatSlot() {
    constexpr uintptr_t offsets[]={0,0x21A0E4,0x21A0EC,0x26E8C8,0x26EA08,0x26EB80,0x2ACA10};
    const unsigned version=unsigned(SampUtils::GetSampVersion());
    const auto base=uintptr_t(GetModuleHandleA("samp.dll"));
    if(!base || !version || version>=std::size(offsets)) return 0;
    return base+offsets[version];
}
bool captureNative(Native& n) {
    auto slot=nativeChatSlot();
    if(!slot)return false;
    __try {
        auto box=*reinterpret_cast<uintptr_t*>(slot+4);
        auto chat=*reinterpret_cast<History**>(slot);
        if(!box || !chat || chat->page<1 || chat->page>100 || chat->mode<0 || chat->mode>2) return false;
        n.input=box;
        n.chat=chat;
        n.page=chat->page;
        // The shared rail hides stock chat. Keep our own preview live on the Chat page.
        n.mode=settings && !chat->mode ? 2 : chat->mode;
        n.timestamps=chat->padding[0]!=0;
        n.bottom=chat->bottom;

        n.typing=*reinterpret_cast<int*>(box+0x14e0)==1;
        n.edit=*reinterpret_cast<uintptr_t*>(box+8);
        if(!n.edit) return false;
        if(n.typing) {
            auto a=reinterpret_cast<int*>(n.edit+8);
            if(a[0]<0 || a[0]>8192 || a[1]<0 || a[1]>8192 || a[2]<80 || a[2]>8192 ||
               a[3]<12 || a[3]>200) return false;
            n.rect={a[0],a[1],a[0]+a[2],a[1]+a[3]};
            auto str=*reinterpret_cast<const wchar_t**>(n.edit+0x4d);
            int cap=*reinterpret_cast<int*>(n.edit+0x51);
            if(!str || cap<=0 || cap>65536) return false;
            size_t len=wcsnlen(str,std::min(cap,257));
            if(len>256 || len>=size_t(cap)) return false;
            memcpy(n.text,str,(len+1)*sizeof(wchar_t));
            n.caret=std::clamp(*reinterpret_cast<int*>(n.edit+0x119),0,int(len));
            n.anchor=std::clamp(*reinterpret_cast<int*>(n.edit+0x11e),0,int(len));
            n.first=std::clamp(*reinterpret_cast<int*>(n.edit+0x122),0,n.caret);
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
bool readHistory(History* chat,History& next){
    __try {
        memcpy(&next,chat,sizeof next);
        for(const auto& line:next.lines) if(!valid(line)) return false;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void* renderAddress(bool edit) {
    // Restrict to known layouts. Do not follow third-party redirects.
    __try {
        auto base=reinterpret_cast<unsigned char*>(GetModuleHandleA("samp.dll"));
        if(!base) return nullptr;
        auto nt=reinterpret_cast<IMAGE_NT_HEADERS*>(base+reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
        auto start=base+nt->OptionalHeader.BaseOfCode;
        auto end=start+nt->OptionalHeader.SizeOfCode;
        if(edit) {
            auto target=(*reinterpret_cast<unsigned char***>(current.edit))[3];
            const unsigned char code[]={0x83,0xec,0x2c,0x56,0x8b,0xf1,0x8a,0x46,4,0x84,0xc0};
            // SA-MP can create the IME subclass, which wraps the plain edit renderer.
            const unsigned char ime[]={0x83,0xec,0x10,0x56,0x8b,0xf1,0x8a,0x46,4,0x84,0xc0,0x0f,0x84};
            if(target<start || target+sizeof ime>end) return nullptr;
            return !memcmp(target,code,sizeof code) || !memcmp(target,ime,sizeof ime) ? target : nullptr;
        }
        const unsigned char code[]={0x56,0x8b,0xf1,0x8b,0x86,0x1e,1,0,0,0x85,0xc0,0x0f,0x84};
        unsigned char* found=nullptr;
        for(auto p=start;p+sizeof code<=end;++p) if(*p==code[0] && !memcmp(p,code,sizeof code)) {
            if(found) return nullptr;
            found=p;
        }
        return found;
    } __except(EXCEPTION_EXECUTE_HANDLER){return nullptr;}
}
void prepareHooks() {
    static bool attempted=false;
    if(attempted) return;
    attempted=true;
    if(auto p=renderAddress(false)) chatDraw=safetyhook::create_inline(p,drawMessages);
    if(auto p=renderAddress(true)) editDraw=safetyhook::create_inline(p,drawInput);
    if(auto f=fopen((ini.substr(0,ini.size()-3)+"log").c_str(),"w")) {
        fprintf(f,"Chat p37 AdmWarning | main=%d input=%d\n",int(bool(chatDraw)),int(bool(editDraw)));
        fclose(f);
    }
}
// Use only the client's own registered timestamp handler, including its config save.
void toggleTimestamp() {
    __try {
        uintptr_t input=current.input;
        auto count=*reinterpret_cast<unsigned*>(input+0x14dc);
        if(count>144) return;
        auto base=uintptr_t(GetModuleHandleA("samp.dll"));
        auto nt=reinterpret_cast<IMAGE_NT_HEADERS*>(base+reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
        auto code=base+nt->OptionalHeader.BaseOfCode;
        for(unsigned i=0;i<count;i++) {
            if(_strnicmp(reinterpret_cast<const char*>(input+0x24c+i*33),"timestamp",10)) continue;
            auto address=*reinterpret_cast<uintptr_t*>(input+12+i*4);
            if(address>=code && address<code+nt->OptionalHeader.SizeOfCode) {
                char args[]="";
                reinterpret_cast<void(__cdecl*)(char*)>(address)(args);
                current.timestamps=current.chat->padding[0]!=0;
            }
            return;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}
