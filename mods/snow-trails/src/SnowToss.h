#pragma once
#include "AngelPose.h"

namespace TossMath {
using namespace Angel;
constexpr float scoopSeconds=1.38f,releaseSeconds=.19f;
inline float power(unsigned ms){return ease((float(ms)-150.f)/900.f);}
struct Press {
    bool queued=false,down=false;
    unsigned start=0,held=0;
    void sample(bool key,bool blocked,unsigned now){
        if(blocked) queued=false;
        else if(key && !down && !queued){queued=true;start=now;held=0;}
        if(queued && down) held=now-start;
        down=key;
    }
    bool take(){
        bool result=queued;
        queued=false;
        return result;
    }
};
inline V launch(V forward,float charge){
    if(charge<=0) return forward*.55f-up*.4f;
    return forward*(2.5f+11.5f*charge)+up*(1.9f+5.4f*charge);
}
inline V flight(V start,V velocity,float t){
    return start+velocity*t-up*(4.905f*t*t);
}
struct Motion {
    float bend=0,grip=0,arm=0,radius=0;
    V ball{};
    Motion(V hip,V right,float surface,float age,float charge,float throwing) {
        V forward=cross(up,right);
        float scoop=ease(age/.52f)*(1-ease((age-.67f)/.48f));
        // A waist-high bank needs a small reach, not a full squat.
        bend=scoop*std::clamp(.29f+.89f*(hip.z-surface),.18f,1.f);
        float pack=ease((age-.78f)/.41f)*(1-ease((age-1.19f)/.19f));
        float wind=throwing<0?charge:charge*(1-ease(throwing/releaseSeconds));
        float swing=throwing<0?0:ease(throwing/releaseSeconds);
        float relax=throwing<0?0:ease((throwing-releaseSeconds)/.34f);
        arm=ease(age/.38f)*(1-relax);
        grip=(1-ease((age-1.1f)/.28f))*arm;
        radius=.091f*ease((age-.51f)/.31f)*(1+.09f*pack*std::sin(age*34));
        V rest=hip+forward*.36f+right*(.225f-.205f*pack)+up*(.23f+.12f*pack);
        V snow=hip+forward*.43f;
        snow.z=surface+.055f;
        ball=rest+(snow-rest)*scoop;
        V cock=hip+right*.38f-forward*.24f+up*.72f;
        ball=ball+(cock-ball)*wind;
        V end=hip+forward*(.37f+.36f*charge)+right*.19f+up*(-.09f+.79f*charge);
        ball=ball+(end-ball)*swing-forward*(relax*.14f)-up*(relax*.28f);
    }
};
}
