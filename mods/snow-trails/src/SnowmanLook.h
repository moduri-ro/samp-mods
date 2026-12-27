#pragma once
#include "AngelPose.h"

namespace SnowLook {
enum Style { Classic, Twigs, Wool, Cap, Count };
inline const char* names[]={"Classic","Twigs","Wool","Cap"};
inline int next(){
    static int style=0;
    style=style%3+1;
    return style;
}
struct Hit {
    float x=0,y=0,z=0,dx=0,dy=1;
    float force=1;
};
// Test the body spheres against the moving vehicle box in vehicle space.
// The shortest layer radius is 21 cm. Substeps avoid skipping it at speed.
struct Drive {
    using V=Angel::V;
    V from,to,right,forward,up,lo,hi;
    bool impact(V base,float size,int stage,float dt,Hit& hit,float lift=0) const {
        V travel=to-from;
        float distance=std::hypot(travel.x,travel.y);
        if(!(dt>0 && dt<=.20f && distance>.25f*dt && distance<110.f*dt+.15f &&
             std::abs(travel.z)<2.f && up.z>.55f)) return false;
        auto local=[&](V d){return V{dot(d,right),dot(d,forward),dot(d,up)};};
        V start=local(base-from),delta=local(travel);
        float pad=1.8f*size;
        if(std::max(start.x,start.x-delta.x)<lo.x-pad || std::min(start.x,start.x-delta.x)>hi.x+pad ||
           std::max(start.y,start.y-delta.y)<lo.y-pad || std::min(start.y,start.y-delta.y)>hi.y+pad) return false;
        V vertical=local(Angel::up);
        int steps=int(std::ceil(Angel::length(travel)/.16f));
        for(int i=0;i<=steps;++i){
            V origin=start-delta*(float(i)/steps);
            for(int j=0;j<(stage?stage:3);++j){
                constexpr float centers[]={.32f,.90f,1.38f},radii[]={.47f,.35f,.26f};
                V p=origin+vertical*((centers[j]+lift)*size);
                V gap={std::clamp(p.x,lo.x,hi.x)-p.x,std::clamp(p.y,lo.y,hi.y)-p.y,
                       std::clamp(p.z,lo.z,hi.z)-p.z};
                float radius=radii[j]*size;
                if(dot(gap,gap)>radius*radius) continue;
                V offset=(right*gap.x+forward*gap.y+up*gap.z)*(1.f/size);
                hit={offset.x,offset.y,centers[j]+lift+offset.z,travel.x/distance,travel.y/distance,
                     1.f+.65f*std::min(1.f,distance/(dt*24.f))};
                return true;
            }
        }
        return false;
    }
};
struct Fall {
    float t,land,slide,drop,tilt,crush;
    Fall(int layer,float seconds,float size,const Hit& hit,float lift=0) {
        const float h=(layer==3?1.38f:.90f)+lift;
        const float r=layer==3?.27f:.37f;
        const bool direct=std::abs(hit.z-h)<r;
        const float kick=direct?1.16f:.65f;
        const float speed=((layer==3?1.95f:1.28f)+(direct?.55f:0))*hit.force;
        t=std::max(0.f,seconds/std::sqrt(size)-(direct?0.f:.075f));
        land=(kick+std::sqrt(kick*kick+19.62f*(h-r)))/9.81f;
        float air=std::min(t,land);
        float rest=std::max(0.f,t-land);
        slide=speed*(air+.12f*(1-std::exp(-rest*8)));
        drop=kick*air-4.905f*air*air;
        tilt=std::min(1.48f,slide/r*.39f);
        crush=Angel::ease(rest/.19f);
    }
};
}
