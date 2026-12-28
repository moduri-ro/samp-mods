#pragma once
#include <algorithm>
#include <cmath>
namespace chatLook {
inline bool showBar(int mode,bool typing,int offset,bool hover=false){
    return offset>0 || mode==2 || (typing && (mode==1 || hover));
}
// History is in viewport pixels. Offset zero is the bottom of the track.
struct Bar {
    float center=0,top=6,track=0,thumb=0,travel=0,y=0,hitRadius=0;
    int range=0;
    bool contains(float px,float py)const{
        return track>0 && std::abs(px-center)<=hitRadius && py>=top && py<=top+track;
    }
    float grab(float py)const{return py>=y && py<=y+thumb?py-y:thumb*.5f;}
    int offset(float py,float grip)const{
        if(travel<=0)return 0;
        return int(std::round(range*std::clamp(1.f-(py-top-grip)/travel,0.f,1.f)));
    }
};
inline Bar bar(float height,float scale,int page,int range,int offset,int left=0){
    Bar b;
    b.center=left+28.f;
    b.hitRadius=std::clamp(12.f*scale,9.f,12.f);
    b.track=std::max(0.f,height);
    b.range=range;
    b.thumb=std::min(b.track,std::max(22.f*scale,b.track*page/std::max(1,page+range)));
    b.travel=b.track-b.thumb;
    b.y=b.top+b.travel*(1.f-float(offset)/std::max(1,range));
    return b;
}
struct Pose {int x=0,y=0;float opacity=1.f;};
constexpr unsigned duration=210;
// Move the entire page together. Bound the travel during server message floods.
struct SmoothScroll {
    static constexpr int limit=4, ms=200;
    unsigned long long starts[limit]{};
    int count=0;
    void add(unsigned long long received,unsigned long long now){
        if(count<limit && received && now-received<ms)starts[count++]=received;
    }
    int pixels(unsigned long long now,int pitch)const{
        int remaining=0;
        for(int i=0;i<count;++i){
            auto age=now-starts[i];
            if(age<ms)remaining+=ms-int(age);
        }
        // Keep clipping enabled through the last partial pixel.
        return (remaining*pitch+ms-1)/ms;
    }
};
inline Pose arrival(int style,unsigned long long elapsed,float line){
    if(!style || elapsed>=duration)return {};
    float t=1.f-float(elapsed)/duration;
    float distance=t*t*t*line;
    return {style==2?int(std::round(distance*.95f)):0,
            style==3?int(std::round(distance*.45f)):0,1.f-t*t};
}
}
