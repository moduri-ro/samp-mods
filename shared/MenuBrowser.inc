// Included by Sidebar. Keep cross-ASI state numeric and scoped to the game window.
struct Setting { const char* owner; int tab; const char* name; };
static const Setting settings[]={
#include "MenuSearch.inc"
};
constexpr wchar_t groupsKey[]=L"Moduri.Menu.Folds.1", scrollKey[]=L"Moduri.Menu.Scroll.1";
constexpr wchar_t jumpKey[]=L"Moduri.Menu.Jump.1", timeKey[]=L"Moduri.Menu.JumpTime.1";
auto owner=[](const Entry& e){
    return e.plugin?e.plugin->info->id:e.title;
};
unsigned folds=Find::read(groupsKey);
if(!folds)folds=0x100u|(1u<<(page>=0?entries[page].group:General));
unsigned jump=Find::read(jumpKey);
if(jump && jump<=sizeof(settings)/sizeof(*settings) && page>=0){
    const auto& item=settings[jump-1];
    if(GetTickCount()-Find::read(timeKey)>2000)Find::save(jumpKey,0);
    else if(!_stricmp(owner(entries[page]),item.owner)){
        Find::highlight=item.name;
        Find::until=GetTickCount()+1950;
        Find::tab=item.tab;
        Find::save(jumpKey,0);
    }
}
ContentInset()=R;
box(0,74,R-1,922,0x990d0e12);
box(R-1,74,1,922,0x14ffffff);
static std::vector<detail::NavVertex2D> icons;
icons.clear();
int target=-1;
const bool flat=count<=2;
const bool field=hit(12,86,R-24,46);
const bool clear=field && hit(R-50,86,38,46) && !Find::query.empty();
if(clear && click)Find::query.clear();
const bool enter=Find::input(field,click);
const bool searching=!Find::query.empty();
PanelRect(dev,(offsetX+12)*u,(offsetY+86)*u,(R-24)*u,46*u,7*u,0xff22232c);
if(Find::focus)box(18,130,R-36,2,Accent);
auto fit=[&](ID3DXFont* f,const char* value,float width){
    std::string result=Label(value);
    RECT bounds{};
    Text(f,nullptr,result.c_str(),int(result.size()),&bounds,DT_CALCRECT|DT_SINGLELINE,0);
    if(bounds.right>width*u){
        while(result.size()>1 && bounds.right>(width-18)*u){
            result.pop_back();bounds={};
            Text(f,nullptr,result.c_str(),int(result.size()),&bounds,DT_CALCRECT|DT_SINGLELINE,0);
        }
        result+="...";
    }
    return result;
};
static bool prevFocus=false;
static std::string prevCaretQuery;
static DWORD caretTick=0;
if(Find::focus && (!prevFocus || prevCaretQuery!=Find::query)){
    caretTick=GetTickCount();
    prevCaretQuery=Find::query;
}
prevFocus=Find::focus;
std::string shown=searching?Find::query.substr(Find::query.size()>15?Find::query.size()-15:0):"Search (Ctrl+F)";
const DWORD searchCol=searching?ink:(Find::focus?0x809a9daa:dim);
text(smallFont,shown.c_str(),(Find::focus&&!searching)?28.f:24.f,86,R-76,46,searchCol);
if(Find::focus && (((GetTickCount()-caretTick)/530u)&1u)==0){
    float caretX=23.f;
    if(searching){
        RECT bounds{};
        Text(smallFont,nullptr,shown.c_str(),int(shown.size()),&bounds,DT_CALCRECT|DT_SINGLELINE,0);
        caretX=(std::min)(R-54.f,24.f+float(bounds.right)/u+2.f);
    }
    box(caretX,98,2,22,ink);
}
if(searching)text(font,"x",R-50,86,38,46,clear?ink:dim,true);
struct Row {int group,index,result;};
static std::vector<Row> list;
list.clear();
list.reserve(40);
if(searching){
    for(int j=0;j<count;++j){
        auto match=[&](const char* name){
            return Find::contains(name,Find::query.c_str()) || Find::contains(Label(name),Find::query.c_str());
        };
        if(match(entries[j].title))list.push_back({entries[j].group,j,-1});
        for(int k=0;k<int(sizeof(settings)/sizeof(*settings));++k)
            if(!_stricmp(owner(entries[j]),settings[k].owner) && match(settings[k].name))
                list.push_back({entries[j].group,j,k});
    }
    if(list.empty())text(smallFont,"No results",22,152,R-36,48,dim);
}else{
    for(int i=0;i<Categories;++i){
        if(!visible[i])continue;
        if(!flat && visible[i]>1){
            list.push_back({i,-1,-1});
            if(!(folds&(1u<<i)))continue;
        }
        for(int j=0;j<count;++j)if(entries[j].group==i)list.push_back({i,j,-1});
    }
}
const auto height=[&](const Row& r){return r.result>=0?62:flat||r.index<0||visible[r.group]==1?52:42;};
static int resultsOffset=0;
static std::string previousQuery;
if(previousQuery!=Find::query){resultsOffset=0;previousQuery=Find::query;}
int first=searching?resultsOffset:int(Find::read(scrollKey));
const int length=int(list.size());
int limit=length,room=812;
while(limit>0 && height(list[limit-1])<=room){room-=height(list[--limit]);}
first=(std::clamp)(first,0,(std::max)(0,length-1));
const bool overList=hit(0,140,R,856);
Find::save(L"Moduri.Menu.OverList.1",(overList && limit>0)?1u:0u);
const int wheelDelta=Find::ConsumeWheelDelta();
static int wheelAccum=0;
if(overList && limit>0){
    if(wheelDelta!=0){
        wheelAccum+=wheelDelta;
        while(wheelAccum>=60){first=(std::max)(0,first-1);wheelAccum-=60;}
        while(wheelAccum<=-60){first=(std::min)(limit,first+1);wheelAccum+=60;}
    }else{
        // Fallback: CPad::NewMouseControllerState wheelUp / wheelDown.
        auto wheel=reinterpret_cast<volatile unsigned char*>(0xB7341B);
        static bool held=false;
        int direction=int(wheel[1]!=0)-int(wheel[0]!=0);
        if(direction && !held)first=direction>0?(std::min)(limit,first+2):(std::max)(0,first-2);
        held=direction!=0;
    }
}else{
    wheelAccum=0;
}
if(first>0 && hit(0,138,R-1,20) && click){--first;click=false;}
if(first<limit && hit(0,970,R-1,26) && click){++first;click=false;}
// Some cursor implementations consume the wheel before drawing. Keep
// a draggable control available and never send a drag to a page underneath.
static bool draggingScroll=false;
if(!(GetAsyncKeyState(VK_LBUTTON)&0x8000) || !limit)draggingScroll=false;
if(limit>0){
    constexpr float track=812.f;
    float thumb=(std::max)(36.f,track*(length-limit)/length);
    if(click && hit(R-14,158,14,track))draggingScroll=true;
    if(draggingScroll){
        first=(std::clamp)(int(roundf((my/u-158-thumb/2)*limit/(track-thumb))),0,limit);
        click=false;
    }
    box(R-6,158,4,track,0x12ffffff);
    box(R-6,158+(track-thumb)*(std::min)(first,limit)/limit,4,thumb,draggingScroll?Accent:0x809a9daa);
}
if(searching)resultsOffset=first;
else Find::save(scrollKey,unsigned(first));
if(first>0)CategoryIcon(icons,7,(offsetX+R/2)*u,(offsetY+147)*u,u*.8f,dim);
if(first<limit)CategoryIcon(icons,8,(offsetX+R/2)*u,(offsetY+982)*u,u*.8f,dim);
float y=158;
for(int nrow=first;nrow<length;++nrow){
    const auto& r=list[nrow];
    const int i=r.group,j=r.index;
    const float h=float(height(r));
    if(y+h>970)break;
    const bool over=hit(0,y,R,h);
    if(j<0){
        if(over&&click)folds^=1u<<i;
        const bool open=(folds&(1u<<i))!=0;
        DWORD color=open||over?ink:0xffc9cbd4;
        if(over)box(0,y,R-1,h,0x0dffffff);
        CategoryIcon(icons,i,(offsetX+34)*u,(offsetY+y+26)*u,u,color);
        text(font,names[i],60,y,R-102,h,color);
        CategoryIcon(icons,open?7:8,(offsetX+R-30)*u,(offsetY+y+26)*u,u*.8f,over?ink:0xff777b88);
    }else{
        const bool on=j==page && r.result<0;
        const bool single=!flat && !searching && visible[i]==1;
        const float indent=flat||searching||single?0.f:33.f;
        if(on||over)box(indent,y,R-indent-1,h,on?0x1fff505e:0x10ffffff);
        if(indent || on)box(indent,y,2,h,on?Accent:0x1affffff);
        if(single)CategoryIcon(icons,i,(offsetX+34)*u,(offsetY+y+26)*u,u,on?Accent:dim);
        const float tx=single?60.f:indent+18;
        if(r.result>=0){
            text(smallFont,fit(smallFont,settings[r.result].name,R-30).c_str(),tx,y+3,R-30,29,over?Accent:ink);
            text(smallFont,entries[j].title,tx,y+30,R-28,26,dim);
        }else{
            ID3DXFont* itemFont=(flat||single)?font:smallFont;
            DWORD itemCol=on?Accent:(over?ink:(single?0xffc9cbd4:dim));
            text(itemFont,fit(itemFont,entries[j].title,R-tx-8).c_str(),tx,y,R-tx-8,h,itemCol);
        }
        if((over&&click)||(enter&&searching&&nrow==first)){
            target=j;
            if(searching){
                folds|=1u<<i;
                int rowIndex=0;
                for(int g=0;g<i;++g){
                    if(!visible[g])continue;
                    if(!flat && visible[g]>1){
                        ++rowIndex;
                        if(!(folds&(1u<<g)))continue;
                    }
                    rowIndex+=visible[g];
                }
                if(!flat && visible[i]>1)++rowIndex;
                for(int k=0;k<j;++k)if(entries[k].group==i)++rowIndex;
                Find::save(scrollKey,unsigned((std::max)(0,rowIndex-13)));
                Find::save(timeKey,GetTickCount());
                Find::save(jumpKey,unsigned(r.result+1));
                Find::query.clear();Find::focus=false;
            }
        }
    }
    y+=h;
}
Find::save(groupsKey,folds);
