using namespace composerOptions;
#include "Frame.h"
constexpr DWORD inputBackground=0xe01c1d21;
constexpr DWORD colors[]={0xffffffff,0xffffd54a,0xff5ab4ff,0xff4ade80,0xffff8a4c,0xff85e6ed,0xffacd960,0xffffbf58,0xffafd9fa,0xffcf96ff,0xffff91b7,0xff5cddbb,0xffe08b4f,0xffaaff94};
const char* title(int i) {
    const char* labels[]={"Chat","SMS",tr("Faction","Factiune"),"/WT",tr("Ad","Anunt"),tr("Whisper","Soapta"),"Live",combineStaff?"Staff":"Admin","Anno","Clan",tr("Marry","Cuplu"),tr("Keywords","Cuvinte"),"Helper","/N"};
    static_assert(std::size(labels)==channelCount+1 && std::size(colors)==std::size(labels));
    return i && !tabNames[i-1].empty()?tabNames[i-1].c_str():labels[i];
}
// Bits follow the corners clockwise from the top right.
void rounded(float x,float y,float w,float h,float r,DWORD color,int corners=15) {
    nav::detail::NavVertex2D v[32]{},edge[66]{};
    int n=0;
    for(int corner=0;corner<4;corner++){
        float radius=(corners&(1<<corner))?r:0;
        float cx=(corner<2?x+w-radius:x+radius),cy=(corner==0 || corner==3?y+radius:y+h-radius);
        for(int i=0;i<=6;++i) {
            float angle=(corner-1+i/6.f)*1.57079633f;
            float dx=cosf(angle),dy=sinf(angle);
            float px=(cx+radius*dx)*u-.5f,py=(cy+radius*dy)*u-.5f;
            float ax=radius?dx*.5f:0,ay=radius?dy*.5f:0;
            edge[2*n]=v[n]={px-ax,py-ay,0,1,color};
            edge[2*n+1]={px+ax,py+ay,0,1,color&0xffffff};
            ++n;
        }
    }
    nav::detail::BeginFlat(dev);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN,n-2,v,sizeof(v[0]));
    edge[n*2]=edge[0];edge[n*2+1]=edge[1];
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,n*2,edge,sizeof(edge[0]));
}
float measure(ID3DXFont* f,const char* s) {
    RECT r{};
    nav::Text(f,nullptr,s,-1,&r,DT_CALCRECT|DT_SINGLELINE,0);
    return r.right/(u*(u<=1.85f?2:1));
}
void composerLabel(ID3DXFont* f,const char* s,float x,float y,float w,float h,DWORD color,bool center=false) {
    if(u>1.85f) return label(f,s,x,y,w,h,color,center);
    auto a=nav::detail::GetOrBuildAtlas(f);
    if(!a) return;
    RECT rect{0,0,LONG(w*u*2),LONG(h*u*2)};
    auto& batch=nav::detail::GlyphBatch();
    batch.clear();
    nav::detail::EmitFastTextToBatch(batch,a,s,-1,rect,DT_SINGLELINE|DT_VCENTER|(center?DT_CENTER:0),color);
    if(batch.empty()) return;
    for(auto& v:batch) {
        v.x=roundf(x*u)+(v.x+.5f)*.5f-.5f;
        v.y=roundf(y*u)+(v.y+.5f)*.5f-.5f;
    }
    dev->SetTexture(0,a->tex);
    dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
    dev->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
    dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    dev->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
    dev->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
    dev->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
    dev->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
    dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(batch.size()/3),batch.data(),sizeof(batch[0]));
    nav::detail::BeginFlat(dev);
}
void panel(float x,float y,float w,float h) {
    for(int i=5;i>0;i--) rounded(x-i*2,y+9-i*2,w+i*4,h+i*4,9.f+i*2,0x10000000);
    rounded(x,y,w,h,9,0xfa36383c);
    rounded(x+1,y+1,w-2,h-2,8,0xff202226);
}
void selectTab(int value) {
    auto previous=prefixes[index(selected)];
    if(!current.text[0] || std::wstring_view(current.text)==std::wstring(previous,previous+strlen(previous)))
        tabClicks::replaceCommand(prefixes[index(value)]);
    selected=value;
    picker=false;
}
constexpr float pickerWidth=248;
bool expanded=false;
int additionalRows(){
    int rows=0;
    int active=visibleMask();
    for(int i=4;i<channelCount;i++) if(channelVisible(i+1) && (expanded || (active&(1<<i)))) ++rows;
    return rows;
}
float pickerHeight(){return 350.f+32*additionalRows();}
void channelPicker(float left,float top) {
    constexpr float w=pickerWidth;
    float h=pickerHeight();
    tabClicks::popup=tabClicks::bounds(left,top,w,h);
    panel(left,top,w,h);
    int shown=0;
    for(int i:order.ids) {
        if(!i || !channelVisible(i)) continue;
        if(i>4 && !expanded && !(mask&(1<<(i-1)))) continue;
        float y=top+6+32*shown++;
        bool hover=hit(left+6,y,w-12,32);
        int bit=1<<(i-1);
        if(hover && click){
            if(i==Keywords::keywordsIndex+1 && !(mask&bit) && scrollback.keywords.rules[i-1].empty()){
                keywordEditor::open(i-1);
                moreSettings=true;
                return;
            }
            if(selected==bit) selectTab(0);
            picker=true;
            mask^=bit;
            save();
        }
        bool on=(mask&bit)!=0;
        if(hover) rounded(left+6,y,w-12,32,6,0x14ffffff);
        rounded(left+15,y+13,6,6,3,colors[i]);
        const char* name=i==3 && tabNames[2].empty()?"Walkie Talkie":
            i==13 && tabNames[12].empty()?"Newbie":title(i);
        composerLabel(regular,name,left+30,y,105,32,0xffffffff);
        composerLabel(tiny,prefixes[i],left+34+measure(regular,name),y,60,32,0xff8a8f98);
        float x=left+w-43;
        rounded(x,y+8,28,16,8,on?0xff3fbf6a:0xff4a4e55);
        rounded(x+(on?14:2),y+10,12,12,6,0xffffffff);
    }
    top+=32*(shown-4);
    bool fold=hit(left+6,top+134,w-12,32);
    if(fold) rounded(left+6,top+134,w-12,32,6,0x14ffffff);
    composerLabel(regular,expanded?tr("Show enabled only","Doar cele active"):tr("More channels","Mai multe canale"),
                  left+15,top+134,w-52,32,0xffd0d5df);
    for(int j=-4;j<=4;j++)
        rounded(left+w-30+j,top+149+(expanded?1:-1)*(abs(j)-2),2,2,1,0xffccd1dc);
    if(fold && click) expanded=!expanded;
    top+=32;
    box(left+12,top+138,w-24,1,0x17ffffff);
    for(int row=0;row<3;row++) {
        float y=top+143+row*34;
        composerLabel(regular,row==2?tr("Chat lines","Linii chat"):row?tr("Text size","Marime text"):"Font",left+15,y,92,32,0xffffffff);
        auto value=row?std::to_string(row==2?pageLines:textSize):std::string(faces[face]);
        composerLabel(row?bold:tiny,value.c_str(),left+(row?102:62),y,row?76.f:116.f,32,0xffd9dce2,true);
        for(int i=0;i<2;i++) {
            float x=left+w-65+i*28;
            bool enabled=row==2?(i?pageLines<maxLines:pageLines>minLines):!row || (i?textSize<maxText:textSize>minText);
            bool over=enabled && hit(x,y+4,24,24);
            rounded(x,y+4,24,24,6,over?0xff575d66:enabled?0xff3d4149:0xff2e3137);
            DWORD fg=enabled?0xffffffff:0xff787d85;
            if(row) {
                box(x+7,y+15.25f,10,1.5f,fg);
                if(i) box(x+11.25f,y+11,1.5f,10,fg);
            } else {
                for(int j=-4;j<=4;j++)
                    rounded(x+11+(i?1:-1)*(2-abs(j)),y+15+j,2,2,1,fg);
            }
            if(over && click) {
                if(row==2) pageLines=std::clamp(pageLines+(i?1:-1),minLines,maxLines);
                else if(row) textSize+=i?1:-1;
                else face=(face+(i?1:fontCount-1))%fontCount;
                save();
            }
        }
    }
    float y=top+245;
    if(hit(left+6,y,w-12,32)) {
        rounded(left+6,y,w-12,32,6,0x14ffffff);
        if(click) toggleTimestamp();
    }
    composerLabel(regular,tr("Timestamps","Ora mesajelor"),left+15,y,140,32,0xffffffff);
    composerLabel(tiny,"14:32:08",left+131,y,70,32,0xffb5c2d4);
    rounded(left+w-43,y+8,28,16,8,current.timestamps?0xff3fbf6a:0xff4a4e55);
    rounded(left+w-43+(current.timestamps?14:2),y+10,12,12,6,0xffffffff);
    bool hover=hit(left+6,top+280,w-12,32);
    rounded(left+6,top+280,w-12,32,6,hover?0xff464951:0xff32353c);
    composerLabel(regular,tr("More settings","Mai multe setari"),left+15,top+280,w-40,32,0xffffffff);
    composerLabel(bold,">",left+w-32,top+280,18,32,0xffc7cad4,true);
    if(hover && click) moreSettings=true;
}
void inputBox(float x,float y,float w,float stripWidth,bool showCaret) {
    if(!draft.update(current.text,int(wcslen(current.text)))) return;
    rounded(x,y,w,44,8,inputBackground,stripWidth+9<=w?11:9);
    float left=x+13,right=x+w-13;
    int channel=index(selected);
    int length=int(wcslen(current.text)),skip=0;
    if(channel && prefixes[channel][0]) {
        std::string prefix=prefixes[channel];
        if(std::wstring_view(current.text).starts_with(std::wstring(prefix.begin(),prefix.end())) &&
           current.caret>=int(prefix.size()) && current.anchor>=int(prefix.size())) {
            skip=int(prefix.size());
            prefix.pop_back();
            float size=measure(bold,prefix.c_str())+16;
            rounded(left,y+11.5f,size,21,5,colors[channel]);
            composerLabel(bold,prefix.c_str(),left,y+11.5f,size,21,0xff111111,true);
            left+=size+8;
        }
    }
    if(length>90) {
        auto n=std::to_string(length)+"/128";
        float size=measure(tiny,n.c_str());
        composerLabel(tiny,n.c_str(),right-size,y,size+1,44,0xff7d828b);
        right-=size+8;
    }
    if(length==skip) composerLabel(hint,tr("Write a message...","Scrie un mesaj..."),left,y,right-left,44,0xff7d828b);
    int available=int((right-left)*u)-1;
    int offset=std::max(draft.prefix(skip),draft.prefix(current.caret)-available);
    int caret=draft.prefix(current.caret)-offset;
    int anchor=std::clamp(draft.prefix(current.anchor)-offset,0,available);
    if(anchor!=caret) box(left+std::min(anchor,caret)/u,y+10,abs(anchor-caret)/u,24,0xff4b6688);
    if(length>skip) draft.paint(left,y,offset,std::min(available,draft.prefix(length)+2-offset));
    if(showCaret && (GetTickCount()/530)%2==0) box(left+caret/u,y+11,1.25f,22,0xffd3d5da);
    drewEdit=true;
}
void gear(float x,float y,DWORD color) {
    for(int i=0;i<8;i++){
        float a=i*.78539816f;
        rounded(x+5*cosf(a)-1.15f,y+5*sinf(a)-1.15f,2.3f,2.3f,.6f,color);
    }
    rounded(x-4.8f,y-4.8f,9.6f,9.6f,4.8f,color);
    rounded(x-2.4f,y-2.4f,4.8f,4.8f,2.4f,0xff202226);
}
enum class ComposerMode { Interactive, Background, Preview };
void composer(float width,float height,ComposerMode mode) {
    const bool preview=mode==ComposerMode::Preview;
    const bool interactive=mode==ComposerMode::Interactive;
    auto r=current.rect;
    const int activeMask=visibleMask();
    float sizes[channelCount+1]{},total=34;
    for(int i=0;i<=channelCount;i++) if(!i || (chatDraw && current.mode && (activeMask&(1<<(i-1))))) {
        sizes[i]=measure(chip,title(i))+22+(i?10:0);
        total+=sizes[i];
    }
    // Leave room for the lower right curve beyond the gear when space permits.
    float x=r.left/u,y=r.top/u,w=std::min(std::max(560.f,total+14),width-x-6);
    if(w<340) return;
    if(preview || (editDraw && dialogOrigin(current.edit))) {
        if(chatDraw && current.mode) y=current.bottom/u+5;
        inputBox(x,y,w,total,interactive);
        if(drewEdit && interactive) tabClicks::field=tabClicks::bounds(x,y,w,44);
    }
    if(!preview) logComposer();
    float ty=drewEdit?y+44:r.bottom/u;
    tabClicks::active=interactive;
    Matches matches(current.text);
    auto& choice=tabClicks::choice;
    static std::wstring last;
    if(last!=current.text){choice=-1;last=current.text;}
    if(!interactive || picker || current.caret!=current.anchor || current.caret!=int(last.size())) matches.count=0;
    if(!matches.count) choice=-1;
    tabClicks::count=matches.count;
    int key=interactive?tabClicks::key:0;
    tabClicks::key=0;
    if(matches.count) {
        if(key==VK_DOWN) choice=(choice+1)%matches.count;
        if(key==VK_UP) choice=choice<=0?matches.count-1:choice-1;
        if(key==VK_TAB && choice<0) choice=0;
    } else if(key==VK_TAB && chatDraw && current.mode) selectTab(next(selected,activeMask));
    bool dots=total<=w+14*std::count_if(sizes,sizes+channelCount+1,[](float n){return n>0;});
    if(!dots) for(int i=1;i<=channelCount;i++) if(sizes[i]) {sizes[i]-=10;total-=10;}
    const float fit=std::min(1.f,(w-34)/(total-34));
    const int active=index(selected);
    auto top=[&](float h){
        if(ty+27+h<=height-4) return ty+27;
        if(y-h>=8) return y-h-4;
        return std::max(4.f,height-h-4);
    };
    float tx=x;
    float menuX=std::max(4.f,std::min(x+std::min(w,total)-34,width-pickerWidth-4));
    float menuY=top(pickerHeight());
    if(menuY<ty+23 && menuY+pickerHeight()>y && x+w+pickerWidth+10<=width)
        menuX=x+w+6;
    bool behindPicker=picker && hit(menuX,menuY,pickerWidth,pickerHeight());
    for(int i:order.ids) if(sizes[i]) {
        float tw=sizes[i]*fit;
        float pad=std::max(2.f,11-(sizes[i]-tw)*.5f);
        bool hover=!behindPicker && hit(tx,ty,tw,23),on=active==i;
        rounded(tx,ty,tw,23,8,0xeb141519,i?0:4);
        if(on) {
            // Clip the inset stripe to the left corner of the attached strip.
            int bottom=int(roundf((ty+23)*u));
            int thickness=std::max(1,int(roundf(2*u)));
            int right=int(roundf((tx+tw)*u));
            for(int j=0;j<thickness;j++) {
                float dy=8-(j+.5f)/u;
                float inset=i?0.f:8-sqrtf(64-dy*dy);
                float start=(tx+inset)*u;
                int first=int(ceilf(start));
                float py=float(bottom-j-1);
                nav::detail::FillRect(dev,float(first),py,float(right-first),1,colors[i]);
                if(!i) nav::detail::FillRect(dev,float(first-1),py,1,1,
                    (DWORD((first-start)*255)<<24)|0xffffff);
            }
        }
        if(i && dots) rounded(tx+pad,ty+8.5f,5,5,2.5f,colors[i]);
        composerLabel(chip,title(i),tx+pad+(i && dots?10:0),ty,tw-pad-(i && dots?10:0),22,on||hover?0xffffffff:0xff9aa0a9);
        if(interactive && hover && click) selectTab(i?1<<(i-1):0);
        tx+=tw;
    }
    bool over=!behindPicker && hit(tx,ty,34,23);
    rounded(tx,ty,34,23,8,0xeb141519,2);
    gear(tx+17,ty+11,over||picker?0xffffffff:0xff9aa0a9);
    if(drewEdit) chatFrame(x,y,w,tx+34-x,active?0x33000000|(colors[active]&0xffffff):0x2bffffff);
    if(preview)drewEdit=false;
    // Keep drewEdit in background mode so DXUT does not paint a second field.
    if(!interactive)return;
    if(over && click) {picker=!picker;matches.count=0;expanded=false;}
    tabClicks::strip=tabClicks::bounds(x,ty,tx+34-x,23);
    if(picker) channelPicker(menuX,menuY);
    else if(matches.count) {
        float h=12+32.f*matches.count,t=top(h);
        tabClicks::suggestions=tabClicks::bounds(x,t,330,h);
        panel(x,t,330,h);
        for(int i=0;i<matches.count;i++) {
            const auto& c=matches.items[i];
            float row=t+6+i*32;
            bool hover=hit(x+6,row,318,32);
            if(i==choice || hover) rounded(x+6,row,318,32,6,0x14ffffff);
            composerLabel(bold,c.name,x+15,row,300,32,0xffffffff);
            auto desc=measure(bold,c.name)>190?"":tr(c.en,c.ro);
            float size=measure(tiny,desc);
            composerLabel(tiny,desc,x+315-size,row,size+1,32,0xff8a8f98);
            if((hover && click) || (i==choice && (key==VK_TAB || key==VK_RETURN))){
                choice=-1;
                tabClicks::replaceCommand(std::string(c.name)+(key==VK_RETURN?"":" "));
                break;
            }
        }
    }
}
