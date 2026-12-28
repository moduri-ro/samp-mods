#pragma once
#include <string>

// Keep a snapshot while the clipboard is busy. Never wait in the window procedure.
struct CopyRequest {
    std::string text;
    unsigned long long started=0,next=0,noticeUntil=0;
    bool success=false;
    void start(const std::string& value,unsigned long long now){
        text=value;
        started=next=now;
        noticeUntil=0;
    }
    template<class Write>
    void pump(unsigned long long now,Write write){
        if(text.empty() || now<next)return;
        success=now-started<=500 && write(text);
        if(!success && now-started<480){next=now+20;return;}
        text.clear();
        noticeUntil=now+1000;
    }
};
