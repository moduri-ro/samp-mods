#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include "../src/MessageIcons.h"
using namespace channels;
int main(){
    constexpr int width=std::size(messageIcons)*56,height=8*56;
    static unsigned char rgb[height][width][3];
    for(auto& row:rgb)for(auto& p:row){p[0]=32;p[1]=33;p[2]=42;}
    int row=0;
    for(int size:{8,11,14,17,20,24,32,48}){
        int area[32]{};
        bool ok=chatIcons::render(size,[&](int i,int x,int y,int alpha){
            assert(alpha>=0 && alpha<=255);
            area[i]+=alpha;
            for(int k=0;k<int(std::size(messageIcons));++k)if(int(messageIcons[k].glyph)==i){
                auto& p=rgb[row*56+(56-size)/2+y][k*56+(56-size)/2+x];
                for(int c=0;c<3;c++)p[c]=(p[c]*(255-alpha)+((messageIcons[k].color>>(16-8*c))&255)*alpha)/255;
            }
        });
        assert(ok);
        for(auto icon:messageIcons)assert(area[int(icon.glyph)]>size*size*20);
        ++row;
    }
    auto f=fopen("icons.ppm","wb");
    assert(f);fprintf(f,"P6\n%d %d\n255\n",width,height);fwrite(rgb,1,sizeof rgb,f);fclose(f);
}
