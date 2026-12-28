#pragma once
#include "Channels.h"
#include <array>
#include <vector>
#include <algorithm>
#include <charconv>

namespace channels {
struct Keywords {
    static constexpr const char* keys[]={"SMS","Faction","WT","Ad","Whisper","Live","Staff","Anno","Clan","Marry","Keywords","Helper","Newbie"};
    static constexpr int count=int(std::size(keys)), limit=12, length=40;
    static constexpr int staffIndex=6, keywordsIndex=10, helperIndex=11;
    using List=std::vector<std::string>;
    std::array<List,count> rules;
    static int rgb(std::string_view term){
        if(term.size()<7 || term.front()!='#' || (term.size()>7 && term[7]!=' ')) return -1;
        unsigned value=0;
        auto end=term.data()+7;
        auto parsed=std::from_chars(term.data()+1,end,value,16);
        return parsed.ec==std::errc{} && parsed.ptr==end?int(value):-1;
    }
    static bool word(unsigned char c){
        return (c>='a'&&c<='z') || (c>='0'&&c<='9') || c=='_' || c>=128;
    }
    static bool matches(std::string_view text,std::string_view term){
        if(term.empty()) return false;
        for(size_t p=text.find(term);p!=text.npos;p=text.find(term,p+1)){
            size_t end=p+term.size();
            if(p && word(term.front()) && word(text[p-1])) continue;
            if(end<text.size() && word(term.back()) && word(text[end])) continue;
            return true;
        }
        return false;
    }
    enum Result {Added,Duplicate,Full,Invalid};
    static Result add(List& list,std::string_view input){
        List next=list;
        while(!input.empty()){
            auto pos=input.find(',');
            auto part=input.substr(0,pos);
            while(!part.empty() && part.front()==' ') part.remove_prefix(1);
            while(!part.empty() && part.back()==' ') part.remove_suffix(1);
            if(!part.empty()){
                auto term=plain(part);
                if(term.empty() || term.size()>length || term.find_first_of("\"\r\n\t")!=term.npos) return Invalid;
                if(std::find(next.begin(),next.end(),term)==next.end()){
                    if(next.size()>=limit) return Full;
                    next.push_back(term);
                }
            }
            if(pos==input.npos) break;
            input.remove_prefix(pos+1);
        }
        if(next.size()==list.size()) return Duplicate;
        list.swap(next);
        return Added;
    }
    static std::string encode(const List& list){
        std::string result;
        for(auto& term:list){
            if(!result.empty()) result+=',';
            result+=term;
        }
        return result;
    }
    unsigned classifyEntry(const Entry& e,bool combineStaff=false) const {
        unsigned bits=classify(e.message(),e.color);
        std::string text;
        for(int i=0;i<count;++i){
            if(rules[i].empty() || (bits&(1u<<i))) continue;
            for(std::string_view term:rules[i]){
                int color=rgb(term);
                if(color>=0){
                    if(color!=int(e.color&0xffffff)) continue;
                    if(term.size()==7){bits|=1u<<i;break;}
                    term.remove_prefix(8);
                }
                if(text.empty()) text=plain(copyText(e));
                if(matches(text,term)){bits|=1u<<i;break;}
            }
        }
        if(combineStaff && (bits&(1u<<helperIndex))) bits|=1u<<staffIndex;
        return bits;
    }
};
}
