#pragma once
namespace Cruise {
// Consume held chat keys through key-up, including Enter/Esc on the closing frame.
struct ChatGuard {
    bool previous=false;
    unsigned held=0;
    bool update(bool chat,unsigned keys){
        bool typing=chat||previous;
        previous=chat;
        held=typing ? keys : held & keys;
        return typing;
    }
};
enum class Action { Keep, Cancel, Arm, Engage };
inline Action inputAction(bool active,bool pending,bool autoW,bool toggle,bool tap,bool released){
    if(toggle) return active ? Action::Cancel : Action::Engage;
    if(tap) return autoW ? Action::Arm : Action::Cancel;
    if(pending && released) return autoW ? Action::Engage : Action::Cancel;
    return Action::Keep;
}
struct Watch {
    unsigned since=0;
    float x=0,y=0,speed=0;
    bool blocked(unsigned now,float px,float py,float current,bool foot){
        if(!foot && speed-current>16.f) return true;
        if(now-since<(foot?500u:220u)) return false;
        float dx=px-x,dy=py-y;
        *this={now,px,py,current};
        // At 5 km/h a car advances only about 30 cm in 220 ms.
        float distance=foot?.30f:(current<10.f?.12f:.40f);
        return dx*dx+dy*dy<distance*distance;
    }
};
inline short demand(float target,float speed,bool full){
    if(full) return 255;
    float gas=65.f+(target-speed)*75.f;
    return short(gas<0?0:gas>255?255:gas);
}
}
