static void DrawGraphicsPage(IDirect3DDevice9* dev, float width, float height, float mx, float my, bool down, bool click)
{
    using Rows = ModuriNav::SettingsRows;
    const float u = ModuriNav::Scale(width,height);
    const float left = ModuriNav::RailWidth + 32, right = left + 536, span = right-left;
    ModuriNav::Background(dev,(right+32)*u,u);
    if (ModuriNav::Sidebar(dev,g_pFont,g_pSmallFont,ModuriNav::ModuriTab::Graphics,
                           mx,my,click,u,SettingsMenu::Close)) return;
    Rows::scale=u;
    Rows::pageCaption=g_pSmallFont;
    const Rows rows{dev,g_pFont,g_pSmallFont,u,left,right,mx,my,click};
    auto hit=[&](float x,float y,float w,float h){
        return mx>=x*u && mx<(x+w)*u && my>=y*u && my<(y+h)*u;
    };
    const bool close=hit(right-30,36,46,50);
    DrawUtils::DrawIconCross(dev,(right-7)*u,61*u,6*u,1.8f*u,close?Rows::Ink:Rows::Dim);
    if (close && click) { SettingsMenu::Close(); return; }
    rows.label(g_pTitleFont,"Graphics",left,36,span,50,Rows::Ink);
    char fps[32];
    sprintf_s(fps,"%d FPS",g_currentFps);
    rows.label(g_pSmallFont,fps,left,36,span-40,50,Rows::Dim,DT_RIGHT);
    const bool pending=graphicsMaster!=g_psInitialEnabled;
    const char* status=pending ? (graphicsMaster?"Off now. Restart to enable.":"On now. Restart to disable.")
                               : "Restart the game after changing this switch.";
    if (rows.toggle(92,"Proper Shaders",status,graphicsMaster,g_psInitialCaptured)){
        if (SetProperShadersEnabled(!graphicsMaster)){
            graphicsMaster=!graphicsMaster;
            ShowToast(graphicsMaster==g_psInitialEnabled?"Saved":"Restart required");
        } else ShowToast("Save failed");
        return;
    }
    auto& s=graphics;
    // Proper Shaders suppresses stock headlight cones until the next start.
    static bool beamsUsed=false;
    if (g_psInitialEnabled && s.available && s.beams) beamsUsed=true;
    bool changed=false;
    float bottom=226;
    if (!s.available || !graphicsMaster) {
        rows.label(g_pSmallFont,s.available?"Enable Proper Shaders to edit effects.":"Shader settings unavailable.",
                   left,162,span,44,Rows::Dim);
    } else {
        const int profile=s.preset();
        rows.section("QUALITY",166);
        if (profile==3) rows.label(g_pSmallFont,"Custom",left,166,span,40,Rows::Dim,DT_RIGHT);
        const char* names[]={"Performance","Essential","High"};
        for (int i=0;i<3;++i){
            const float x=left+i*span/3;
            const bool over=hit(x,206,span/3,46);
            rows.label(g_pFont,names[i],x,206,span/3,44,profile==i?Rows::Ink:over?ModuriNav::Accent:Rows::Dim,DT_CENTER);
            ModuriNav::detail::FillRect(dev,(x+3)*u,250*u,(span/3-6)*u,(profile==i?3:1)*u,
                                        profile==i?ModuriNav::Accent:0x33FFFFFF);
            if (click && over && profile!=i) { GraphicsConfig::applyPreset(s,i); changed=true; }
        }
        auto toggle=[&](float y,const char* label,const char* hint,bool& value){
            if (rows.toggle(y,label,hint,value)){ value=!value; changed=true; }
        };
        rows.section("LIGHTING",268);
        toggle(308,"Shadows","Cast shadows from sunlight.",s.shadows);
        char resolution[20];
        sprintf_s(resolution,"%d",s.resolution);
        rows.label(g_pFont,"Shadow resolution",left,370,span-200,62,s.shadows?Rows::Ink:Rows::Dim);
        rows.label(g_pFont,resolution,right-146,370,98,62,s.shadows?Rows::Ink:Rows::Dim,DT_CENTER);
        for (int direction : {-1,1}){
            const float x=direction<0?right-194:right-48;
            const bool enabled=s.shadows && (direction<0?s.resolution>1024:s.resolution<4096);
            const bool over=enabled && hit(x,370,48,62);
            rows.label(g_pTitleFont,direction<0?"-":"+",x,370,48,62,enabled?(over?ModuriNav::Accent:Rows::Ink):0x60FFFFFF,DT_CENTER);
            if (click && over){s.resolution=direction<0?s.resolution/2:s.resolution*2; changed=true;}
        }
        Rows::line(dev,left*u,370*u,span*u,62*u);
        toggle(432,"Dynamic lights","Light nearby surfaces with lamps and headlights.",s.lights);
        if (s.lights){
            char amount[16];
            sprintf_s(amount,"%d%%",s.vehicle);
            const bool dragging=graphicsDrag!=0;
            const float pos=Rows::slider(dev,g_pFont,"Vehicle lights",amount,left*u,494*u,span*u,62*u,
                                          s.vehicle/500.f,mx,my,down,click,graphicsDrag,1);
            if (graphicsDrag) s.vehicle=int(std::lround(pos*100))*5;
            if ((dragging || graphicsDrag) && !down) { changed=true; graphicsDrag=0; }
        } else {
            rows.label(g_pSmallFont,"Enable dynamic lights to adjust vehicle brightness.",left,494,span,62,Rows::Dim);
        }
        toggle(556,"Light beams",beamsUsed && !s.beams ? "Restart required" :
               "Show headlight and streetlight beams.",s.beams);
        rows.section("IMAGE",630);
        toggle(670,"Anti-aliasing (SMAA)","Smooth jagged edges.",s.smaa);
        toggle(732,"HDR effect","Adjust contrast between light and dark areas.",s.hdr);
        bottom=822;
    }
    if (g_winterActive){
        if (DrawSnowyButton(dev,g_pFont,g_winterTextures?"Winter textures (ON)":"Winter textures (OFF)",
                            left*u,bottom*u,span*u,48*u,mx,my,down,click,u)){
            Moduri_OpenSnowSettings(-1,-1);
            return;
        }
        bottom+=64;
    }
    const float half=(span-14)/2;
    if (DrawSnowyButton(dev,g_pFont,"Reset to Defaults",left*u,bottom*u,half*u,50*u,mx,my,down,click,u)){
        if (!s.available || (!graphicsMaster && !SetProperShadersEnabled(true))) { ShowToast("Save failed"); return; }
        graphicsMaster=true;
        GraphicsConfig::applyPreset(s,1);
        changed=true;
    }
    if (changed){
        if (GraphicsConfig::save(s)){
            if (g_psInitialEnabled && graphicsMaster) TriggerProperShadersReload();
            ShowToast(!g_psInitialEnabled || (beamsUsed && !s.beams) ? "Restart required" : "Saved");
        } else ShowToast("Save failed");
    }
    if (DrawSnowyButton(dev,g_pFont,"Close",(right-half)*u,bottom*u,half*u,50*u,mx,my,down,click,u))
        SettingsMenu::Close();
    rows.label(g_pSmallFont,"Auto-saved to .ini | /mods",left,bottom+54,span,28,Rows::Dim,DT_CENTER);
}
