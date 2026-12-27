// Rasterize the animated pose into the local track grid.
#include "AngelContact.h"

static float pressAngel(const AngelContact* pose,float force)
{
    if (!active || !pose || tiles.empty() || !configured || CGame::currArea) return 0;
    float x=pose->x,y=pose->y,z=pose->z;
    float depth=snowDepth(x,y,z,road);
    if(force<=0 || depth<.06f) return depth;
    for(const auto& p:pose->points)
        if(!(std::abs(p.x-x)<2 && std::abs(p.y-y)<2)) return depth;
    // Union the capsules first so adjacent bones don't leave seams or tread.
    constexpr int half=36, side=half*2+1;
    float mask[side][side]{};
    int cx=int(std::round(x/Pitch)),cy=int(std::round(y/Pitch));
    auto press=[&](int a,int b,float radius,float weight){
        auto start=pose->points[a],end=pose->points[b];
        float dx=end.x-start.x,dy=end.y-start.y;
        float inv=1.f/std::max(.00001f,dx*dx+dy*dy);
        float extent=radius*1.5f;
        int left=std::max(-half,int(std::floor((std::min(start.x,end.x)-extent)/Pitch))-cx);
        int right=std::min(half,int(std::ceil((std::max(start.x,end.x)+extent)/Pitch))-cx);
        int low=std::max(-half,int(std::floor((std::min(start.y,end.y)-extent)/Pitch))-cy);
        int high=std::min(half,int(std::ceil((std::max(start.y,end.y)+extent)/Pitch))-cy);
        for(int j=low;j<=high;++j) for(int i=left;i<=right;++i){
            float u=(cx+i)*Pitch-start.x,v=(cy+j)*Pitch-start.y;
            float t=saturate((u*dx+v*dy)*inv);
            u-=dx*t; v-=dy*t;
            float r=std::sqrt(u*u+v*v)/radius;
            float& value=mask[j+half][i+half];
            value=std::max(value,weight*saturate(1.45f-r));
        }
    };
    press(0,1,.225f,1.f);
    press(1,2,.105f,.72f);
    press(2,2,.165f,.92f);
    for(int k:{3,6,9,12}){
        bool arm=k<9;
        press(arm?1:0,k,.125f,.9f);
        press(k,k+1,arm?.112f:.145f,.94f);
        press(k+1,k+2,arm?.103f:.123f,.86f);
        press(k+2,k+2,.12f,.97f);
    }
    unsigned now=CTimer::m_snTimeInMilliseconds;
    bool previous=localStamp;
    localStamp=true;
    int x0=half,x1=-half,y0=half,y1=-half;
    for(int j=-half;j<=half;++j) for(int i=-half;i<=half;++i){
        float pressure=mask[j+half][i+half]*saturate(force);
        if(pressure<.01f) continue;
        unsigned char* tread=nullptr;
        auto& m=trackAt<true>(cx+i,cy+j,now,tread);
        const float scale=*tread==TrenchCode ? trenchRatio(depth) : 1.f;
        if(m.time && (std::abs(m.height()-z)>.5f || m.pressure()*scale*strength(m,now)>pressure)
           && strength(m,now)>.001f) continue;
        *tread=0;
        m=Mark::make(z,pressure,0,now,false,false);
        x0=std::min(x0,i); x1=std::max(x1,i); y0=std::min(y0,j); y1=std::max(y1,j);
    }
    if(x1>=x0) touch((cx+.5f*(x0+x1))*Pitch,(cy+.5f*(y0+y1))*Pitch,
        (.5f*(x1-x0)+2)*Pitch,(.5f*(y1-y0)+2)*Pitch,now,false,true);
    localStamp=previous;
    return depth;
}
