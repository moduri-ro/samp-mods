#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <ctime>
#include <cassert>
#include <filesystem>
#include <fstream>
#include "../src/Scrollback.h"
#include "../src/Appearance.h"
#include "../src/CopyRequest.h"
#include "../src/RightPress.h"
using namespace channels;
History snapshot{};
uintptr_t owner=0;
bool dirty=false,saveLogs=false,resumeWithoutLogging=false;
#include "../src/SessionLog.h"
int main(){
    // Both paths see one press. Movement must not retarget a held button.
    RightPress press;
    press.begin({125,42},10);
    press.queued=false;press.handled=true;
    assert(!press.sample(true,{200,85},20));
    assert(!press.release({200,85},30) && press.handled && !press.queued);
    // Filtered down message, then a frame with no history geometry yet.
    assert(press.sample(true,{122,33},40));
    assert(!press.sample(true,{122,90},50) && press.queued && press.point.y==33);
    assert(!press.release({122,90},60) && press.queued && press.point.y==33);
    assert(!press.sample(false,{},70) && press.queued);
    assert(!press.sample(false,{},241) && !press.queued);
    // Click entirely between frames with only a release message delivered.
    assert(press.release({345,120},250) && press.queued && press.point.x==345);
    press.queued=false;
    assert(press.sample(true,{123,34},270));
    assert(!press.sample(false,{},290));
    assert(press.sample(true,{126,35},300) && press.point.x==126);
    assert(chatLook::showBar(0,true,0,true));
    assert(!chatLook::showBar(0,false,0,true));
    for(float scale:{.65f,1.f,1.8f}){
        for(int range:{0,1,125,4985}){
            for(int offset:{0,range/2,range}){
                auto b=chatLook::bar(390,scale,15,range,offset);
                assert(b.contains(28,6) && b.contains(20,396));
                assert(!b.contains(42,100) && !b.contains(28,397));
                float pointer=b.y+.7f*b.thumb;
                auto grip=b.grab(pointer);
                assert(b.offset(pointer,grip)==offset);
                assert(b.offset(-500,grip)==range && b.offset(900,grip)==0);
                if(range==125)assert(b.offset(201,b.grab(201))>=62 && b.offset(201,b.grab(201))<=63);
            }
        }
    }
    CopyRequest request;
    std::string source="original line";
    request.start(source,10);
    source="new line";
    int tries=0;
    auto busy=[&](const std::string& line){assert(line=="original line");return ++tries==3;};
    for(unsigned now:{10,11,30,31,50,51})request.pump(now,busy);
    assert(tries==3 && request.success && request.noticeUntil==1050 && request.text.empty());
    request.start("busy",200);
    for(unsigned now=200;now<=700;++now)request.pump(now,[](const auto&){return false;});
    assert(!request.success && request.text.empty() && request.noticeUntil>700);
    request.start("old",800);
    request.start("new",801);
    request.pump(801,[](const auto& line){return line=="new";});
    assert(request.success && request.text.empty());
    for(int mode=0;mode<=2;++mode){
        assert(chatLook::showBar(mode,false,1));
        assert(chatLook::showBar(mode,true,0)==(mode!=0));
        assert(chatLook::showBar(mode,false,0)==(mode==2));
    }
    for(int style=0;style<=3;++style){
        auto start=chatLook::arrival(style,0,20);
        assert(start.opacity==(style?0.f:1.f));
        assert((start.x>0)==(style==2) && (start.y>0)==(style==3));
        for(unsigned t=1;t<=chatLook::duration;++t){
            auto pose=chatLook::arrival(style,t,20);
            assert(pose.opacity>=start.opacity && pose.x<=start.x && pose.y<=start.y);
            start=pose;
        }
        assert(start.opacity==1 && !start.x && !start.y);
    }
    chatLook::SmoothScroll motion;
    motion.add(0,100);
    motion.add(100,300);
    assert(!motion.count);
    motion.add(300,300);
    assert(motion.pixels(300,32)==32 && motion.pixels(400,32)==16);
    motion.add(400,400);
    assert(motion.pixels(400,32)==48 && motion.pixels(500,32)==16);
    assert(motion.pixels(600,32)==0);
    motion={};
    for(int i=0;i<100;++i)motion.add(700,700);
    assert(motion.pixels(700,32)==128 && motion.pixels(900,32)==0);
    Entry entry{};
    entry.type=4;
    Scrollback split;
    entry.color=0xfff97804;
    strcpy_s(entry.text,"NR Alex: Bob vinde Bullet");
    split.append(entry);
    strcpy_s(entry.text,"... [/sms 1234]");
    split.append(entry);
    assert(split.lines.back().mask==40);
    split.refilter();
    assert(split.lines.back().mask==40);
    // Split /ad, /c, /f, /sms and 3-line continuations must stay in their channel tab.
    entry.color=0xff00ff00;
    strcpy_s(entry.text,"Ad by Tibi (0): Vand Infernus cu 2x hidden, 0 km, VIP, pret negociabil sau schimb pe Bullet cu diferenta din par");
    split.append(entry);
    assert(split.lines.back().mask==8);
    strcpy_s(entry.text,"... tea voastra, ofer detalii prin SMS.");
    split.append(entry);
    assert(split.lines.back().mask==8);
    strcpy_s(entry.text,"{00FF00}... a treia linie.");
    split.append(entry);
    assert(split.lines.back().mask==8);
    entry.color=0xffc2a2da;
    strcpy_s(entry.text,"[C] Member Tibi: un mesaj lung de clan");
    split.append(entry);
    assert(split.lines.back().mask==256);
    strcpy_s(entry.text,"... continuarea mesajului de clan.");
    split.append(entry);
    assert(split.lines.back().mask==256);
    // Different color must NOT inherit the previous line's channel.
    entry.color=0xffffffff;
    strcpy_s(entry.text,"... unrelated white line.");
    split.append(entry);
    assert(split.lines.back().mask==0);
    split.refilter();
    assert(split.lines[split.lines.size()-1].mask==0);
    assert(split.lines[split.lines.size()-2].mask==256);
    assert(split.lines[split.lines.size()-4].mask==8);
    entry.color=0;
    strcpy_s(entry.text,"Hi!");
    History next{};
    next.lines[99]=entry;
    updateHistory(next,1,1000);
    updateHistory(next,1,1100);
    assert(!scrollback.lines.back().received);
    assert(scrollback.lines.size()==1);
    next.lines[98]=entry;
    updateHistory(next,1,1200);
    assert(scrollback.lines.back().received==1200);
    assert(scrollback.scrollRange(15,true)==0);
    assert(scrollback.lines.size()==2);
    for(int i=1;i<=20000;++i){
        entry.time=i;
        strcpy_s(entry.text,i%2?"[SMS] Hello":"Hello");
        scrollback.append(entry);
    }
    assert(scrollback.lines.size()==5000 && scrollback.lines.front().entry.time==15001);
    int ids[30]{};
    assert(scrollback.scrollRange(15)==0);
    assert(scrollback.scrollRange(15,true)==4985);
    scrollback.offset=5000;
    assert(scrollback.page(0,15,ids)==15 && ids[14]==0);
    assert(scrollback.scrollRange(15)==4985);
    assert(scrollback.page(1,15,ids)==15 && ids[0]==4998);
    assert(scrollback.scrollRange(15,true)==2485);
    assert(scrollback.scrollRange(15)==0);
    scrollback.offset=120;
    scrollback.page(1,15,ids);
    assert(scrollback.scrollRange(15)==2485);
    int anchor=scrollback.lines[ids[0]].entry.time;
    strcpy_s(entry.text,"[SMS] new");
    scrollback.append(entry);
    scrollback.page(1,15,ids);
    assert(scrollback.lines[ids[0]].entry.time==anchor);
    strcpy_s(entry.text,"Connecting to 127.0.0.1:7777...");
    assert(!scrollback.append(entry));
    assert(scrollback.append(entry) && scrollback.lines.size()==1 && scrollback.offset==0);
    namespace fs=std::filesystem;
    auto dir=fs::temp_directory_path()/("chat-test-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    assert(!fs::exists(dir));
    for(int i=0;i<2;++i){
        assert(sessionLog.openIn(dir.wstring()));
        std::string line;
        SessionLog::format(line,entry);
        sessionLog.write(line);
        sessionLog.close();
    }
    int files=0;
    for(auto& f:fs::directory_iterator(dir)){
        std::ifstream in(f.path());
        std::string line;
        std::getline(in,line);
        assert(line.substr(11)==entry.text);
        ++files;
    }
    assert(files==2);
    // A full first row must not invalidate the snapshot or consume the next field.
    next={};
    auto& ad=next.lines[98];
    ad.type=4;
    std::string first="Anunt publicat de ";
    first.resize(141,'x');
    first+="...";
    memcpy(ad.text,first.data(),sizeof ad.text);
    memset(ad.reserved,'!',sizeof ad.reserved);
    next.lines[99].type=4;
    strcpy_s(next.lines[99].text,"... continued");
    for(const auto& row:next.lines) assert(valid(row));
    std::string log;
    SessionLog::format(log,ad);
    assert(log.substr(11)==first+"\r\n");
    updateHistory(next,2);
    assert(scrollback.lines.size()==2 && copyText(scrollback.lines.front().entry)==first);
    next.lines[97]=next.lines[98];
    next.lines[98]=next.lines[99];
    strcpy_s(next.lines[99].text,"After");
    updateHistory(next,2);
    updateHistory(next,2);
    assert(scrollback.lines.size()==3 && scrollback.lines[1].entry.message()=="... continued");
    assert(scrollback.lines.back().entry.message()=="After");
    puts("PASS: duplicate snapshots, 20000 lines, filtered paging, reconnect, separate files");
}
