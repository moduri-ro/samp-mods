#pragma once

#include <cmath>
namespace ModuriNav {
struct SettingsRows {
    IDirect3DDevice9* dev;
    ID3DXFont *mainFont, *caption;
    float u, left, right, mx, my;
    bool click;
    static constexpr float Height = 78.f;
    static constexpr DWORD Ink = 0xFFF9F8FA, Dim = 0xFF9A9DAA;

    // Each ASI keeps its own fonts and active section.
    static inline ID3DXFont* pageCaption = nullptr;
    static inline bool second = false;
    static inline float scale = 1.f;
    // Physical coordinates so the same controls work in both floating and fixed panels.
    static int tabStrip(IDirect3DDevice9* d,ID3DXFont* f,float x,float y,float width,
                        const char* const* names,int count,int selected,float mx,float my,bool clicked,float u){
        if(!f || count<1 || count>3)return selected;
        if(Find::tab>=0 && Find::tab<count){selected=Find::tab;Find::tab=-1;}
        y+=18*u;
        const float h=46*u;
        float widths[3]{},total=0;
        for(int i=0;i<count;++i){
            RECT bounds{};
            Text(f,nullptr,names[i],-1,&bounds,DT_CALCRECT|DT_SINGLELINE,0);
            widths[i]=bounds.right+40*u;
            total+=widths[i];
        }
        const float trim=(std::max)(0.f,(total-width)/count);
        PanelRect(d,x,y,(std::min)(total,width),h,9*u,0xff0a0b0e);
        int hover=-1;
        float at=x;
        for(int i=0;i<count;++i){
            widths[i]-=trim;
            if(mx>=at && mx<at+widths[i] && my>=y && my<y+h)hover=i;
            at+=widths[i];
        }
        if(clicked && hover>=0)selected=hover;
        for(int i=0;i<count;++i){
            const float w=widths[i];
            if(selected==i || hover==i){
                DWORD bg=selected==i?0xff262732:0xff1b1c24;
                PanelRect(d,x,y,w,h,9*u,bg);
                if(i>0)detail::FillRect(d,x,y,10*u,h,bg);
                if(i+1<count)detail::FillRect(d,x+w-10*u,y,10*u,h,bg);
                if(selected==i)detail::FillRect(d,x+(i==0?6*u:0),y+h-3*u,
                    w-(i==0?6*u:0)-(i+1==count?6*u:0),3*u,Accent);
            }
            RECT r{LONG(x),LONG(y),LONG(x+w),LONG(y+h-2*u)};
            Text(f,nullptr,names[i],-1,&r,DT_SINGLELINE|DT_VCENTER|DT_CENTER,selected==i||hover==i?Ink:Dim);
            x+=w;
        }
        return selected;
    }
    static bool tabs(IDirect3DDevice9* d,ID3DXFont* f,ID3DXFont* captionFont,float x,float y,float width,
                     const char* first,const char* next,float mx,float my,bool clicked,float u){
        pageCaption=captionFont;
        scale=u;
        const char* names[]={first,next};
        second=tabStrip(d,f,x,y,width,names,2,second,mx,my,clicked,u)!=0;
        return second;
    }
    static bool choice(IDirect3DDevice9* d,ID3DXFont* f,const char* title,bool on,
                       float x,float y,float w,float h,float mx,float my,bool click,float u){
        bool over=mx>=x && mx<x+w && my>=y && my<y+h;
        detail::FillRect(d,x,y,w,h,on?0xff262732:over?0xff30313c:0xff1b1c24);
        if(on)detail::FillRect(d,x,y+h-3*u,w,3*u,Accent);
        RECT r{LONG(x),LONG(y),LONG(x+w),LONG(y+h)};
        Text(f,nullptr,title,-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER,on||over?Ink:0xffb9bbc6);
        return click&&over;
    }
    static bool onOff(IDirect3DDevice9* d,ID3DXFont* f,float right,float mid,bool value,
                      float mx,float my,bool click,float u){
        bool off=choice(d,f,"Off",!value,right-124*u,mid-20*u,60*u,40*u,mx,my,click,u);
        bool on=choice(d,f,"On",value,right-60*u,mid-20*u,60*u,40*u,mx,my,click,u);
        return value?off:on;
    }

    static void line(IDirect3DDevice9* d,float x,float y,float w,float h,bool hover=false){
        if(hover) detail::FillRect(d,x,y,w,h,0x0FFFFFFF);
        detail::FillRect(d,x,y+h-scale,w,scale,0x12FFFFFF);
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
        line(d,x,y,w,h,over||Find::matches(name));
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
    struct DropdownBox { float x, y, w, h; };
    static void sectionHeading(IDirect3DDevice9* d, ID3DXFont* captionFont, const char* title,
                               float x, float y, float w, float h){
        (void)d;
        auto* f = captionFont ? captionFont : pageCaption;
        if(!f || !title) return;
        RECT r{LONG(x), LONG(y), LONG(x+w), LONG(y+h)};
        Text(f, nullptr, title, -1, &r, DT_SINGLELINE | DT_BOTTOM | DT_LEFT, Dim);
    }
    static bool dropdown(IDirect3DDevice9* d, ID3DXFont* f, const char* label, const char* value,
                         float x, float y, float w, float h, bool isOpen,
                         float mx, float my, bool click,
                         DropdownBox* outBox = nullptr,
                         bool hasSwatch = false, DWORD swatchCol = 0){
        const float u = scale;
        if(Find::matches(label)) detail::FillRect(d, x, y, w, h, 0x26ff505e);
        detail::FillRect(d, x, y + h - u, w, u, 0x12FFFFFF);

        auto* valFont = f;
        RECT valBounds{};
        if(valFont && value)
            Text(valFont, nullptr, value, -1, &valBounds, DT_CALCRECT | DT_SINGLELINE, 0);
        const float padExtra = (hasSwatch ? 24.f : 0.f) + 52.f;
        float boxW = (std::max)(290.f * u, float(valBounds.right) + padExtra * u);
        boxW = (std::min)(boxW, w * 0.58f);
        const float boxH = 44.f * u;
        const float boxX = x + w - boxW;
        const float boxY = y + (h - boxH) * 0.5f;
        if(outBox) *outBox = { boxX, boxY, boxW, boxH };

        const bool over = mx >= boxX && mx <= boxX + boxW && my >= boxY && my <= boxY + boxH;

        const char* hint = description(label);
        auto* captionFont = pageCaption ? pageCaption : f;
        if(f && label){
            if(hint){
                const float mid = y + h * 0.5f;
                RECT rTop{LONG(x), LONG(mid - 25.f * u), LONG(boxX - 16.f * u), LONG(mid + 2.f * u)};
                Text(f, nullptr, label, -1, &rTop, DT_SINGLELINE | DT_VCENTER | DT_LEFT, Ink);
                RECT rSub{LONG(x), LONG(mid + 2.f * u), LONG(boxX - 16.f * u), LONG(mid + 25.f * u)};
                Text(captionFont, nullptr, hint, -1, &rSub, DT_SINGLELINE | DT_VCENTER | DT_LEFT, Dim);
            }else{
                RECT rLbl{LONG(x), LONG(y), LONG(boxX - 16.f * u), LONG(y + h)};
                Text(f, nullptr, label, -1, &rLbl, DT_SINGLELINE | DT_VCENTER | DT_LEFT, Ink);
            }
        }

        const DWORD bg = (isOpen || over) ? 0xFF262732 : 0xFF1B1C24;
        PanelRect(d, boxX, boxY, boxW, boxH, 7.f * u, bg);
        if(isOpen)
            detail::FillRect(d, boxX + 6.f * u, boxY + boxH - 2.5f * u, boxW - 12.f * u, 2.5f * u, Accent);

        float textLeft = boxX + 14.f * u;
        if(hasSwatch){
            const float sw = 16.f * u;
            const float swY = boxY + (boxH - sw) * 0.5f;
            PanelRect(d, boxX + 14.f * u, swY, sw, sw, 3.f * u, (swatchCol & 0x00FFFFFF) | 0xFF000000);
            textLeft = boxX + 38.f * u;
        }
        if(valFont && value){
            RECT rVal{LONG(textLeft), LONG(boxY), LONG(boxX + boxW - 34.f * u), LONG(boxY + boxH)};
            Text(valFont, nullptr, value, -1, &rVal, DT_SINGLELINE | DT_VCENTER | DT_LEFT, (isOpen || over) ? Ink : 0xFFB9BBC6);
        }

        static std::vector<detail::NavVertex2D> chev;
        chev.clear();
        CategoryIcon(chev, isOpen ? 7 : 8, boxX + boxW - 18.f * u, boxY + boxH * 0.5f, u * 0.72f, (isOpen || over) ? Ink : Dim);
        if(!chev.empty()){
            detail::BeginFlat(d);
            d->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
            d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, UINT(chev.size() / 3), chev.data(), sizeof(chev[0]));
        }
        return over && click;
    }
    static bool keycap(IDirect3DDevice9* d, ID3DXFont* f, const char* label, const char* keyText,
                       bool listening, float x, float y, float w, float h,
                       float mx, float my, bool click){
        const float u = scale;
        if(Find::matches(label)) detail::FillRect(d, x, y, w, h, 0x26ff505e);
        detail::FillRect(d, x, y + h - u, w, u, 0x12FFFFFF);

        const char* shown = (keyText && keyText[0]) ? keyText : "?";
        RECT keyBounds{};
        if(f) Text(f, nullptr, shown, -1, &keyBounds, DT_CALCRECT | DT_SINGLELINE, 0);
        const float capH = 44.f * u;
        const float capW = (std::max)(56.f * u, float(keyBounds.right) + 28.f * u);
        const float capX = x + w - capW;
        const float capY = y + (h - capH) * 0.5f;
        const bool over = mx >= capX && mx <= capX + capW && my >= capY && my <= capY + capH;

        const char* hint = description(label);
        auto* captionFont = pageCaption ? pageCaption : f;
        if(f && label){
            if(hint){
                const float mid = y + h * 0.5f;
                RECT rTop{LONG(x), LONG(mid - 25.f * u), LONG(capX - 16.f * u), LONG(mid + 2.f * u)};
                Text(f, nullptr, label, -1, &rTop, DT_SINGLELINE | DT_VCENTER | DT_LEFT, Ink);
                RECT rSub{LONG(x), LONG(mid + 2.f * u), LONG(capX - 16.f * u), LONG(mid + 25.f * u)};
                Text(captionFont, nullptr, hint, -1, &rSub, DT_SINGLELINE | DT_VCENTER | DT_LEFT, Dim);
            }else{
                RECT rLbl{LONG(x), LONG(y), LONG(capX - 16.f * u), LONG(y + h)};
                Text(f, nullptr, label, -1, &rLbl, DT_SINGLELINE | DT_VCENTER | DT_LEFT, Ink);
            }
        }

        const DWORD rim = listening ? Accent : (over ? 0x44FFFFFF : 0x24FFFFFF);
        const DWORD face = (listening || over) ? 0xFF262732 : 0xFF1B1C24;
        PanelRect(d, capX, capY, capW, capH, 8.f * u, rim);
        PanelRect(d, capX + u, capY + u, capW - 2.f * u, capH - 4.f * u, 7.f * u, face);
        if(f){
            RECT rKey{LONG(capX), LONG(capY), LONG(capX + capW), LONG(capY + capH - 2.f * u)};
            Text(f, nullptr, shown, -1, &rKey, DT_SINGLELINE | DT_VCENTER | DT_CENTER, listening ? Accent : Ink);
        }
        return over && click;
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
        label(caption,name,left,y,right-left,40,Dim);
    }

    bool toggle(float y, const char* name, const char* hint, bool value, bool available=true, float height=Height) const {
        const float span = right-left;
        if(Find::matches(name))detail::FillRect(dev,left*u,y*u,span*u,height*u,0x26ff505e);
        const bool detailLine=hint||!available;
        auto* captionFont=caption?caption:mainFont;
        const bool restart = hint && strstr(hint," Restart required.");
        std::string shortHint;
        if(restart){
            shortHint.assign(hint,strstr(hint," Restart required.")-hint);
            hint=shortHint.c_str();
        }
        const float mid=y+height*.5f;
        label(mainFont,name,left,detailLine?mid-25:y,span-134,detailLine?27:height,available?Ink:Dim);
        if(restart && available){
            RECT bounds{};
            Text(mainFont,nullptr,name,-1,&bounds,DT_CALCRECT|DT_SINGLELINE,0);
            float at=left+bounds.right/u+10;
            if(at+78<right-126){
                PanelRect(dev,at*u,(mid-23)*u,78*u,23*u,5*u,0x33ffc247);
                label(captionFont,"restart",at,mid-23,78,23,0xffffc247,DT_CENTER);
            }
        }
        if(detailLine)label(captionFont,available?hint:"Plugin unavailable",left,mid+2,span-132,23,Dim);
        detail::FillRect(dev,left*u,(y+height-1)*u,span*u,u,0x12FFFFFF);
        return available && onOff(dev,captionFont,right*u,(y+height*.5f)*u,value,mx,my,click,u);
    }
};
}
