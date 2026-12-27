#pragma once
#include <algorithm>
#include <cmath>

namespace Angel {
constexpr float pi=3.14159265f, lower=1.65f, sweep=5.4f, duration=2*lower+sweep;
struct V {
    float x,y,z;
    V operator+(V b) const {return {x+b.x,y+b.y,z+b.z};}
    V operator-(V b) const {return {x-b.x,y-b.y,z-b.z};}
    V operator*(float f) const {return {x*f,y*f,z*f};}
};
inline float dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline float length(V a){return std::sqrt(dot(a,a));}
inline V unit(V a){return a*(1.f/std::max(.00001f,length(a)));}
constexpr V up{0,0,1};
inline float ease(float x){
    x=std::clamp(x,0.f,1.f);
    return x*x*(3-2*x);
}
struct Rotation {
    V axis;
    float c,s;
    Rotation(V a,float angle):axis(a),c(std::cos(angle)),s(std::sin(angle)){}
    V operator()(V v) const {return v*c+cross(axis,v)*s+axis*(dot(axis,v)*(1-c));}
};
// Correct the standing pose's joint axis before laying it down and sweeping it.
struct Limb {
    Rotation align,pitch,spread;
    V operator()(V v) const {return spread(pitch(align(v)));}
};
struct Pose {
    V right,forward;
    float sit,back,stroke,rise;
    Pose(float t,V r):right(r),forward(cross(up,r)){
        float u=std::min(t,duration-t)/lower;
        sit=ease(u/.62f);
        back=ease((u-.34f)/.66f);
        rise=std::clamp((t-lower-sweep)/lower,0.f,1.f);
        if(rise>0){
            back=1-ease((rise-.11f)/.46f);
            sit=1-ease((rise-.46f)/.54f);
        }
        float cycles=std::clamp((t-lower)/sweep,0.f,1.f)*3;
        stroke=.5f-.5f*std::cos(2*pi*cycles);
    }
    V pelvis(V origin,float restHeight) const {
        // Keep the pelvis up until the knees have actually folded.
        float drop=sit*sit*(1.55f-.55f*sit);
        if(rise>0){
            float squat=ease(rise/.43f)*sit;
            return origin-forward*(.39f*squat)+up*((restHeight-origin.z)*drop+.075f*squat*sit);
        }
        return origin+forward*(-.34f*sit*(1-back))+up*((restHeight-origin.z)*drop);
    }
    Rotation torso() const {return {right,pi*.5f*back-(rise>0?.58f:.32f)*sit*(1-back)};}
    // Pull one heel in first, plant both feet, then extend the knees over them.
    void stand(V thigh,V shin,V hipShift,int side,Limb& upper,Limb& lowerPart,Rotation& foot) const {
        float tuck=ease((rise-(side>0?.065f:0.f))/.39f);
        float a=length(thigh),b=length(shin);
        if(a<.01f || b<.01f) return;
        V ankle=forward*((a+b)*(1-tuck))+(thigh+shin)*tuck-hipShift;
        ankle.z=(thigh.z+shin.z-hipShift.z)*tuck;
        float d=std::clamp(length(ankle),std::abs(a-b)+.0001f,a+b);
        V axis=unit(ankle);
        V bend=unit(cross(right,axis));
        V standingAxis=unit(thigh+shin);
        V resting=thigh-standingAxis*dot(thigh,standingAxis);
        resting=resting-axis*dot(resting,axis);
        float settle=ease((rise-.85f)/.15f);
        if(length(resting)>.0001f)
            bend=unit(bend*(1-settle)+unit(resting)*settle);
        float along=(a*a-b*b+d*d)/(2*d);
        V knee=axis*along+bend*std::sqrt(std::max(0.f,a*a-along*along));
        auto turn=[&](V from,V to){
            V n=cross(from,to);
            return Rotation(length(n)<.00001f?right:unit(n),std::atan2(length(n),dot(from,to)));
        };
        upper={turn(thigh,knee),{right,0},{up,0}};
        lowerPart={turn(shin,axis*d-knee),{right,0},{up,0}};
        foot=Rotation(right,pi*.5f*(1-tuck));
    }
    Limb segment(V delta,int side,bool arm,bool distal) const {
        V down{0,0,-1}, axis=cross(unit(delta),down);
        float amount=arm?ease(.6f*sit+.4f*back):sit;
        float correction=std::atan2(length(axis),dot(unit(delta),down))*amount;
        if(length(axis)<.0001f) axis=right;
        float bend=sit*(1-back);
        float pitch=arm ? back*pi*.5f + bend*(distal?1.44f:1.16f)
                        : back*pi*.5f + bend*(distal?-.68f:1.55f);
        float angle=arm ? .27f*amount+1.98f*stroke : .42f*stroke;
        return {{unit(axis),correction},{right,pitch},{up,-side*angle}};
    }
};
}
