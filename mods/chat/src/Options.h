#pragma once
#include <string_view>
#include <string>
#include <vector>
#include <algorithm>
#include <charconv>
#include <array>
namespace composerOptions {
struct OrderScroll {
    static constexpr int top=170,pitch=57,capacity=(870-top)/pitch,height=capacity*pitch;
    int first=0,partial=0,limit=0;
    float grip=-1;
    void layout(int count){
        limit=std::max(0,count-capacity);
        first=std::clamp(first,0,limit);
        if(!limit){partial=0;grip=-1;}
    }
    void wheel(int delta){
        partial+=delta;
        first=std::clamp(first-partial/120,0,limit);
        partial%=120;
    }
    void reveal(int row){
        first=std::clamp(first,std::max(0,row-capacity+1),std::min(row,limit));
    }
    float thumb()const{return float(height*capacity)/(capacity+limit);}
    float position()const{return top+first*float(height)/(capacity+limit);}
    void drag(float y){
        float rows=(y-grip-top)*(capacity+limit)/height;
        first=int(std::clamp(rows,0.f,float(limit))+.5f);
    }
};
constexpr int minText=10, maxText=40, defaultText=17, minLines=5, maxLines=30;
// Zero signals invalid input. Native font presets are relative to the default,
// so repeating the same command always produces the same size.
inline int parseSize(std::string_view args,bool font){
    while(!args.empty() && (args.front()==' ' || args.front()=='\t'))args.remove_prefix(1);
    while(!args.empty() && (args.back()==' ' || args.back()=='\t'))args.remove_suffix(1);
    if(!args.empty() && args.front()=='+'){
        args.remove_prefix(1);
        if(!args.empty() && args.front()=='-')return 0;
    }
    if(args.empty())return 0;
    int n=0;
    const auto end=args.data()+args.size();
    auto result=std::from_chars(args.data(),end,n);
    if(result.ec!=std::errc{} || result.ptr!=end)return 0;
    if(!font)return n>=minLines && n<=maxLines?n:0;
    if(n>=-3 && n<=5)return defaultText+2*n;
    return n>=minText && n<=maxText?n:0;
}
struct Command { const char *name,*en,*ro; };
constexpr Command commands[]={
    {"/mods","mod settings","setari moduri"},{"/sms","private message","mesaj privat"},
    {"/me","RP action","actiune RP"},{"/park","park vehicle","parcheaza masina"},
    {"/paintball","join paintball","intra in paintball"},{"/skin","change skin","schimba skin"},
    {"/sett","time","ora"},{"/setw","weather","vreme"},
    {"/fontsize","text size 10-40","marime text 10-40"},
    {"/pagesize","chat lines 5-30","randuri chat 5-30"}
};
inline const char* prefixes[]={"","/sms ","/f ","/wt ","/ad ","/w ","/news ","/a ","/anno ","/c ","/y ","","/e ","/n "};
constexpr int channelCount=sizeof(prefixes)/sizeof(*prefixes)-1;
inline int index(int selected) {
    for(int i=1;i<=channelCount;i++) if(selected==(1<<(i-1))) return i;
    return 0;
}
// Store stable channel IDs. Zero is always the main Chat tab.
struct TabOrder {
    static constexpr int defaultOrder[channelCount]={1,2,3,4,5,6,7,12,8,9,10,11,13};
    std::array<int,channelCount+1> ids{};
    TabOrder(){load({});}
    void load(std::string_view value){
        int used=0,n=1;
        auto append=[&](int id){
            if(id<1 || id>channelCount || (used&(1<<id))) return;
            used|=1<<id;
            ids[n++]=id;
        };
        while(!value.empty()){
            const auto part=value.substr(0,value.find(','));
            int id=0;
            auto result=std::from_chars(part.data(),part.data()+part.size(),id);
            if(result.ec==std::errc{} && result.ptr==part.data()+part.size()) append(id);
            if(part.size()==value.size()) break;
            value.remove_prefix(part.size()+1);
        }
        for(int id:defaultOrder) append(id);
    }
    std::string encode() const {
        std::string out;
        for(int i=1;i<=channelCount;++i){
            if(i>1) out+=',';
            out+=std::to_string(ids[i]);
        }
        return out;
    }
    int adjacent(int pos,int step,int mask) const {
        for(int i=pos+step;i>0 && i<=channelCount;i+=step)
            if(mask&(1<<(ids[i]-1))) return i;
        return 0;
    }
    bool move(int pos,int step,int mask){
        if(pos<1 || pos>channelCount || (step!=1 && step!=-1) || !(mask&(1<<(ids[pos]-1)))) return false;
        int other=adjacent(pos,step,mask);
        if(!other) return false;
        std::swap(ids[pos],ids[other]);
        return true;
    }
};
inline TabOrder order;
inline int next(int selected,int mask) {
    int id=index(selected);
    int pos=int(std::find(order.ids.begin(),order.ids.end(),id)-order.ids.begin());
    int after=order.adjacent(pos,1,mask);
    return after?1<<(order.ids[after]-1):0;
}
// Persist only the command verb. Never keep parameters, recipients or drafts.
inline std::string verb(std::wstring_view input){
    if(input.empty() || input.front()!=L'/') return {};
    std::string out="/";
    for(wchar_t c:input.substr(1)){
        if(c==L' ' || c==L'\t') break;
        if(c>='A' && c<='Z') c+=32;
        if(out.size()>32 || !((c>='a'&&c<='z') || (c>='0'&&c<='9') || c=='_' || c=='-')) return {};
        out+=char(c);
    }
    return out.size()>1?out:"";
}
struct HistoryItem {std::string name;int uses;};
struct Usage {
    std::vector<HistoryItem> recent;
    void record(std::string name){
        if(name.empty()) return;
        int uses=1;
        for(auto it=recent.begin();it!=recent.end();++it) if(it->name==name){
            uses=std::min(it->uses+1,9999);
            recent.erase(it);
            break;
        }
        recent.insert(recent.begin(),{name,uses});
        if(recent.size()>64) recent.pop_back();
    }
    std::string encode() const {
        std::string out;
        for(auto& item:recent) out+=item.name+":"+std::to_string(item.uses)+",";
        return out;
    }
    void load(std::string_view s){
        recent.clear();
        while(!s.empty() && recent.size()<64){
            auto end=s.find(',');
            if(end==s.npos) break;
            auto pair=s.substr(0,end);
            s.remove_prefix(end+1);
            auto colon=pair.find(':');
            if(colon==pair.npos) continue;
            auto name=pair.substr(0,colon);
            if(name.empty() || verb(std::wstring(name.begin(),name.end()))!=name) continue;
            int n=0;
            auto stop=pair.data()+pair.size();
            auto parsed=std::from_chars(pair.data()+colon+1,stop,n);
            if(parsed.ptr==stop && n>0 && n<=9999) recent.push_back({std::string(name),n});
        }
    }
};
inline Usage usage;
struct PendingCommand {
    std::string name;
    unsigned started=0;
    void clear(){name.clear();}
    void begin(std::wstring_view input,unsigned now){
        name=verb(input);
        started=now;
    }
    bool finish(bool typing,unsigned now){
        if(name.empty()) return false;
        if(now-started>1500){clear();return false;}
        // SA-MP can close the editor on key release, several frames after Enter.
        if(typing) return false;
        usage.record(name);
        clear();
        return true;
    }
};
struct Matches {
    Command items[5]{};
    int count=0;
    explicit Matches(std::wstring_view value) {
        if(value.empty() || value.front()!=L'/' || value.size()>33) return;
        int ranks[5]{};
        auto add=[&](Command c,int rank){
            std::string_view name=c.name;
            if(value.size()>=name.size()) return;
            for(size_t j=0;j<value.size();++j){
                wchar_t ch=value[j];
                if(ch>='A' && ch<='Z') ch+=32;
                if(ch!=name[j]) return;
            }
            int pos=0;
            for(int i=0;i<count;i++){
                if(name==items[i].name) return;
                if(ranks[i]>=rank) ++pos;
            }
            if(pos>=5) return;
            count=std::min(count+1,5);
            for(int i=count-1;i>pos;--i){items[i]=items[i-1];ranks[i]=ranks[i-1];}
            items[pos]=c;ranks[pos]=rank;
        };
        int age=0;
        for(auto& item:usage.recent){
            Command c{item.name.c_str(),"recent","recent"};
            for(auto& known:commands) if(item.name==known.name){c=known;break;}
            add(c,std::min(item.uses,12)*4+std::max(0,16-age++));
        }
        for(auto& c:commands) add(c,0);
    }
};
}
