#pragma once
#include <cmath>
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
inline int lockSpeed(float speed){ return static_cast<int>(std::round(speed)); }
inline short demand(float target,float speed,bool full,float base=65.f){
    if(full) return 255;
    float gas=base+(target-speed)*75.f;
    return short(gas<0?0:gas>255?255:gas);
}
struct SpeedHold {
    float base=65.f;
    unsigned last=0;
    short update(int target,float speed,bool full,unsigned now){
        unsigned dt=now-last;
        last=now;
        float error=target-speed;
        // Learn the pedal needed to maintain speed, only near the setpoint.
        // Avoid winding up on hills, after pauses or during full acceleration.
        if(full) base=65.f;
        else if(dt<=100 && std::abs(error)<2.f){
            float next=base+error*.12f*dt;
            base=next<0.f?0.f:next>255.f?255.f:next;
        }
        return demand(static_cast<float>(target),speed,full,base);
    }
};
}
