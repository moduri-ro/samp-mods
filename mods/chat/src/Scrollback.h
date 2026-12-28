#pragma once
#include "Keywords.h"
#include <algorithm>
#include <deque>
namespace channels {
struct Scrollback {
    struct Line {Entry entry;unsigned mask;unsigned long long received;};
    static constexpr int limit=5000;
    std::deque<Line> lines;
    int offset=0,channel=0;
    bool connecting=false,combineStaff=false;
    Keywords keywords;
    unsigned classifyLine(const Entry& e,const Line* previous) const {
        unsigned bits=keywords.classifyEntry(e,combineStaff);
        // bugged-samp's SendLongMessage prefixes overflow with "... " in the same base color.
        // Carry the parent line's channel bits onto every continuation row across all tabs.
        if(previous && !e.prefix[0] && (previous->entry.color&0xffffff)==(e.color&0xffffff) &&
           (e.message().starts_with("... ") || plain(e.message()).starts_with("... "))){
            bits|=previous->mask;
        }
        return bits;
    }
    void refilter(){
        const Line* previous=nullptr;
        for(auto& line:lines){
            line.mask=classifyLine(line.entry,previous);
            previous=&line;
        }
        offset=0;
    }

    // The native chat shifts left on append. Compare the longest surviving
    // suffix, including timestamps and duplicate lines, before taking the tail.
    static int added(const History& old,const History& next){
        if(!memcmp(old.lines,next.lines,sizeof old.lines)) return 0;
        for(int shift=1;shift<100;shift++){
            if(!memcmp(&old.lines[99],&next.lines[99-shift],sizeof(Entry)) &&
               !memcmp(old.lines+shift,next.lines,(100-shift)*sizeof(Entry))) return shift;
        }
        return 100;
    }
    void reset(){lines.clear();offset=0;connecting=false;}
    bool append(const Entry& e,unsigned long long received=0){
        bool split=false;
        if(!e.prefix[0] && e.type!=2){
            auto text=plain(e.message());
            if(text.starts_with("connecting to ") && text.ends_with("...")){
                split=connecting;
                if(split) reset();
                connecting=true;
            }
        }
        unsigned mask=classifyLine(e,lines.empty()?nullptr:&lines.back());
        if(offset && (!channel || (mask&channel))) ++offset;
        lines.push_back({e,mask,received});
        if(lines.size()>limit) lines.pop_front();
        return split;
    }
    // Skip the filtered history scan at the live edge unless the thumb is requested.
    int scrollRange(int size,bool includeLive=false) const {
        if(!offset && !includeLive)return 0;
        int total=channel ? int(std::count_if(lines.begin(),lines.end(),
            [this](const Line& line){return (line.mask&channel)!=0;})) : int(lines.size());
        return std::max(0,total-size);
    }
    int page(int filter,int size,int* ids){
        if(channel!=filter){offset=0;channel=filter;}
        int seen=0,count=0;
        for(int i=int(lines.size())-1;i>=0 && count<size;--i){
            if(filter && !(lines[i].mask&filter)) continue;
            if(seen++>=offset) ids[count++]=i;
        }
        if(count<size && offset){
            offset=std::max(0,seen-size);
            return page(filter,std::min(size,seen),ids);
        }
        return count;
    }
};
}
