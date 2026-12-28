namespace keywordEditor {
int channel=-1;
std::string input;
const char* error=nullptr;
bool submit=false,renaming=false;
void open(int i){
    channel=i;renaming=false;
    input.clear();
    submit=false;
    error=nullptr;
}
void loadRules(){
    for(int i=0;i<Keywords::count;++i){
        char value[1024]{};
        GetPrivateProfileStringA("TabNames",Keywords::keys[i],"",value,13,ini.c_str());
        tabNames[i]=value;
        GetPrivateProfileStringA("Keywords",Keywords::keys[i],"",value,sizeof value,ini.c_str());
        Keywords::add(scrollback.keywords.rules[i],value);
    }
}
bool commit(Keywords::List next){
    auto encoded=Keywords::encode(next);
    if(!WritePrivateProfileStringA("Keywords",Keywords::keys[channel],encoded.c_str(),ini.c_str())){
        error=tr("Cannot save Chat.ini","Nu pot salva Chat.ini");
        return false;
    }
    scrollback.keywords.rules[channel]=std::move(next);
    scrollback.refilter();
    dirty=true;
    error=nullptr;
    return true;
}
bool handle(HWND hwnd,UINT msg,WPARAM wp){
    if(channel<0 || !settings || GetForegroundWindow()!=hwnd) return false;
    if(nav::Find::focus)return msg==WM_KEYDOWN || msg==WM_CHAR;
    if(msg==WM_KEYDOWN){
        if(wp==VK_RETURN) submit=true;
        if(wp==VK_BACK){if(!input.empty()) input.pop_back();error=nullptr;}
        if(wp=='V' && (GetKeyState(VK_CONTROL)&0x8000) && OpenClipboard(hwnd)){
            if(auto data=GetClipboardData(CF_TEXT)){
                if(auto str=static_cast<const char*>(GlobalLock(data))){
                    size_t n=strnlen_s(str,std::min<size_t>(GlobalSize(data),122));
                    if(n+input.size()<=120 && n<GlobalSize(data)){
                        for(size_t i=0;i<n;++i) input+=str[i]<' ' && str[i]>=0?' ':str[i];
                        error=nullptr;
                    }else error=tr("Paste up to 120 characters","Lipeste maximum 120 de caractere");
                    GlobalUnlock(data);
                }
            }
            CloseClipboard();
        }
        return true;
    }
    if(msg==WM_CHAR){
        if(wp>=32 && wp!=127){
            char c=char(wp);
            if(IsWindowUnicode(hwnd)){
                wchar_t ch=wchar_t(wp);
                if(WideCharToMultiByte(CP_ACP,0,&ch,1,&c,1,nullptr,nullptr)!=1) return true;
            }
            if(input.size()<120){input+=c;error=nullptr;}
            else error=tr("Press Enter before adding more","Apasa Enter pentru a continua");
        }
        return true;
    }
    return msg==WM_KEYUP;
}
void draw(float x,float w){
    static constexpr const char* examples[][2]={
        {"[DM]","Message from"},{"[Police]","[Department]"},{"[Radio]","Walkie Talkie"},
        {"[Market]","For sale"},{"[Whisper]","whispers to you"},{"NR","Interview with"},
        {"[Staff]","[Admin]"},{"[Alert]","Server notice"},{"[Guild]","[Crew]"},
        {"[Couple]","[Marriage]"},{"Infernus","Los Santos"},{"[Helper]","Helper"},{"* Newbie ","#AAFF94"}
    };
    static_assert(std::size(examples)==Keywords::count);
    const int bit=1<<channel;
    auto& list=scrollback.keywords.rules[channel];
    const bool custom=channel==Keywords::keywordsIndex;
    label(ui,custom?tr("Keywords","Cuvinte cheie"):channelDesc(channel),x,36,w-110,36,ink);
    if(button(tr("Back","Inapoi"),x+w-100,39,100)){open(-1);return;}
    if(renaming){
        label(ui,tr("Tab name","Nume tab"),x,128,w,44,ink);
        box(x,184,w,56,0xff292a30);
        box(x,239,w,2,nav::Accent);
        label(ui,(input+"|").c_str(),x+12,184,w-24,56,ink);
        label(caption,tr("Up to 12 characters. Enter to save.","Maximum 12 caractere. Enter pentru salvare."),x,256,w,36,muted);
        bool reset=button(tr("Use original name","Nume initial"),x,325,220);
        if(reset || submit || button(tr("Save","Salveaza"),x+232,325,220,true)){
            submit=false;
            auto first=input.find_first_not_of(' ');
            auto name=first==input.npos?std::string{}:input.substr(first,input.find_last_not_of(' ')-first+1);
            if(reset) name.clear();
            if(!reset && (name.empty() || name.size()>12 || name.find_first_of("\r\n\"")!=name.npos))
                error=tr("Enter a name of 1 to 12 characters.","Scrie un nume de 1-12 caractere.");
            else if(!WritePrivateProfileStringA("TabNames",Keywords::keys[channel],reset?nullptr:name.c_str(),ini.c_str()))
                error=tr("Cannot save Chat.ini","Nu pot salva Chat.ini");
            else {tabNames[channel]=name;open(-1);return;}
        }
        if(error) label(caption,error,x,384,w,32,nav::Accent);
        return;
    }
    label(ui,tr("Show tab","Arata tab-ul"),x,88,w-148,48,ink);
    for(int i=0;i<2;++i){
        if(button(i?"ON":"OFF",x+w-140+i*72,97,68,bool(mask&bit)==bool(i))){
            if(i) mask|=bit; else mask&=~bit;
            save();
        }
    }
    label(caption,custom?tr("Show lines matching any word or phrase below.","Afiseaza mesajele cu oricare dintre expresiile de jos."):
        tr("These matches are added to the built-in rules.","Aceste expresii completeaza regulile existente."),x,150,w,28,ink);
    label(caption,tr("Separate words, phrases or colors with commas.","Separa prin virgule cuvinte, expresii sau culori."),x,176,w,24,muted);
    label(caption,tr("Right-click > Copy color   /   #RRGGBB or #RRGGBB NR","Click dreapta > Copiaza culoarea   /   #RRGGBB NR"),x,199,w,24,muted);
    label(caption,tr("Examples  /  Click to try one","Exemple  /  Apasa pentru a incerca"),x,224,w,28,muted);
    for(int i=0;i<2;++i) if(button(examples[channel][i],x+230*i,258,222)){
        input=examples[channel][i];error=nullptr;
    }
    auto literal=[&](std::string_view text,float y,float width,bool editing){
        RECT r{LONG((x+10)*u),LONG((menuY+y)*u),LONG((x+width-10)*u),LONG((menuY+y+38)*u)};
        if(text.empty() && editing) label(caption,tr("Type here...","Scrie aici..."),x+10,y,width-20,38,muted);
        RECT size{};
        if(editing){
            while(!text.empty()){
                size={};
                caption->DrawTextA(nullptr,text.data(),int(text.size()),&size,DT_SINGLELINE|DT_CALCRECT,0);
                if(size.right<r.right-r.left-4) break;
                text.remove_prefix(1);
            }
            if((GetTickCount()/500)%2==0) box(x+10+size.right/u,y+9,1,20,ink);
        }
        if(!text.empty()) caption->DrawTextA(nullptr,text.data(),int(text.size()),&r,DT_SINGLELINE|DT_VCENTER,ink);
    };
    box(x,312,w-100,38,0xff252630);
    box(x,349,w-100,1,nav::Accent);
    literal(input,312,w-100,true);
    if(button(tr("Add","Adauga"),x+w-90,316,90) || submit){
        submit=false;
        auto next=list;
        switch(Keywords::add(next,input)){
            case Keywords::Added:
                if(commit(std::move(next))){
                    input.clear();
                    if(!(mask&bit)){mask|=bit;save();}
                }
                break;
            case Keywords::Full:error=tr("Maximum 12 entries per tab","Maximum 12 expresii pe fila");break;
            case Keywords::Invalid:error=tr("Use 1-40 characters without quotes","Foloseste 1-40 de caractere fara ghilimele");break;
            default:error=tr("Enter a new word or phrase","Scrie o expresie noua");break;
        }
    }
    label(caption,error?error:tr("Enter to add  /  Ctrl + V to paste","Enter pentru a adauga  /  Ctrl + V pentru lipire"),x,356,w,30,error?nav::Accent:muted);
    auto heading=std::string(tr("Saved rules","Reguli salvate"))+"   "+std::to_string(list.size())+" / 12";
    label(ui,heading.c_str(),x,402,w,34,ink);
    if(list.empty()) label(caption,tr("No custom matches yet","Nu ai adaugat cuvinte inca"),x,450,w,36,muted);
    for(int i=0;i<int(list.size());++i){
        float y=440+35.f*i;
        box(x,y+34,w,1,0x24ffffff);
        int color=Keywords::rgb(list[i]);
        literal(list[i],y,w-(color>=0?130:110),false);
        if(color>=0) box(x+w-124,y+12,14,14,0xff000000|color);
        if(button(tr("Remove","Sterge"),x+w-100,y+4,100)){
            auto next=list;
            next.erase(next.begin()+i);
            commit(std::move(next));
            break;
        }
    }
    if(button(tr("Done","Gata"),x,866,w)) open(-1);
    label(caption,tr("Saved in Chat.ini  /  Esc to go back","Salvat in Chat.ini  /  Esc pentru inapoi"),x,898,w,22,muted,true);
}
}
