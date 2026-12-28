#pragma once
// The common rail follows the Chat panel while dragging.
bool chatWindow(float width,float height,bool pressed,float& left,float& top){
    using Tab=nav::ModuriTab;
    constexpr float W=900,H=996,foot=44;
    constexpr DWORD dark=0xf2111217;
    if(nav::TrackWindow(width*u,height*u,u,mx*u,my*u,pressed,click))click=false;
    left=nav::WindowX(width*u,u)/u;
    top=nav::WindowY(height*u,u)/u;
    const char* backLabel=tr("ESC  Back to game","ESC  Inapoi in joc");
    const char* resetLabel=tr("Reset Chat to defaults","Resetare setari Chat");
    const char* saveLabel=tr("Saved automatically","Salvat automat");
    auto measure=[&](const char* s){
        RECT b{};
        nav::Text(caption,nullptr,s,int(strlen(s)),&b,DT_CALCRECT|DT_SINGLELINE,0);
        return ceilf(float(b.right)/u);
    };
    constexpr float padX=24.f, gap=26.f;
    const float backW=measure(backLabel);
    const float resetW=measure(resetLabel);
    const float saveW=measure(saveLabel);
    const float footW=std::min(888.f,padX+backW+gap+resetW+gap+saveW+padX);

    rounded(left,top,W,H,12,dark,11);
    rounded(left,top+H,footW,foot,10,dark,6);
    box(left,top+74,W,1,0x14ffffff);
    box(left+12,top,W-24,1,0x24ffffff);
    box(left,top+12,1,H-12,0x24ffffff);
    box(left+W-1,top+12,1,H-24,0x24ffffff);
    box(left+footW,top+H-1,W-footW-12,1,0x24ffffff);
    box(left,top+H,1,foot-10,0x24ffffff);
    box(left+footW-1,top+H,1,foot-10,0x24ffffff);
    box(left+10,top+H+foot-1,footW-20,1,0x24ffffff);
    rounded(left+24,top+18,38,38,9,nav::Accent,15);
    label(groupFont,"M",left+24,top+18,38,38,ink,true);
    label(windowTitle,"Chat",left+78,top,280,74,ink);
    for(int i=0;i<2;++i){
        float x=left+W-147+i*47;
        bool active=nav::Romanian()==(i==0);
        if(active || hit(x,top+21,46,32)) rounded(x,top+21,46,32,6,active?nav::Accent:0x20ffffff,15);
        label(caption,i?"EN":"RO",x,top+21,46,32,active?ink:muted,true);
        if(click && hit(x,top+21,46,32)) nav::SetRomanian(i==0);
    }
    if(hit(left+W-48,top+15,44,44) && click){closeMenu();return false;}
    label(ui,"x",left+W-48,top+15,44,44,hit(left+W-48,top+15,44,44)?ink:muted,true);
    float bottom=top+H;
    float fx=left+padX;
    auto action=[&](const char* text,float w){
        bool over=hit(fx-10.f,bottom,w+20.f,foot);
        label(caption,text,fx,bottom,w+4.f,foot,over?nav::Accent:0xffd0d5df,false);
        fx+=w+gap;
        return over && click;
    };
    if(action(backLabel,backW)){closeMenu();return false;}
    if(action(resetLabel,resetW)){
        for(auto& name:tabNames) name.clear();
        WritePrivateProfileStringA("TabNames",nullptr,nullptr,ini.c_str());
        composerOptions::order.load({});chatEnabled=saveLogs=emoji=showCopyColor=showInsert=true;combineStaff=false;dirty=true;
        iconMask=defaultIcons;
        links::ignored.hosts.clear();
        messageAnimation=scrollbarMode=0;
        factionCommand=staffCommand=0;mask=15;face=1;textSize=17;pageLines=15;tabScale=110;applyStaffMode();save();
        keywordEditor::open(-1);arranging=guide=fontOpen=false;click=false;
    }
    label(caption,saveLabel,fx,bottom,saveW+4.f,foot,0xffb9bbc6,false);

    // The shared sidebar consumes wheel events. Route list input first.
    float listX=left+nav::ContentInset()+(W-nav::ContentInset()-544)/2;
    orderWheel=arranging && keywordEditor::channel<0 && !guide &&
        hit(listX,top+74+orderScroll.top,544,orderScroll.height)?nav::Find::ConsumeWheelDelta():0;
    return !nav::Sidebar(dev,ui,caption,Tab::Count,mx*u,my*u,click,u,closeMenu,false,left,false,true,top) && settings;
}
