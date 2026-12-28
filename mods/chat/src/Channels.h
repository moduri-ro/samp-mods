#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <cstring>

namespace chatEmoji {
inline char match(std::string_view s,size_t p){
    if(p+2>s.size()) return 0;
    auto pair=s.substr(p,2);
    if(pair==":)") return 6;
    if(pair==":D") return 7;
    if(pair==";)") return 8;
    if(pair==":(") return 9;
    if(pair=="<3") return 10;
    return 0;
}
}

namespace channels {
// SA-MP can use every byte of a fixed-width field on a split message.
template<size_t N> inline std::string_view field(const char (&s)[N]) {
    auto end=static_cast<const char*>(std::memchr(s,0,N));
    return {s,end?size_t(end-s):N};
}
#pragma pack(push,1)
struct Entry {
    int32_t time;
    char prefix[28], text[144], reserved[64];
    int32_t type;
    uint32_t color,prefixColor;
    std::string_view sender() const {return field(prefix);}
    std::string_view message() const {return field(text);}
};
struct History {
    int32_t page;
    uint32_t last;
    int32_t mode;
    char padding[290];
    int32_t bottom;
    Entry lines[100];
};
#pragma pack(pop)
static_assert(sizeof(Entry)==252 && sizeof(History)==25506);
inline bool valid(const Entry& e) {
    return !e.type || e.type==2 || e.type==4 || e.type==8;
}
inline int tag(std::string_view s) {
    if(s.size()<8 || s[0]!='{' || s[7]!='}') return -1;
    int rgb=0;
    for(int i=1;i<=6;++i) {
        int c=s[i], lo=c|32;
        if(c>='0' && c<='9') rgb=rgb*16+c-'0';
        else if(lo>='a' && lo<='f') rgb=rgb*16+lo-'a'+10;
        else return -1;
    }
    return rgb;
}
// Atlas slots 5-10 belong to the URL marker and emoji.
enum class Badge : unsigned { None, Ad, Government, News, Live, Sms=11, Faction, Radio,
    Whisper, Admin, Anno, Clan, Marry, Keywords, Helper, Newbie,
    AdminCommand, Report, Event, Warning, Tip, Gift, Quit, Sanction, Money, Last=Money };
struct MessageIcon {Badge glyph;unsigned color;};
// Same bit order as channels, followed by separate News and Government switches.
constexpr MessageIcon messageIcons[]={
    {Badge::Sms,0xffffd54a},{Badge::Faction,0xff5ab4ff},{Badge::Radio,0xff4ade80},
    {Badge::Ad,0xff65e59d},{Badge::Whisper,0xff85e6ed},{Badge::Live,0xffff6778},
    {Badge::Admin,0xffff6464},{Badge::Anno,0xffafd9fa},{Badge::Clan,0xffcf96ff},
    {Badge::Marry,0xffff91b7},{Badge::Keywords,0xff5cddbb},{Badge::Helper,0xffe9ad72},
    {Badge::Newbie,0xffaaff94},{Badge::News,0xffffac62},{Badge::Government,0xff8ad9ff},
    {Badge::AdminCommand,0xffffcd50},{Badge::Report,0xffff6978},{Badge::Event,0xffae99ff},
    {Badge::Warning,0xffff944d},{Badge::Tip,0xffffe480},
    {Badge::Gift,0xffffa4ce},{Badge::Quit,0xff93c8ff},{Badge::Sanction,0xffff7869},
    {Badge::Money,0xff5ce68a}
};
constexpr unsigned allIcons=(1u<<std::size(messageIcons))-1;
static_assert(unsigned(Badge::Last)<32);
constexpr unsigned defaultIcons=8|32|128|8192|16384|(15u<<20);
inline std::string plain(std::string_view raw) {
    std::string text;
    text.reserve(raw.size());
    while(!raw.empty()) {
        if(tag(raw)>=0) {raw.remove_prefix(8); continue;}
        char c=raw.front();
        text+=c>='A' && c<='Z'?char(c+32):c;
        raw.remove_prefix(1);
    }
    return text;
}
inline Badge staffBadge(std::string_view s,unsigned rgb){
    // report.inc sends "^ name", then prefixes that same buffer with "^^ ".
    if(rgb==0xb40404){
        for(auto prefix:{"[all] ","^^ ","^ "})
            if(s.starts_with(prefix))s.remove_prefix(std::strlen(prefix));
    }
    if(rgb==0xe1e42e && s.starts_with("admin ") && s.find(" is now spectating ")!=s.npos &&
       (s.ends_with("(reported for dm).") || s.ends_with("(reported for being stuck).")))
        return Badge::Report;
    if(rgb==0xd8bfd8){
        auto space=s.find(' ');
        if(space>0 && space<=24){
            auto action=s.substr(space+1);
            for(auto verb:{"accepted ","closed ","deleted "})
                if(action.starts_with(verb)){s=action.substr(std::strlen(verb));break;}
        }
    }
    if(s.starts_with("report from ") && s.find(", level ")!=s.npos && s.find("]: ")!=s.npos)
        return Badge::Report;
    auto digits=[](std::string_view& text){
        auto end=text.find_first_not_of("0123456789");
        if(!end || end==text.npos)return false;
        text.remove_prefix(end);
        return true;
    };
    if(rgb==0xb40404){
        auto space=s.find(' ');
        if(space && space<=24 && s.substr(space).starts_with(" [")){
            s.remove_prefix(space+2);
            if(digits(s) && (s=="] is stuck." || s.starts_with("] was reported for dm by ") ||
               s.starts_with("] was reported for cheating: ")))return Badge::Report;
        }
        return Badge::None;
    }
    // Anti-cheat alerts have a numeric player ID (and usually level) before the warning.
    bool summary=s.starts_with("cheat: ");
    if(summary)s.remove_prefix(7);
    else if(s.starts_with("(n) "))s.remove_prefix(4);
    else if(s.starts_with("* "))s.remove_prefix(2);
    // anticheat.inc money cheat alert has no space before [user:ID].
    auto space=s.find(' ');
    if(auto tagPos=s.find("[user:"); tagPos>0 && tagPos<=24 && (space==s.npos || tagPos<space)){
        auto rest=s.substr(tagPos+6);
        if(digits(rest) && rest.starts_with("] may be possible be using money cheats."))
            return Badge::Warning;
    }
    if(!space || space>24)return Badge::None;
    if(!s.substr(space).starts_with(" (")){
        // sampcac.inc: "%s is using %s, warnings: %d" (COLOR_ADMWARNING)
        if(rgb==0x8c0000 && s.substr(space).starts_with(" is using ") && s.find(", warnings: ")!=s.npos)
            return Badge::Warning;
        return Badge::None;
    }
    s.remove_prefix(space+2);
    if(!digits(s))return Badge::None;
    if(summary)return s.starts_with(") may be cheating. cheat warnings: ")?Badge::Warning:Badge::None;
    // bac_v3.inc wallbang alert: "* %s (%d) hit %s (%d) in the %s (%d) with a %s through object %d from %.2fm."
    if(s.starts_with(") hit ") && s.find(") in the ")!=s.npos &&
       s.find(" with a ")!=s.npos && s.find(" through object ")!=s.npos &&
       s.find(" from ")!=s.npos && s.ends_with("m."))
        return Badge::Warning;
    // anticheat.inc proxy/vpn alert (COLOR_ADMWARNING)
    if((rgb==0x8c0000 || !rgb) &&
       (s.starts_with(") is probably using a proxy/vpn.") || s.starts_with(") got kicked for using a proxy/vpn.")))
        return Badge::Warning;
    if(s.starts_with(", lvl "))s.remove_prefix(6);
    else if(s.starts_with(", level "))s.remove_prefix(8);
    else return Badge::None;
    return digits(s) && (s.starts_with(") may be cheating: ") || s.starts_with(") may be cheating @ ") ||
        s.starts_with(") may be doing c-bug.") ||
        s.starts_with(") may be using rapid fire ") ||
        s.starts_with(") may be using aimbot ") ||
        s.starts_with(") may be using some shitty car troller - ") ||
        s.starts_with(") may be using rapid-exit to vehicle ") ||
        (s.starts_with(") may be server advertising (word found ") && s.ends_with("):")))
        ?Badge::Warning:Badge::None;
}
inline Badge badge(std::string_view raw,unsigned color) {
    auto text=plain(raw);
    std::string_view s=text;
    while(!s.empty() && s.front()==' ') s.remove_prefix(1);
    const unsigned rgb=color&0xffffff;
    auto has=[&](std::string_view part){return s.find(part)!=s.npos;};
    if(rgb==0xa9c4e4){
        if(s.starts_with("((") && (has("giftbox: ") || has(" from the giftbox") || has(" din giftbox")))return Badge::Gift;
        if(s.ends_with(" has left the server.") || s.ends_with(" has timed out from the server (crash).") ||
           s.ends_with(" has been kicked or banned from the server.") ||
           (has(" from your group has disconnected (") && s.ends_with(").")))return Badge::Quit;
    }
    if(s.starts_with("[box] ") && has(" opened a ") && has(" box and won "))return Badge::Gift;
    if(rgb==0xc2a2da && s.starts_with("*") && ((has(" opened a ") && has(" box and won ")) ||
       (has(" a deschis un ") && has(" box si a castigat "))))return Badge::Gift;
    if(rgb==0xffff00 && s.starts_with("*") && ((has(" won ") && s.ends_with(" from the giftbox.")) ||
       s.ends_with("(won from the giftbox).")))return Badge::Gift;
    if(s.starts_with("($) ") && (has(" has transfered $") || has(" has transferred $") || has(" traded his car (")))return Badge::Money;
    if(rgb==0x4dad2b && ((s.starts_with("(-) you have transferred $") && has(" into ")) ||
       (s.starts_with("(+) ") && has(" has transferred $") && has(" into your account."))))return Badge::Money;
    if(rgb==0xffd700 && ((s.starts_with("you have deposited $") && has(" into your bank account.")) ||
       (s.starts_with("you have withdrawn $") && has(" from your bank account.")) ||
       s.starts_with("your current bank account balance is: $")))return Badge::Money;
    if(rgb==0xffffff && ((s.starts_with("you have paid $") && has(" to ")) ||
       (has(" has paid you $") && s.find(':')==s.npos)))return Badge::Money;
    if(rgb==0xc2a2da && has(" takes out $") && has(" in cash, and hands it to "))return Badge::Money;
    if((s.starts_with("quitbot: ") && has(" left the game")) ||
       (s.starts_with("liveplayer ") && s.ends_with(" has disconnected.")))return Badge::Quit;
    if((rgb==0xff6347 || s.starts_with("admbot: ") || s.starts_with("ban: ") ||
        s.starts_with("ip ban: ") || s.starts_with("kick: ") || s.starts_with("warn: ")) &&
       (has(" has been banned by ") || has(" has been kicked by ") || has(" has been warned by ") ||
        has(" was kicked by ") || has(" was banned by ") || has(" was warned by ")))return Badge::Sanction;
        if(s.starts_with("ad by ") || s.starts_with("[ad]") || s.starts_with("anunt:")) return Badge::Ad;
    if(s.starts_with("------ government announcement (")) return Badge::Government;
    if(s.starts_with("liveplayer ") || s.starts_with("question from ") || s.starts_with("intrebare de la ") ||
       (s.starts_with("nr ") && (color&0xffffff)==0x9acd32)) return Badge::Live;
    if(s.starts_with("[news]")) return Badge::News;
    if(s.starts_with("nr ")){
        auto end=s.find(": ",3);
        if((color&0xffffff)==0xf97804 ||
           (end!=s.npos && end>3 && end<=27 && s.find_first_of(" \t:",3)==end))
            return Badge::News;
    }
    if(s.starts_with("admcmd: "))return Badge::AdminCommand;
    if(s.starts_with("[event] "))return Badge::Event;
    if(s.starts_with("warning: ") || s.starts_with("admwarn: ") ||
       s.starts_with("admwarning: "))return Badge::Warning;
    if(s.starts_with("tip: "))return Badge::Tip;
    return staffBadge(s,color&0xffffff);
}
inline int iconIndex(Badge original,unsigned bits,unsigned enabled){
    // A trade report is still News. Disabling News must not turn it into an ad.
    if(original!=Badge::None)
        for(int i=0;i<int(std::size(messageIcons));++i)
            if(messageIcons[i].glyph==original){
                if(enabled&(1u<<i))return i;
                if(i<15)return -1;
                break;
            }
    for(int i=0;i<13;++i)if(bits&enabled&(1u<<i))return i;
    return -1;
}
inline std::string insertText(std::string_view text){
    std::string result;
    for(unsigned char c:text)result+=c<32 || c==127?' ':char(c);
    return result;
}
inline std::string copyText(const Entry& e) {
    std::string out;
    for(std::string_view s:{e.sender(),e.message()}) {
        if(!out.empty() && !s.empty() && out.back()!=' ') out+=' ';
        while(!s.empty()){
            if(tag(s)>=0){s.remove_prefix(8);continue;}
            out+=s.front();
            s.remove_prefix(1);
        }
    }
    return out;
}
// Input is already lowercase and stripped of SA-MP color tags. Only inspect
// the body, so a reporter named Vinde or a nickname like Cumparator won't match.
inline bool nrTrade(std::string_view s){
    if(!s.starts_with("nr "))return false;
    auto end=s.find_first_of(" \t:",3);
    if(end==s.npos || end<=3 || end>27 || !s.substr(end).starts_with(": "))return false;
    s.remove_prefix(end+2);
    auto word=[](unsigned char c){
        return (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c>=128;
    };
    for(size_t i=0;i<s.size();){
        if(!word(s[i])){++i;continue;}
        size_t start=i++;
        while(i<s.size() && word(s[i]))++i;
        auto token=s.substr(start,i-start);
        if(token=="vinde" || token=="cumpara" || token=="cump\xe3r\xe3" ||
           token=="cump\xc4\x83r\xc4\x83")return true;
    }
    return false;
}
inline unsigned classify(std::string_view raw,unsigned color) {
    auto text=plain(raw);
    std::string_view s=text;
    while(!s.empty() && s.front()==' ') s.remove_prefix(1);
    if(s.empty()) return 0;
    unsigned rgb=color&0xffffff;
    // bugged-samp/newbie.inc sends private staff replies in yellow.
    if((rgb==0xaaff94 || rgb==0xffff00) && s.find(": ")!=s.npos){
        if((rgb==0xaaff94 && s.starts_with("* newbie ")) ||
            s.starts_with("* helper ") || s.starts_with("* admin "))return 4096;
    }
    if(s.starts_with("[y] ") && s.find(": ",4)!=s.npos) return 512;
    if(s.starts_with("> pm from ") || s.starts_with("(( pm sent to ")) return 1;
    if(s.starts_with("(/w) ") || s.starts_with("you whisper to ")) return 16;
    if((rgb==0x8d8dff || rgb==0xff3535) && s.starts_with("*") && s.find(": ")!=s.npos) return 2;
    if(rgb==0xe3c14a && s.starts_with("(") && s.find(") admin ")!=s.npos) return 64;
    if(rgb==0xc6793e && s.find(" | ")!=s.npos && s.find(": ")!=s.npos) return 2048;
    if(rgb==0xafd9fa && s.starts_with("(( ") && s.find(" says: ")!=s.npos) return 128;
    auto mark=badge(s,color);
    if(mark==Badge::Live) return 32;
    if(mark==Badge::News) return nrTrade(s)?(8|32):32;
    if(s.starts_with("sms from ") || s.starts_with("sms to ") || s.starts_with("pm from ") ||
       s.starts_with("pm to ") || s.starts_with("sms sent ") || s.starts_with("pm sent ") ||
       s.starts_with("[sms]") || s.starts_with("[pm]") || s.starts_with("sms de la ")) return 1;
    if(s.starts_with("[clan]") || s.starts_with("[c]") || s.starts_with("clan motd:")) return 256;
    if(s.starts_with("[f]") || s.starts_with("[r]") || s.starts_with("[d]")) return 2;
    if(s.starts_with("[wt]") || s.starts_with("(wt)") || s.starts_with("wt:")) return 4;
    if(s.starts_with("[wt ")) {
        auto end=s.find_first_not_of("0123456789",4);
        if(end>4 && end<s.size() && s[end]==']') return 4;
    }
    if(s.starts_with("ad by ") || s.starts_with("[ad]") || s.starts_with("anunt:")) return 8;
    switch(color&0xffffff) {
        case 0x2295b5: case 0x27d0d5: return 2;
        case 0xf97804: return 32;
    }
    return 0;
}
}
