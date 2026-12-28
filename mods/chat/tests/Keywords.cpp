#include "../src/Scrollback.h"
#include "../src/Options.h"
#include <cassert>
#include <cstdio>
using namespace channels;
int main(){
    static_assert(Keywords::count==composerOptions::channelCount);
    constexpr int words=1<<Keywords::keywordsIndex;
    assert(composerOptions::prefixes[composerOptions::index(words)][0]==0);
    assert(std::string_view(composerOptions::prefixes[composerOptions::index(1<<Keywords::helperIndex)])=="/e ");
    Scrollback history;
    assert(classify("NR [XO]CarebaBanateanul: Vrei sa ai parte",0xffffaa00)==32);
    assert(classify("NR [WG]Player: [...] next",0)==32);
    assert(classify("NR this is a sentence: example",0)==0);
    assert(classify("Helperul Alex a raspuns: test",0xffffaa00)==0);
    {
        Keywords rules;
        Entry line{};
        line.type=4;
        line.color=0x80ffaa00;
        strcpy_s(line.text,"{FFFFFF}Alert: test");
        assert(Keywords::add(rules.rules[0],"#FFAA00")==Keywords::Added);
        assert(Keywords::add(rules.rules[1],"#ffaa00 alert")==Keywords::Added);
        assert(Keywords::add(rules.rules[2],"#ffffff")==Keywords::Added);
        assert(rules.classifyEntry(line)==3);
        strcpy_s(line.text,"test");
        assert(rules.classifyEntry(line)==1);
        line.color=0xffffaa01;
        assert(rules.classifyEntry(line)==0);
    }
    Entry e{};
    e.type=4;
    auto push=[&](const char* text,const char* prefix=""){
        std::snprintf(e.text,sizeof e.text,"%s",text);
        std::snprintf(e.prefix,sizeof e.prefix,"%s",prefix);
        history.append(e);
    };
    push("SMS from Ann: Hi");
    push("DMV is hiring");
    push("Hello from Los {ff4400}SANTOS","[Dm] Alex:");
    push("Selling my INFERNUS!");
    auto& sms=history.keywords.rules[0];
    auto& list=history.keywords.rules[Keywords::keywordsIndex];
    assert(Keywords::add(sms," [DM] , message from , [dm] ")==Keywords::Added);
    assert(Keywords::add(sms,"[DM]")==Keywords::Duplicate);
    assert(Keywords::encode(sms)=="[dm],message from");
    assert(Keywords::add(list,"dm, Infernus,Los Santos")==Keywords::Added);
    Keywords::List loaded;
    assert(Keywords::add(loaded,Keywords::encode(list))==Keywords::Added && list==loaded);
    history.refilter();
    int ids[8]{};
    assert(history.page(words,8,ids)==2 && ids[0]==3 && ids[1]==2);
    assert(history.page(1,8,ids)==2 && ids[0]==2 && ids[1]==0);
    push("MESSAGE FROM Bob: hi");
    push("Not a DMZ or infernus_1");
    assert(history.page(1,8,ids)==3 && ids[0]==4);
    assert(history.page(words,8,ids)==2);
    assert(history.page(0,8,ids)==6);
    sms.clear(); list.erase(list.begin());
    history.refilter();
    assert(history.page(1,8,ids)==1 && ids[0]==0);
    assert(history.page(words,8,ids)==2);
    assert(Keywords::add(list,"new,"+std::string(41,'x'))==Keywords::Invalid && list.size()==2);
    assert(Keywords::add(list,"1,2,3,4,5,6,7,8,9,10")==Keywords::Added);
    assert(Keywords::add(list,"11")==Keywords::Full && list.size()==12);
    for(int i=0;i<5100;++i) push("Los Santos");
    history.refilter();
    assert(history.lines.size()==5000 && history.page(words,8,ids)==8);
    // Separate vs combined Admin (/a) and Helper (/e) staff tabs.
    history.reset();
    e={}; e.type=4;
    e.color=0xffe3c14a; strcpy_s(e.text,"(5) Admin Bob: hi"); history.append(e);
    e.color=0xffc6793e; strcpy_s(e.text,"10 | Helper: hi"); history.append(e);
    assert(history.page(64,8,ids)==1 && ids[0]==0);
    assert(history.page(2048,8,ids)==1 && ids[0]==1);
    history.combineStaff=true;
    history.refilter();
    assert(history.page(64,8,ids)==2 && ids[0]==1 && ids[1]==0);
    history.combineStaff=false;
    history.refilter();
    assert(history.page(64,8,ids)==1 && ids[0]==0);
    assert(history.page(2048,8,ids)==1 && ids[0]==1);
}
