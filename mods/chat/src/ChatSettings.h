#pragma once
// Local to the draggable Chat window. All positions are relative to its content area.
void chatSettings(float x,float w){
    enum Page { Look, Channels, Advanced };
    static int page=Channels;
    static bool iconsOpen=false;
    if(nav::Find::tab>=0)iconsOpen=false;
    constexpr DWORD dim=0xff9a9daa,line=0x12ffffff;
    const float right=x+w;
    auto widthOf=[](ID3DXFont* f,const char* text){
        RECT bounds{};
        f->DrawTextA(nullptr,text,-1,&bounds,DT_CALCRECT|DT_SINGLELINE,0);
        return ceilf(bounds.right/u);
    };
    const char* tabs[]={tr("Look","Aspect"),tr("Channels","Canale"),tr("Advanced","Avansat")};
    const bool findEditor=nav::Find::tab==Channels && nav::Find::matches("Rename, reorder and filter");
    page=nav::SettingsRows::tabStrip(dev,ui,x*u,menuY*u,w*u,tabs,3,page,mx*u,(menuY+my)*u,click,u);
    if(click && hit(x,0,w,74)){fontOpen=false;click=false;}
    auto row=[&](float y,const char* title,const char* detail=nullptr){
        if(nav::Find::matches(title))box(x,y,w,78,0x26ff505e);
        label(ui,title,x,y,w-154,detail?47.f:78.f,ink);
        if(detail) label(caption,detail,x,y+41,w-122,24,dim);
        box(x,y+77,w,1,line);
    };
    auto choice=[&](float left,float y,float width,const char* text,bool active){
        return nav::SettingsRows::choice(dev,caption,text,active,left*u,(menuY+y+19)*u,width*u,40*u,
            fontOpen?-1.f:mx*u,(menuY+my)*u,click,u);
    };
    auto pair=[&](float y,int current,const char* first,const char* second,float width=60.f){
        if(choice(right-width*2-4,y,width,first,current==0)) return 0;
        if(choice(right-width,y,width,second,current==1)) return 1;
        return current;
    };
    auto onOff=[&](float y,bool value){
        return pair(y,value,tr("Off","Oprit"),tr("On","Pornit"))!=int(value);
    };
    auto link=[&](float y,const char* text){
        bool hover=hit(x,y,w,78);
        if(hover) box(x,y,w,77,0x0dffffff);
        label(ui,text,x,y,w-32,78,hover||nav::Find::matches(text)?nav::Accent:ink);
        label(ui,">",right-22,y,22,78,dim,true);
        box(x,y+77,w,1,line);
        return hover && click;
    };
    if(page!=Channels)arranging=false;
    if(page!=Look)iconsOpen=false;
    if(iconsOpen){
        if(button(tr("< Back","< Inapoi"),x,92,96)){iconsOpen=false;return;}
        label(ui,tr("Message icons","Iconite mesaje"),x+114,88,w-114,38,ink);
        label(caption,tr("Choose icons independently of visible tabs.","Alege iconitele separat de tab-urile vizibile."),x,135,w,34,dim);
        static std::vector<ChatAtlas::Vertex> previews;
        previews.clear();
        bool ready=atlas.preparePreview(std::clamp(int(24*u+.5f),12,64));
        const float col=(w-14)*.5f;
        const char* labels[]={"SMS / PM",tr("Faction","Factiune"),"Walkie Talkie",
            tr("Ads /ad","Anunturi /ad"),tr("Whisper","Soapta"),"Live","Admin","/anno",
            "Clan",tr("Marry","Cuplu"),tr("Keywords","Cuvinte"),"Helper","Newbie /n",
            tr("News / NR","Stiri / NR"),tr("Government","Guvern"),"AdmCmd",tr("Reports","Raportari"),
            tr("Events","Evenimente"),tr("Warnings","Avertismente"),tr("Tips","Sfaturi"),
            "Giftbox / Box",tr("Disconnects","Deconectari"),tr("Ban / Kick / Warn","Ban / Kick / Warn"),
            tr("Transfers / Pay","Transferuri / Pay")};
        static_assert(std::size(labels)==std::size(messageIcons));
        for(int i=0;i<int(std::size(labels));++i){
            float l=x+(i%2)*(col+14),y=176+(i/2)*51.f;
            bool hover=hit(l,y,col,47);
            unsigned bit=1u<<i;
            if(hover && click){iconMask^=bit;dirty=true;save();}
            bool on=(iconMask&bit)!=0;
            rounded(l,y+menuY,col,47,8,hover?0xff30303b:0xff20212a,15);
            float check=l+col-34;
            rounded(check,y+menuY+14,20,20,4,on?nav::Accent:0xff636573,15);
            if(!on)rounded(check+2,y+menuY+16,16,16,3,0xff20212a,15);
            else{
                for(int k=0;k<5;++k)box(check+4+k,y+23+k,2,2,ink);
                for(int k=0;k<8;++k)box(check+8+k,y+27-k,2,2,ink);
            }
            label(caption,labels[i],l+53,y,col-92,47,on?ink:muted);
            if(ready)atlas.previewIcon(previews,messageIcons[i],(l+26)*u,(menuY+y+24)*u);
        }
        nav::detail::DrawGlyphBatch(dev,atlas.preview,previews);
        if(button(tr("Select all","Toate"),x,795,126)){iconMask=allIcons;dirty=true;save();}
        if(button(tr("Clear all","Niciuna"),x+136,795,126)){iconMask=0;dirty=true;save();}
        if(button(tr("Defaults","Implicite"),right-126,795,126)){iconMask=defaultIcons;dirty=true;save();}
        return;
    }
    if(page==Channels){
        // Fixed placement keeps the editor visible even with long custom names.
        if(findEditor){arranging=true;movedTab=0;}
        bool show=choice(x,64,174,tr("Show tabs","Afisare tab-uri"),!arranging);
        bool edit=choice(x+180,64,w-180,tr("Reorder / Rename / Filters","Ordine / Redenumire / Filtre"),arranging);
        if(show || edit){arranging=edit;movedTab=0;click=false;}
        if(arranging){tabOrderMenu(x,w);return;}
        label(caption,tr("Click a channel to show or hide its tab.","Apasa pe un canal pentru a afisa sau ascunde tab-ul."),x,136,w,28,dim);
        constexpr DWORD dots[]={0xffffd54a,0xff5ab4ff,0xff4ade80,0xffff8a4c,0xff7fe7ff,
            0xffff6bb3,0xffff6464,0xffc58bff,0xffb8c0cc,0xffff9ecb,0xffe9d66b,0xffe08b4f,0xffaaff94};
        static_assert(std::size(dots)==Keywords::count);
        float left=x,y=178;
        for(int pos=1;pos<=Keywords::count;++pos){
            int id=composerOptions::order.ids[pos],bit=1<<(id-1);
            if(!channelVisible(id)) continue;
            const char* text=title(id);
            float width=std::min((w-10)*.5f,widthOf(ui,text)+52);
            if(left+width>right){left=x;y+=54;}
            bool over=hit(left,y,width,44);
            if(over && click){
                if(id==Keywords::keywordsIndex+1 && !(mask&bit) && scrollback.keywords.rules[id-1].empty()){
                    keywordEditor::open(id-1);
                    return;
                }
                mask^=bit;save();
            }
            bool on=(mask&bit)!=0;
            rounded(left,menuY+y,width,44,8,on?0xff262732:over?0xff555866:0xff2e2f34,15);
            if(!on) rounded(left+1.4f,menuY+y+1.4f,width-2.8f,41.2f,7,over?0xff202129:0xff111217,15);
            rounded(left+16,menuY+y+17,9,9,4.5f,on?dots[id-1]:0xff555866,15);
            label(ui,text,left+34,y,width-39,44,on||over?ink:0xff8b8e9b);
            left+=width+10;
        }
        y+=60;
        if(mask&2){
            row(y,tr("Faction sends with","Comanda pentru factiune"));
            int next=pair(y,factionCommand,"/f","/r");
            if(next!=factionCommand){factionCommand=next;save();}
            y+=78;
        }
        constexpr int staffBit=1<<Keywords::staffIndex, helperBit=1<<Keywords::helperIndex;
        if((mask&(staffBit|helperBit)) || combineStaff){
            row(y,tr("Staff tabs","Tab-uri staff"));
            int next=pair(y,combineStaff?1:0,tr("Separate","Separate"),tr("Combined","Unite"),106.f);
            if(next!=(combineStaff?1:0)){
                combineStaff=next==1;
                if(combineStaff && (mask&helperBit)){
                    mask|=staffBit;
                    if(selected==helperBit) selected=staffBit;
                }
                applyStaffMode();
                save();
            }
            y+=78;
        }
        if(combineStaff && (mask&staffBit)){
            row(y,tr("Staff sends with","Comanda pentru staff"));
            int next=pair(y,staffCommand,"/a","/e");
            if(next!=staffCommand){staffCommand=next;save();}
        }
    }else if(page==Look){
        row(78,tr("Custom chat","Chat personalizat"),tr("Turn off to use the original SA-MP chat","Opreste pentru a folosi chatul original SA-MP"));
        if(onOff(78,chatEnabled)){
            chatEnabled=!chatEnabled;
            if(!chatEnabled){
                sessionLog.close();pendingVerb.clear();selected=0;picker=false;
                scrollback.reset();owner=0;resumeWithoutLogging=true;drewChat=drewEdit=false;
            }
            save();
        }
        row(156,tr("Chat font","Font chat"));
        if(choice(right-303,156,100,"Classic",face==4)){face=4;save();}
        if(choice(right-199,156,70,"Arial",face==1)){face=1;save();}
        bool other=face!=4 && face!=1;
        choice(right-125,156,125,other?faces[face]:tr("More...","Altele..."),other);
        bool showFonts=click && hit(right-125,175,125,40);
        row(234,tr("Text size","Marime text"));
        if(choice(right-164,234,52,"-",false)){textSize=std::max(composerOptions::minText,textSize-1);save();}
        choice(right-108,234,52,std::to_string(textSize).c_str(),false);
        if(choice(right-52,234,52,"+",false)){textSize=std::min(composerOptions::maxText,textSize+1);save();}
        row(312,tr("Tab size","Marime tab-uri"));
        for(int i=0;i<5;++i){
            int pct=90+10*i;
            if(choice(right-346+i*70,312,66,(std::to_string(pct)+"%").c_str(),pct==tabScale)){
                tabScale=pct;save();
            }
        }
        row(390,nav::Label("New messages"));
        const char* effects[]={tr("Off","Oprit"),nav::Label("Fade"),nav::Label("Slide"),nav::Label("Rise"),tr("Smooth","Fluid")};
        for(int i=0;i<5;++i){
            if(choice(right-366+i*74,390,70,effects[i],messageAnimation==i)){
                messageAnimation=i;dirty=true;save();
            }
        }
        row(468,nav::Label("Left scrollbar"));
        const char* modes[]={nav::Label("Auto"),nav::Label("Chat open"),nav::Label("Always")};
        for(int i=0;i<3;++i){
            if(choice(right-332+i*112,468,108,modes[i],scrollbarMode==i)){
                scrollbarMode=i;dirty=true;save();
            }
        }
        if(!fontOpen && link(546,tr("Message icons","Iconite mesaje")))iconsOpen=true;
        if(showFonts) fontOpen=!fontOpen;
        if(fontOpen){
            box(right-226,219,226,6+fontCount*36,0xff111217);
            for(int i=0;i<fontCount;++i)
                if(button(faces[i],right-223,222+i*36.f,220,face==i)){
                    face=i;save();fontOpen=false;
                }
            if(click && !showFonts) fontOpen=false;
        }
    }else{
        row(78,tr("Save chat logs","Salveaza istoricul"),sessionLog.failed?tr("Cannot write log","Eroare la salvare"):
            tr("One file per session in SAMP / chatlog","Un fisier pe sesiune in SAMP / chatlog"));
        if(onOff(78,saveLogs)){saveLogs=!saveLogs;sessionLog.close();save();}
        row(156,tr("Emoji in chat","Emoji in chat"));
        if(onOff(156,emoji)){emoji=!emoji;dirty=true;save();}
        row(234,tr("Copy color","Copiaza culoarea"),tr("Show in the right-click menu","Afiseaza in meniul de click dreapta"));
        if(onOff(234,showCopyColor)){showCopyColor=!showCopyColor;save();}
        row(312,tr("Insert into chat","Insereaza in chat"),tr("Right-click to insert text without sending","Click dreapta pentru a insera text fara trimitere"));
        if(onOff(312,showInsert)){showInsert=!showInsert;save();}
        if(link(390,tr("Keyboard shortcuts","Comenzi rapide"))) guide=true;
        auto& hosts=links::ignored.hosts;
        if(!hosts.empty()){
            static int first=0;
            int count=int(hosts.size());
            first=std::clamp(first,0,((count-1)/6)*6);
            label(ui,tr("Auto-linking disabled for","Fara linkuri automate pentru"),x,476,w-188,48,ink);
            if(first>0 && button("<",right-176,485,42))first-=6;
            if(first+6<count && button(">",right-42,485,42))first+=6;
            auto range=std::to_string(first/6+1)+" / "+std::to_string((count+5)/6);
            label(caption,range.c_str(),right-134,485,92,30,muted,true);
            for(int i=first;i<std::min(first+6,count);++i){
                float y=534.f+54*(i-first);
                label(caption,hosts[i].c_str(),x,y,w-144,46,ink);
                if(button(tr("Enable links","Activeaza linkuri"),right-150,y+8,150)){
                    hosts.erase(hosts.begin()+i);
                    dirty=true;save();break;
                }
            }
        }
    }
}
