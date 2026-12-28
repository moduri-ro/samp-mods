#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace links {
struct Match {size_t start,end; std::string url;};
inline std::string destination(std::string_view token) {
    std::string lower(token);
    for(char& c:lower) {
        if(c<=32 || c>=127 || c=='\\' || c=='"' || c=='<' || c=='>') return {};
        if(c>='A' && c<='Z') c+='a'-'A';
    }
    std::string_view s=lower;
    bool scheme=s.starts_with("https://") || s.starts_with("http://");
    if(scheme) s.remove_prefix(s.starts_with("https:")?8:7);
    auto host=s.substr(0,s.find_first_of("/?#"));
    auto dot=host.rfind('.');
    if(dot==host.npos || host.size()>253) return {};
    auto suffix=host.substr(dot+1);
    if(suffix.size()<2 || suffix.find_first_not_of("abcdefghijklmnopqrstuvwxyz")!=suffix.npos) return {};
    // Avoid turning filenames or dotted player names into bare website links.
    if(!scheme){
        constexpr std::string_view known=" com ro net org gg io eu info co uk dev app md ";
        auto name=host.starts_with("www.")?host.substr(4):host;
        if(known.find(" "+std::string(suffix)+" ")==known.npos &&
           name!="youtu.be" && name!="bit.ly" && name!="t.me")return {};
    }
    while(!host.empty()){
        auto part=host.substr(0,host.find('.'));
        if(part.empty() || part.size()>63 || part.front()=='-' || part.back()=='-' ||
           part.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-")!=part.npos) return {};
        if(part.size()==host.size()) break;
        host.remove_prefix(part.size()+1);
    }
    return (scheme?"":"https://")+std::string(token);
}
// Input is a validated destination. Store only the host, never a path or query.
inline std::string domain(std::string_view url){
    auto scheme=url.find("://");
    if(scheme!=url.npos)url.remove_prefix(scheme+3);
    std::string host(url.substr(0,url.find_first_of("/?#")));
    for(char& c:host)if(c>='A' && c<='Z')c+='a'-'A';
    if(host.starts_with("www.") && host.find('.',4)!=host.npos)host.erase(0,4);
    return host;
}
struct Ignored {
    std::vector<std::string> hosts;
    bool contains(std::string_view url)const{
        return !hosts.empty() && std::find(hosts.begin(),hosts.end(),domain(url))!=hosts.end();
    }
    void add(std::string_view url){
        if(!url.empty() && !contains(url))hosts.push_back(domain(url));
    }
    std::string encode()const{
        std::string out;
        for(auto& h:hosts){if(!out.empty())out+=',';out+=h;}
        return out;
    }
    void load(std::string_view text){
        hosts.clear();
        while(!text.empty()){
            auto end=text.find(',');
            auto h=text.substr(0,end);
            if(!destination("https://"+std::string(h)).empty())add(h);
            if(end==text.npos)break;
            text.remove_prefix(end+1);
        }
    }
};
inline Ignored ignored;
inline std::vector<Match> scan(std::string_view line,const Ignored& skip=ignored) {
    std::vector<Match> hits;
    constexpr std::string_view sep=" \t\r\n<>\"";
    for(size_t p=0;p<line.size();){
        auto begin=line.find_first_not_of(sep,p);
        if(begin==line.npos) break;
        p=line.find_first_of(sep,begin);
        auto word=line.substr(begin,p-begin);
        while(!word.empty() && std::string_view("([{'").find(word.front())!=word.npos){
            ++begin;word.remove_prefix(1);
        }
        while(!word.empty()){
            char c=word.back();
            if(c==')' && std::count(word.begin(),word.end(),'(')>=std::count(word.begin(),word.end(),')')) break;
            if(std::string_view(".,:;!?)]}'").find(c)==word.npos) break;
            word.remove_suffix(1);
        }
        if(word.find('.')==word.npos) continue;
        auto url=destination(word);
        if(!url.empty() && !skip.contains(url)) hits.push_back({begin,begin+word.size(),url});
    }
    return hits;
}
}
