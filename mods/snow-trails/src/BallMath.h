#pragma once
#include "AngelPose.h"

namespace BallMath {
using namespace Angel;
constexpr float seed=.39f,limit=2.2f;
inline float grow(float radius,float volume,float travel) {
    if(volume<=0 || radius>=limit || travel<=0) return radius;
    // Compact the collected snow. Limit the first disk and deep drifts by
    // distance rolled so the ball cannot jump in size on a single update.
    float packed=std::cbrt(radius*radius*radius+volume*(.8f*.75f/pi));
    return std::clamp(packed,radius,std::min(limit,radius+.022f*travel));
}
constexpr float baseUnit=.49f;
inline float figureScale(float baseRadius){return baseRadius/baseUnit;}
inline bool canStack(int stage,float scale,float radius,float distance,float heightGap,float extra) {
    return (stage==1 || stage==2) && heightGap<.55f && distance<=.49f*scale+radius+extra;
}
inline float width(float radius,float cut) {
    return std::clamp(std::sqrt(std::max(0.f,cut*(2*radius-cut))),.13f,.90f);
}
struct Spin {
    V a{1,0,0},b{0,1,0},c{0,0,1};
    void roll(V travel,float radius) {
        float d=length(travel);
        if(d<.00001f) return;
        Rotation r(unit(cross(up,travel)),d/radius);
        a=unit(r(a)); c=unit(cross(a,r(b))); b=cross(c,a);
    }
    V apply(V v) const {return a*v.x+b*v.y+c*v.z;}
};
}
