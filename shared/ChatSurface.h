#pragma once
#include <d3d9.h>
#include <cmath>
#include <algorithm>

// Shared by the two in-game overlays. Each band is drawn once, so changing
// opacity never stacks a second dark surface behind a translucent panel.
namespace ChatSurface {
constexpr DWORD Ink=0xffffffff, Muted=0xffa5abb4, Secondary=0xffd0d5df;
constexpr DWORD Stroke=0x2bffffff, Separator=0x15ffffff, Hover=0x14ffffff;
constexpr DWORD Coral=0xffff505e;
constexpr const char* Face="Arial";

enum class Surface { Hud, Window, Midnight };
inline void panel(IDirect3DDevice9* dev,float x,float y,float w,float h,
                  float head,float foot,float radius,float opacity,float fade,float stripWidth=0,
                  bool alignRight=false, Surface surface=Surface::Hud){
    struct V {float x,y,z,rhw;DWORD color;};
    auto color=[](DWORD rgb,float alpha){
        return (rgb&0xffffff)|(DWORD(255.f*std::clamp(alpha,0.f,1.f)+.5f)<<24);
    };
    float l=roundf(x)-.5f,t=roundf(y)-.5f,r=roundf(x+w)-.5f,b=roundf(y+h)-.5f;
    float a=roundf(y+head)-.5f,c=roundf(y+h-foot)-.5f;
    float rad=(std::min)({radius,a-t,b-c,(r-l)*.5f});
    // Only the HUD uses fixed translucency. Window sliders specify final alpha.
    const bool hud=surface==Surface::Hud, midnight=surface==Surface::Midnight;
    DWORD band=color(midnight?0x101622:0x141519,hud?opacity*.92f:opacity);
    DWORD body=color(midnight?0x18202e:0x1c1d21,hud?opacity*.88f:opacity);
    DWORD edge=color(0xffffff,fade*.17f);
    V rim[96],fill[48];
    int n=0,m=0;
    auto vertex=[&](float px,float py,DWORD col){fill[m++]={px,py,0,1,col};};
    auto arc=[&](float cx,float cy,int quadrant,DWORD tint){
        for(int i=0;i<=8;++i){
            float angle=(quadrant+i/8.f)*1.57079633f;
            float dx=cosf(angle),dy=sinf(angle);
            float px=cx+dx*rad,py=cy+dy*rad;
            vertex(px,py,tint);
            rim[n++]={px-dx*.5f,py-dy*.5f,0,1,edge};
            rim[n++]={px+dx*.5f,py+dy*.5f,0,1,edge};
        }
    };
    dev->SetTexture(0,nullptr);
    dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
    dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
    dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
    // Both overlay renderers disable culling. Mirror the contour and fills
    // together for a right-docked strip, keeping the join pixel-aligned.
    auto mirror=[&](V* v,int count){
        if(alignRight) for(int i=0;i<count;++i) v[i].x=l+r-v[i].x;
    };
    auto flush=[&](){mirror(fill,m);dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN,m-2,fill,sizeof(V));m=0;};
    vertex(l,a,band);arc(l+rad,t+rad,2,band);arc(r-rad,t+rad,3,band);vertex(r,a,band);flush();
    float end=r;
    vertex(l,a,body);vertex(r,a,body);
    if(stripWidth>2*rad && stripWidth<w-rad){
        end=roundf(x+stripWidth)-.5f;
        arc(r-rad,c-rad,0,body);
        // Inside corner where the shorter footer meets the body.
        rim[n++]={end-.5f,c-.5f,0,1,edge};
        rim[n++]={end+.5f,c+.5f,0,1,edge};
    }else vertex(r,c,body);
    vertex(l,c,body);flush();
    vertex(end,c,band);arc(end-rad,b-rad,0,band);arc(l+rad,b-rad,1,band);vertex(l,c,band);flush();
    mirror(rim,n);
    rim[n]=rim[0];rim[n+1]=rim[1];
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,n,rim,sizeof(V));
}
}
