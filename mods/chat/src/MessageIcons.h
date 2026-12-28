#pragma once
#include "Channels.h"
#include <cmath>
#include <initializer_list>
namespace chatIcons {
using channels::Badge;
// Work in 24-unit coordinates. Coverage is computed once per atlas size.
    inline void draw(HDC dc,int pixels) {
        auto brush=SelectObject(dc,GetStockObject(WHITE_BRUSH));
        auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
        for(int i=1;i<=int(Badge::Last);++i) {

            auto X=[&](int a){return pixels*(i%16)+(a*pixels+12)/24;};
            auto Y=[&](int a){return pixels*(i/16)+(a*pixels+12)/24;};
            auto rect=[&](int l,int t,int r,int b,bool white=true){
                RECT area{X(l),Y(t),X(r),Y(b)};
                FillRect(dc,&area,(HBRUSH)GetStockObject(white?WHITE_BRUSH:BLACK_BRUSH));
            };
            if(i==5){
                rect(4,6,6,20);rect(4,18,18,20);rect(4,6,10,8);rect(16,14,18,20);
                rect(13,3,21,5);rect(19,3,21,11);
                POINT arrow[]={{X(9),Y(13)},{X(19),Y(3)},{X(21),Y(5)},{X(11),Y(15)}};
                Polygon(dc,arrow,4);
                continue;
            }
            if(i>=6 && i<=10) continue;
            auto poly=[&](std::initializer_list<POINT> points,bool white=true){
                POINT shape[16];int n=0;
                for(auto p:points)shape[n++]={X(p.x),Y(p.y)};
                auto old=SelectObject(dc,GetStockObject(white?WHITE_BRUSH:BLACK_BRUSH));
                Polygon(dc,shape,n);
                SelectObject(dc,old);
            };
            switch(Badge(i)) {
            case Badge::AdminCommand:
                poly({{4,5},{8,1},{18,11},{14,15}});
                poly({{2,7},{4,5},{14,15},{12,17}});
                poly({{11,11},{13,9},{23,19},{21,21}});rect(1,19,13,22);break;
            case Badge::Report:
                rect(3,2,6,22);poly({{6,3},{22,3},{18,9},{22,15},{6,15}});
                rect(11,5,14,10,false);rect(11,11,14,13,false);break;
            case Badge::Event:
                rect(1,5,23,12);rect(3,7,21,10,false);
                rect(6,3,18,10);Ellipse(dc,X(6),Y(4),X(18),Y(16));
                rect(10,14,14,20);rect(6,19,18,22);break;
            case Badge::Warning:
                poly({{12,1},{23,21},{1,21}});rect(11,9,13,15,false);rect(11,16,13,19,false);break;
            case Badge::Gift:
                poly({{12,7},{7,1},{4,3},{4,6},{7,8},{17,8},{20,6},{20,3},{17,1}});
                rect(2,8,22,12);rect(4,13,20,22);rect(11,7,13,22,false);break;
            case Badge::Quit:
                rect(2,3,12,6);rect(2,5,5,20);rect(2,18,12,21);
                poly({{8,10},{15,10},{15,5},{23,12},{15,19},{15,14},{8,14}});break;
            case Badge::Sanction:
                Ellipse(dc,X(1),Y(1),X(23),Y(23));
                SelectObject(dc,GetStockObject(BLACK_BRUSH));
                Ellipse(dc,X(5),Y(5),X(19),Y(19));
                SelectObject(dc,GetStockObject(WHITE_BRUSH));
                poly({{4,7},{7,4},{20,17},{17,20}});break;
            case Badge::Money:
                RoundRect(dc,X(1),Y(5),X(23),Y(19),X(4)-X(0),Y(4)-Y(0));
                SelectObject(dc,GetStockObject(BLACK_BRUSH));
                Ellipse(dc,X(8),Y(8),X(16),Y(16));
                rect(4,10,6,14,false);rect(18,10,20,14,false);
                SelectObject(dc,GetStockObject(WHITE_BRUSH));
                Ellipse(dc,X(10),Y(10),X(14),Y(14));break;
            case Badge::Tip:
                Ellipse(dc,X(4),Y(1),X(20),Y(17));rect(8,13,16,18);rect(9,20,15,23);
                poly({{7,9},{9,8},{12,11},{15,8},{17,9},{13,13},{13,18},{11,18},{11,13}},false);break;
            case Badge::Sms:
                rect(2,5,22,20);
                poly({{2,6},{12,12},{22,6},{22,9},{12,15},{2,9}},false);break;
            case Badge::Faction:
                rect(3,2,6,22);poly({{6,4},{13,2},{21,5},{21,16},{13,13},{6,15}});break;
            case Badge::Radio:
                rect(6,1,9,10);rect(14,5,18,9);rect(5,8,19,23);
                rect(8,11,16,15,false);rect(8,18,16,20,false);break;
            case Badge::Whisper:
                RoundRect(dc,X(2),Y(4),X(22),Y(18),X(6)-X(0),Y(6)-Y(0));
                poly({{6,16},{6,22},{13,16}});
                for(int l=6;l<=16;l+=5)rect(l,10,l+2,13,false);
                break;
            case Badge::Admin:
                poly({{3,5},{12,2},{21,5},{20,15},{17,19},{12,23},{7,19},{4,15}});
                poly({{12,5},{18,7},{17,14},{12,19}},false);break;
            case Badge::Clan:
                for(int l:{2,14}){Ellipse(dc,X(l),Y(5),X(l+8),Y(13));rect(l-1,14,l+9,20);}
                rect(7,8,17,21,false);Ellipse(dc,X(8),Y(7),X(16),Y(15));rect(8,16,16,22);break;
            case Badge::Marry:
                Ellipse(dc,X(1),Y(4),X(13),Y(16));Ellipse(dc,X(11),Y(4),X(23),Y(16));
                poly({{2,13},{12,9},{22,13},{12,22}});break;
            case Badge::Keywords:
                poly({{12,1},{15,8},{23,9},{17,14},{19,22},{12,18},{5,22},{7,14},{1,9},{9,8}});break;
            case Badge::Ad: {
                POINT horn[]={{X(8),Y(9)},{X(20),Y(3)},{X(20),Y(20)},{X(8),Y(14)}};
                Polygon(dc,horn,4);rect(2,8,7,15);rect(5,15,9,21);
                break;
            }
            case Badge::Government: {
                POINT roof[]={{X(1),Y(8)},{X(12),Y(2)},{X(23),Y(8)}};
                Polygon(dc,roof,3);rect(2,19,22,22);
                for(int l=4;l<21;l+=7) rect(l,10,l+3,18);
                break;
            }
            case Badge::News:
                rect(2,4,22,21);rect(4,6,20,9,false);
                rect(4,11,11,19,false);rect(13,11,20,14,false);rect(13,16,20,19,false);
                break;
            case Badge::Live:
                RoundRect(dc,X(8),Y(1),X(16),Y(15),X(7)-X(0),Y(7)-Y(0));
                rect(4,10,6,16);rect(18,10,20,16);rect(6,16,18,18);
                rect(11,18,13,21);rect(7,21,17,23);
                break;
            default: break;
            }
        }
        SelectObject(dc,pen);SelectObject(dc,brush);
    }
inline bool sample(Badge id,float x,float y,bool tiny){
    float a=std::abs(x-12);
    auto dot=[](float dx,float dy,float r){return dx*dx+dy*dy<=r*r;};
    if(id==Badge::Anno){
        // Broadcast waves around a transmitter.
        float v=y-10;
        float d=a*a+v*v;
        bool waves=std::abs(v)<a*1.04f && ((d>=81 && d<=132) ||
            (!tiny && d>=24 && d<=52));
        return waves || d<8 || (y>=11 && y<22 && a<1.2f+(y-11)*.27f);
    }
    if(id==Badge::Helper){
        float v=y-11;
        bool band=v<=1 && dot(a,v,10) && !dot(a,v,7.2f);
        bool ear=dot(std::max(0.f,a-8.5f)+std::min(0.f,a-7.5f),std::max(0.f,std::abs(y-13)-2),2);
        bool boom=x>12 && x<21 && y>15 && dot(x-15,y-16,6) && !dot(x-15,y-16,3.8f);
        return band || ear || boom || (x>=10 && x<=16 && y>=19 && y<=22);
    }
    // Rounded question mark cut out of a disc.
    float v=y-9;
    bool hook=dot(a,v,5) && !dot(a,v,1.8f) && (v<0 || x>13);
    bool neck=dot(x-12-std::clamp((x-y+2)*.5f,0.f,3.f),y-14+std::clamp((x-y+2)*.5f,0.f,3.f),1.6f);
    return dot(a,y-12,11.4f) && !(hook || neck || dot(a,y-18.5f,1.85f));
}
template<class Put> bool render(int size,Put put){
    int scale=size<=32?6:3;
    int side=size*scale,w=side*16;
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-2*side,1,32,BI_RGB};
    auto dc=CreateCompatibleDC(nullptr);
    if(!dc)return false;
    DWORD* bits=nullptr;
    auto bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void**)&bits,nullptr,0);
    if(!bmp){DeleteDC(dc);return false;}
    auto old=SelectObject(dc,bmp);
    memset(bits,0,sizeof(DWORD)*w*2*side);
    draw(dc,side);
    GdiFlush();
    for(int i=1;i<=int(Badge::Last);++i){
        if(i>=6 && i<=10)continue;
        auto id=Badge(i);
        bool analytic=id==Badge::Helper || id==Badge::Newbie || id==Badge::Anno;
        for(int y=0;y<size;++y)for(int x=0;x<size;++x){
            int sum=0;
            for(int j=y*scale;j<(y+1)*scale;++j)for(int k=x*scale;k<(x+1)*scale;++k)
                sum+=analytic?sample(id,(k+.5f)*24/side,(j+.5f)*24/side,size<14):
                    (bits[((i/16)*side+j)*w+(i%16)*side+k]&255)!=0;
            put(i,x,y,(sum*255+scale*scale/2)/(scale*scale));
        }
    }
    SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);
    return true;
}
}
