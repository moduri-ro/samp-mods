#pragma once
// Reuse SA-MP's two existing local commands. Keep command history, dispatch
// and input closing in SA-MP, including when a server also uses chat commands.
namespace sizeCommands {
using Handler=void(__cdecl*)(const char*);
struct Binding {
    const char* name;
    Handler custom;
    Handler stock=nullptr;
    unsigned slot=0;
};
void change(const char* args,bool font){
    const int value=composerOptions::parseSize(args?args:"",font);
    int& setting=font?textSize:pageLines;
    const bool ro=nav::Romanian();
    char message[144];
    if(!value){
        const char* help=font?"/fontsize 10-40  (SA-MP: -3 ... 5)":"/pagesize 5-30";
        sprintf_s(message,"[Chat] %s | %s %d",help,ro?"Acum":"Current",setting);
    }else{
        setting=value;
        save();
        dirty=true;
        const char* label=font?(ro?"Marime text":"Text size"):(ro?"Randuri chat":"Chat lines");
        sprintf_s(message,"[Chat] %s: %d",label,setting);
    }
    SampUtils::AddChatMessage(message,0xffa9d8ff);
}
void __cdecl fontSize(const char* args){change(args,true);}
void __cdecl pageSize(const char* args){change(args,false);}
Binding commands[]={{"fontsize",fontSize},{"pagesize",pageSize}};
uintptr_t ownerInput=0;
unsigned knownCount=0;

// Same packed command table used by /timestamp in Native.h. Never replace
// a third-party handler or restore over another mod's later registration.
void sync(uintptr_t input,bool enable,uintptr_t code,uintptr_t end){
    auto count=*reinterpret_cast<const unsigned*>(input+0x14dc);
    if(!count || count>144)return;
    if(enable && ownerInput==input && knownCount==count)return;
    auto handlers=reinterpret_cast<Handler*>(input+12);
    auto names=reinterpret_cast<const char(*)[33]>(input+0x24c);
    for(auto& cmd:commands){
        if(!enable){
            if(cmd.stock && cmd.slot<count && handlers[cmd.slot]==cmd.custom &&
               !_strnicmp(names[cmd.slot],cmd.name,33))handlers[cmd.slot]=cmd.stock;
            cmd.stock=nullptr;
            continue;
        }
        for(unsigned i=0;i<count;++i){
            if(_strnicmp(names[i],cmd.name,33))continue;
            uintptr_t addr=reinterpret_cast<uintptr_t>(handlers[i]);
            if(addr>=code && addr<end){
                cmd.stock=handlers[i];
                cmd.slot=i;
                handlers[i]=cmd.custom;
            }
            break;
        }
    }
    knownCount=count;
    ownerInput=input;
}
void detach(){
    if(!ownerInput)return;
    __try {
        // The edit box may be unavailable during a device reset or shutdown.
        auto slot=nativeChatSlot();
        if(slot && *reinterpret_cast<uintptr_t*>(slot+4)==ownerInput)sync(ownerInput,false,0,0);
    } __except(EXCEPTION_EXECUTE_HANDLER){}
    for(auto& cmd:commands)cmd.stock=nullptr;
    ownerInput=0;
    knownCount=0;
}
void attach(uintptr_t input){
    if(!input)return;
    if(ownerInput && ownerInput!=input)detach();
    __try {
        if(input==ownerInput && *reinterpret_cast<const unsigned*>(input+0x14dc)==knownCount)return;
        auto base=uintptr_t(GetModuleHandleA("samp.dll"));
        if(!base)return;
        auto nt=reinterpret_cast<IMAGE_NT_HEADERS*>(base+reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
        auto code=base+nt->OptionalHeader.BaseOfCode;
        sync(input,true,code,code+nt->OptionalHeader.SizeOfCode);
    } __except(EXCEPTION_EXECUTE_HANDLER){}
}
}
