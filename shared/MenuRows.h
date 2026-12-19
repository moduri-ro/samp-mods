#pragma once

#include <cmath>
namespace ModuriNav {
struct SettingsRows {
    IDirect3DDevice9* dev;
    ID3DXFont *mainFont, *caption;
    float u, left, right, mx, my;
    bool click;
    static constexpr float Height = 62.f;
    static constexpr DWORD Ink = 0xFFF9F8FA, Dim = 0xFFBEC0CA;

    // Each ASI keeps its own fonts and active section.
    static inline ID3DXFont* pageCaption = nullptr;
    static inline bool second = false;
    static inline float scale = 1.f;
    static bool tabs(IDirect3DDevice9* d, ID3DXFont* f, float x,float y,float width,
                     const char* first,const char* next,float mx,float my,bool clicked,float u) {
        pageCaption=f;
        scale=u;
        const float h = 36.f * u;
        const float half = width * .5f;
        if (clicked && mx >= x && mx < x + width && my >= y && my < y + h)
            second = mx >= x + half;
        // Full-width segmented switcher container (visually distinct from static section headers)
        detail::FillRect(d, x, y, width, h, 0xCC131520);
        detail::FillRect(d, x, y, width, u, 0x22FFFFFF);
        detail::FillRect(d, x, y + h - u, width, u, 0x22FFFFFF);
        detail::FillRect(d, x, y, u, h, 0x22FFFFFF);
        detail::FillRect(d, x + width - u, y, u, h, 0x22FFFFFF);
        detail::FillRect(d, x + half - u * .5f, y + 6.f * u, u, h - 12.f * u, 0x1CFFFFFF);
        for (int i = 0; i < 2; ++i) {
            const float start = x + i * half;
            const bool over = mx >= start && mx < start + half && my >= y && my < y + h;
            const bool active = (i != 0) == second;
            if (active) {
                detail::FillRect(d, start + u, y + u, half - 2.f * u, h - 2.f * u, 0x22FF505E);
                detail::FillRect(d, start, y + h - 2.f * u, half, 2.f * u, Accent);
            } else if (over) {
                detail::FillRect(d, start + u, y + u, half - 2.f * u, h - 2.f * u, 0x12FFFFFF);
            }
            RECT r{ LONG(start), LONG(y), LONG(start + half), LONG(y + h) };
            Text(f, nullptr, i ? next : first, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CENTER,
                 active ? Ink : (over ? Ink : Dim));
        }
        return second;
    }

    static void capsule(IDirect3DDevice9* d,float x,float y,float width,float height,float radius,DWORD color) {
        detail::NavVertex2D v[28];
        for(int i=0;i<28;++i){
            float a=(i%14)*3.14159265f/13.f;
            float side=i<14 ? 1.f : -1.f;
            float cx=i<14 ? x+width-radius : x+radius;
            v[i]={cx+side*radius*sinf(a),y+height*.5f-side*radius*cosf(a),0,1,color};
        }
        detail::BeginFlat(d);
        d->DrawPrimitiveUP(D3DPT_TRIANGLEFAN,26,v,sizeof(v[0]));
    }

    static void line(IDirect3DDevice9* d,float x,float y,float w,float h,bool hover=false){
        if(hover) detail::FillRect(d,x,y,w,h,0x0FFFFFFF);
        detail::FillRect(d,x,y+h-scale,w,scale,0x29FFFFFF);
    }
    static bool option(IDirect3DDevice9* d,ID3DXFont* f,const char* name,bool value,
                       float x,float y,float w,float h,float mx,float my,bool click){
        const float u=scale;
        SettingsRows row{d,f,pageCaption,u,x/u,(x+w)/u,mx,my,click};
        const char* hint=description(name);
        return row.toggle(y/u,name,hint,value,true,h/u);
    }
    static float slider(IDirect3DDevice9* d,ID3DXFont* f,const char* name,const char* value,
                        float x,float y,float w,float h,float pos,float mx,float my,
                        bool down,bool click,int& active,int id,int idle=0){
        const float u=scale, start=x+w*.54f, width=w*.46f;
        bool over=mx>=start && mx<=x+w && my>=y && my<y+h;
        if(!down) active=idle;
        if(over && click) active=id;
        if(active==id && (down||click)) pos=(std::clamp)((mx-start)/width,0.f,1.f);
        line(d,x,y,w,h,over);
        RECT r{LONG(x),LONG(y),LONG(start-88*u),LONG(y+h)};
        Text(f,nullptr,name,-1,&r,DT_VCENTER|DT_SINGLELINE,Ink);
        r.left=LONG(start-88*u);r.right=LONG(start-16*u);
        Text(f,nullptr,value,-1,&r,DT_VCENTER|DT_SINGLELINE|DT_RIGHT,Dim);
        float mid=y+h*.5f;
        detail::FillRect(d,start,mid-u,width,2*u,0x44FFFFFF);
        if(pos>0) detail::FillRect(d,start,mid-u,width*pos,2*u,Accent);
        detail::FillRect(d,start+width*pos-2*u,mid-10*u,4*u,20*u,Ink);
        return pos;
    }
    static const char* description(const char* name){
        static const std::unordered_map<std::string,const char*> hints={
#include "MenuHints.inc"
        };
        auto it=hints.find(name);
        return it==hints.end()?nullptr:it->second;
    }
    void label(ID3DXFont* f, const char* str, float x, float y, float w, float h,
               DWORD color, DWORD align = DT_LEFT) const {
        RECT r{LONG(x*u), LONG(y*u), LONG((x+w)*u), LONG((y+h)*u)};
        Text(f, nullptr, str, -1, &r, DT_SINGLELINE | DT_VCENTER | align, color);
    }

    void section(const char* name, float y) const {
        detail::FillRect(dev,left*u,(y+12)*u,3*u,16*u,Accent);
        label(caption,name,left+15,y,right-left-15,40,Dim);
    }

    bool toggle(float y, const char* name, const char* hint, bool value, bool available=true, float height=Height) const {
        const float span = right-left;
        const bool over = available && mx>=left*u && mx<right*u && my>=y*u && my<(y+height)*u;
        if (over) detail::FillRect(dev,(left-12)*u,y*u,(span+24)*u,(height-1)*u,0x0FFFFFFF);
        label(mainFont,name,left,hint?y+2:y,span-128,hint?height*.46f:height,available?Ink:Dim);
        if(hint || !available) label(caption,available?hint:"Plugin unavailable",left,y+height*.48f,span-114,height*.45f,Dim);
        detail::FillRect(dev,left*u,(y+height-1)*u,span*u,u,0x29FFFFFF);
        if (available) {
            label(caption,value?"ON":"OFF",right-112,y,46,height,value?Ink:Dim,DT_RIGHT);
            capsule(dev,(right-48)*u,(y+height*.5f-13)*u,48*u,26*u,13*u,value?Accent:0xFF555862);
            capsule(dev,(right-(value?23:45))*u,(y+height*.5f-10)*u,20*u,20*u,10*u,Ink);
        }
        return over && click;
    }
};
}
