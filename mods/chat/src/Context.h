namespace tabClicks {
void drawContext(float width,float height){
    if(IsRectEmpty(&contextButton))traceRight("menu","visible",contextPoint);
    bool link=!contextURL.empty();
    const char* stopLinking=tr("Stop auto-linking this domain","Nu mai crea linkuri pentru domeniu");
    float w=std::min(width-8,link?std::max(342.f,measure(regular,stopLinking)+36.f):246.f);
    static std::vector<std::string> lines;
    static std::string last;
    static float lastWidth=0,lastScale=0;
    if(last!=contextURL || w!=lastWidth || lastScale!=u){
        last=contextURL;lastWidth=w;lastScale=u;
        lines.clear();
        for(size_t i=0;i<contextURL.size();){
            size_t len=std::min<size_t>(48,contextURL.size()-i);
            while(len>1 && measure(tiny,contextURL.substr(i,len).c_str())>w-34) --len;
            lines.push_back(contextURL.substr(i,len));
            i+=len;
        }
    }
    float h=44.f+34.f*(int(showCopyColor)+int(showInsert))+(link?116.f+19.f*lines.size():0.f);
    float x=std::max(4.f,std::min(contextPoint.x*sx,width-w-4));
    float y=std::max(4.f,std::min(contextPoint.y*sy,height-h-4));
    panel(x,y,w,h);
    y+=5;
    auto action=[&](RECT& area,const char* text,DWORD color){
        // Include the panel padding at the pointer, especially for a quick
        // right-click followed by a left-click on the first action.
        float above=(!link && &area==&contextButton)?5.f:0.f;
        float below=&area==(showInsert?&insertButton:showCopyColor?&colorButton:&contextButton)?5.f:0.f;
        area=bounds(x,y-above,w,34+above+below);
        if(hit(x,y-above,w,34+above+below)) rounded(x+5,y,w-10,34,6,0x24ffffff);
        composerLabel(regular,text,x+16,y,w-32,34,color);
        y+=34;
    };
    if(link){
        y+=7;
        for(auto& part:lines){
            composerLabel(tiny,part.c_str(),x+16,y,w-32,19,0xffbec8d8);
            y+=19;
        }
        y+=7;
        action(openButton,tr("Open URL","Deschide linkul"),0xff82cdff);
        action(linkButton,tr("Copy URL","Copiaza linkul"),ink);
        action(ignoreButton,stopLinking,muted);
    }
    action(contextButton,tr("Copy chat text","Copiaza textul"),ink);
    if(showCopyColor){
        action(colorButton,tr("Copy color","Copiaza culoarea"),ink);
        composerLabel(tiny,contextColor,x+w-86,y-34,76,34,0xffbec8d8);
    }
    if(showInsert)action(insertButton,tr("Insert into chat","Insereaza in chat"),ink);
    if(waitingForLayout){
        waitingForLayout=false;
        // Never open a URL from a click made before the menu became visible.
        if(chooseAction(earlyClick))contextText.clear();
    }
}
}
