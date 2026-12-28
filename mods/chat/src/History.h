#include "Appearance.h"
#include "MessageIcons.h"
// Rasterize each glyph once. A second half of the same atlas holds its outline.
// Keep vertices until history, font, scroll position or channel changes.
struct ChatAtlas {
    struct Row {RECT bounds; int id;};
    std::vector<Row> rows;
    struct Link {RECT rect;std::string url;};
    std::vector<Link> urls;
    chatLook::SmoothScroll smooth;
    int shift=0,clipBottom=0;
    bool clipped(POINT p)const{return shift && (p.y<4 || p.y>=clipBottom);}
    std::string urlAt(POINT p) const {
        if(clipped(p))return {};
        for(auto& link:urls) if(PtInRect(&link.rect,p)) return link.url;
        return {};
    }
    void message(std::string_view raw,float& x,float y,int pitch,DWORD color,bool outline){
        if(raw.find('.')==raw.npos && !emoji){span(raw,x,y,color,outline);return;}
        std::string visible;
        std::vector<DWORD> tint;
        while(!raw.empty()){
            int rgb=tag(raw);
            if(rgb>=0){color=rgb;raw.remove_prefix(8);continue;}
            visible+=raw.front();tint.push_back(color);raw.remove_prefix(1);
        }
        auto hits=links::scan(visible);
        size_t next=0;
        auto glyph=[&](char c,DWORD col){
            span(std::string_view(&c,1),x,y,col,outline,true);
        };
        for(size_t p=0;p<visible.size();){
            if(next<hits.size() && hits[next].start==p){
                auto& link=hits[next++];
                LONG left=LONG(x);
                glyph(5,0xff85cfff);
                span(std::string_view(visible).substr(p,link.end-p),x,y,0xff99d6ff,outline);
                p=link.end;
                if(!outline) urls.push_back({{left,LONG(y),LONG(x),LONG(y+pitch)},link.url});
                continue;
            }
            if(emoji){
                char code=chatEmoji::match(visible,p);
                if(code){
                    glyph(code,code==10?0xffff6484:0xffffcf48);
                    p+=2;continue;
                }
            }
            span(std::string_view(visible).substr(p,1),x,y,tint[p],outline);
            ++p;
        }
    }
    int rowAt(POINT p) const {
        if(clipped(p))return -1;
        for(const auto& row:rows) if(PtInRect(&row.bounds,p)) return row.id;
        return -1;
    }
    using Vertex=nav::detail::GlyphVtx;
    IDirect3DTexture9* texture{};
    std::vector<Vertex> vertices;
    // One range per row and atlas pass. Move only fresh glyphs and their hit boxes.
    struct Arrival {
        size_t first,end,row,firstUrl,endUrl;
        ULONGLONG received;
        DWORD alpha;
        int dx=0,dy=0;
    };
    std::vector<Arrival> arrivals;
    void animate(ULONGLONG now){
        bool running=false;
        for(auto& a:arrivals){
            auto pose=chatLook::arrival(messageAnimation,now-a.received,float(line));
            int dx=pose.x-a.dx,dy=pose.y-a.dy;
            DWORD alpha=DWORD(a.alpha*pose.opacity+.5f)<<24;
            for(size_t i=a.first;i<a.end;++i){
                auto& v=vertices[i];
                v.x+=dx;v.y+=dy;
                v.col=(v.col&0xffffff)|alpha;
            }
            if(a.row<rows.size())OffsetRect(&rows[a.row].bounds,dx,dy);
            for(size_t i=a.firstUrl;i<a.endUrl;++i)OffsetRect(&urls[i].rect,dx,dy);
            a.dx=pose.x;a.dy=pose.y;
            running|=now-a.received<chatLook::duration;
        }
        if(!running)arrivals.clear();
    }
    int advance[256]{}, cell{}, line{}, pad{};
    // Settings follow window scale, independently of the player's chat font.
    IDirect3DTexture9* preview{};
    int previewSize=0;
    bool preparePreview(int size){
        if(preview && previewSize==size)return true;
        if(preview){preview->Release();preview=nullptr;}
        int side=32;
        while(side<size)side*=2;
        if(FAILED(dev->CreateTexture(side*8,side*4,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&preview,nullptr)))return false;
        D3DLOCKED_RECT lock{};
        if(FAILED(preview->LockRect(0,&lock,nullptr,0))){preview->Release();preview=nullptr;return false;}
        bool ok=chatIcons::render(size,[&](int i,int x,int y,DWORD alpha){
            auto row=(DWORD*)((BYTE*)lock.pBits+((i/8)*side+y)*lock.Pitch);
            row[(i%8)*side+x]=0xffffff|(alpha<<24);
        });
        preview->UnlockRect(0);
        if(!ok){preview->Release();preview=nullptr;return false;}
        previewSize=size;
        return true;
    }
    void previewIcon(std::vector<Vertex>& batch,MessageIcon icon,float cx,float cy){
        int id=int(icon.glyph);
        float s=float(previewSize);
        float l=roundf(cx-s*.5f)-.5f,t=roundf(cy-s*.5f)-.5f;
        float a=(id%8)/8.f,b=(id/8)/4.f;
        int side=32;
        while(side<previewSize)side*=2;
        float r=a+s/(8*side),bottom=b+s/(4*side);
        Vertex tl{l,t,0,1,icon.color,a,b},tr{l+s,t,0,1,icon.color,r,b};
        Vertex bl{l,t+s,0,1,icon.color,a,bottom},br{l+s,t+s,0,1,icon.color,r,bottom};
        batch.insert(batch.end(),{tl,tr,bl,bl,tr,br});
    }
    void clear() {
        if(preview){preview->Release();preview=nullptr;}
        arrivals.clear();
        rows.clear();
        if(texture){texture->Release();texture=nullptr;}
        vertices.clear();
        dirty=true;
    }
    void emojiMasks(DWORD* bits,int stride) const {
        // Fractional features stay legible even at 13px. Run once per atlas.
        for(int id=6;id<=10;++id) for(int y=0;y<pixels;++y) for(int x=0;x<pixels;++x){
            int coverage=0;
            for(int j=0;j<6;++j) for(int k=0;k<6;++k){
                float a=fabsf((x+(k+.5f)/6)*24/pixels-12);
                float b=(y+(j+.5f)/6)*24/pixels-12;
                if(id==10){
                    float dx=a-4.7f,dy=b+3;
                    coverage+=(dx*dx+dy*dy<=32 || (b>=-1 && a+b<=10));
                    continue;
                }
                if(a*a+b*b>119) continue;
                float dx=a-4,dy=b+2.6f;
                bool wink=id==8 && x>=pixels/2;
                bool eye=wink ? (fabsf(dx)<2 && fabsf(dy)<.95f) : dx*dx+dy*dy*.64f<1.75f;
                float arc=id==9 ? 2.4f+.13f*a*a : 5.7f-.12f*a*a;
                bool mouth=id==7 ? (b>1.3f && a*a+(b-1)*(b-1)<28) : (a<5.6f && fabsf(b-arc)<1.05f);
                coverage+=!eye && !mouth;
            }
            bits[(pad+1+(line-pixels)/2+y)*stride+cell*id+pad+1+x]=(coverage*255+18)/36;
        }
    }
    bool build() {
        if(texture) return true;
        pad=pixels>=22?2:1;
        // Some typefaces have unusually tall ascenders. Reserve space for
        // the full line plus outline even on scaled displays.
        cell=pixels+2*pad+std::max(12,(pixels+2)/3+5);
        int w=cell*16,h=cell*16;
        // Classic uses oversampled Windows Arial Bold. Keep the final texture and batch size unchanged.
        int scale=face==4?3:1;
        BITMAPINFO bmi{};
        bmi.bmiHeader={sizeof(BITMAPINFOHEADER),w*scale,-h*scale,1,32,BI_RGB};
        HDC dc=CreateCompatibleDC(nullptr);
        if(!dc) return false;
        DWORD* bits=nullptr;
        HBITMAP bitmap=CreateDIBSection(dc,&bmi,DIB_RGB_COLORS,(void**)&bits,nullptr,0);
        HFONT font=CreateFontA(-pixels*scale,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,face==4?"Arial":faces[face]);
        bool ok=false;
        if(bitmap && bits && font) {
            auto old=SelectObject(dc,bitmap),oldFont=SelectObject(dc,font);
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,RGB(255,255,255));
            TEXTMETRICA metrics{};
            GetTextMetricsA(dc,&metrics);
            line=(metrics.tmHeight+scale-1)/scale;
            memset(bits,0,w*h*4*scale*scale);
            SetMapMode(dc,MM_ANISOTROPIC);
            SetWindowExtEx(dc,1,1,nullptr);
            SetViewportExtEx(dc,scale,scale,nullptr);
            for(int i=1;i<=int(Badge::Last);++i)advance[i]=pixels+2;
            SetMapMode(dc,MM_TEXT);
            for(int i=32;i<256;i++) {
                char c=char(i);
                SIZE size{};
                GetTextExtentPoint32A(dc,&c,1,&size);
                advance[i]=(size.cx+scale/2)/scale;
                TextOutA(dc,((i%16)*cell+pad+1)*scale,((i/16)*cell+pad+1)*scale,&c,1);
            }
            GdiFlush();
            if(scale>1) {
                for(int y=0;y<h;y++) for(int x=0;x<w;x++){
                    unsigned sum=0;
                    for(int j=0;j<scale;j++) for(int k=0;k<scale;k++)
                        sum+=bits[(y*scale+j)*w*scale+x*scale+k]&255;
                    bits[y*w+x]=(sum+4)/9;
                }
            }
            chatIcons::render(pixels,[&](int i,int x,int y,DWORD alpha){
                int left=(i%16)*cell+pad+1,top=(i/16)*cell+pad+1+(line-pixels)/2;
                bits[(top+y)*w+left+x]=alpha;
            });
            emojiMasks(bits,w);
            D3DLOCKED_RECT lock{};
            if(SUCCEEDED(dev->CreateTexture(w,h*2,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr)) &&
               SUCCEEDED(texture->LockRect(0,&lock,nullptr,0))) {
                for(int y=0;y<h;y++) {
                    auto row=(DWORD*)((BYTE*)lock.pBits+lock.Pitch*y);
                    auto edge=(DWORD*)((BYTE*)lock.pBits+lock.Pitch*(y+h));
                    for(int x=0;x<w;x++) {
                        DWORD a=bits[y*w+x]&255,outline=a;
                        if(x>=pad && y>=pad && x<w-pad && y<h-pad)
                            for(int dy=-pad;dy<=pad;dy++) for(int dx=-pad;dx<=pad;dx++)
                                if(dx*dx+dy*dy<=pad*pad+1) {
                                    DWORD alpha=bits[(y+dy)*w+x+dx]&255;
                                    int d=dx*dx+dy*dy;
                                    if(d>pad*pad) alpha=alpha*3/10;
                                    else if(pad==2 && d==4) alpha=alpha*7/10;
                                    outline=std::max(outline,alpha);
                                }
                        row[x]=0xffffff|(a<<24);
                        edge[x]=0xffffff|(outline<<24);
                    }
                }
                texture->UnlockRect(0);
                ok=true;
            }
            SelectObject(dc,oldFont);
            SelectObject(dc,old);
        }
        DeleteObject(font);DeleteObject(bitmap);DeleteDC(dc);
        if(!ok) clear();
        return ok;
    }
    void span(std::string_view s,float& x,float y,DWORD color,bool outline,bool icon=false,
              std::vector<Vertex>* literal=nullptr) {
        float inv=1.f/(cell*16);
        while(!s.empty()){
            int rgb=literal?-1:tag(s);
            if(rgb>=0){color=rgb;s.remove_prefix(8);continue;}
            unsigned char c=s.front();s.remove_prefix(1);
            if(c<=32 && !icon){x+=advance[32];continue;}
            float l=x-pad-1.5f,t=y-pad-1.5f;
            float w=float(std::min(cell,advance[c]+2*pad+4)),h=float(std::min(cell,line+2*pad+2));
            float a=(c%16)*cell*inv,b=(c/16)*cell*inv*.5f+(outline?.5f:0);
            DWORD col=outline?(face==4?0xf0000000:0xd8000000):(color|0xff000000);
            Vertex tl{l,t,0,1,col,a,b},tr{l+w,t,0,1,col,a+w*inv,b};
            Vertex bl{l,t+h,0,1,col,a,b+h*inv*.5f},br{l+w,t+h,0,1,col,tr.u,bl.v};
            auto& out=literal?*literal:vertices; out.insert(out.end(),{tl,tr,bl,bl,tr,br});
            x+=advance[c];
        }
    }
    int scrollRange=0;
    chatLook::Bar bar;
    bool dragging=false;
    bool paint(LONG widthPx,int offset=0,bool canHover=false,float px=0,float py=0) {
        static int previousOffset=0;
        if(previousOffset!=offset){dirty=true;previousOffset=offset;}
        if(!current.mode || !chatDraw || !build()) return false;
        static int lastPage,lastBottom,lastSelected,lastScroll,lastMode;
        static bool lastTime,lastSettings,lastRangeNeeded;
        auto& n=current;
        bool rangeNeeded=n.typing || scrollbarMode!=0;
        const auto now=messageAnimation?GetTickCount64():0;
        int pitch=std::max(line,(n.bottom-12)/n.page);
        // Drop the outgoing rows as soon as the last pixel has scrolled out.
        if(smooth.count && !smooth.pixels(now,pitch))dirty=true;
        if(dirty || lastPage!=n.page || lastBottom!=n.bottom || lastSelected!=selected ||
           lastScroll!=n.scroll || lastMode!=n.mode || lastTime!=n.timestamps || lastSettings!=settings ||
           lastRangeNeeded!=rangeNeeded) {
            lastRangeNeeded=rangeNeeded;
            lastSettings=settings;
            arrivals.clear();
            rows.clear();
            urls.clear();
            vertices.clear();
            lastPage=n.page;lastBottom=n.bottom;lastSelected=selected;
            lastScroll=n.scroll;lastMode=n.mode;lastTime=n.timestamps;
            smooth={};
            shift=0;
            int ids[100+chatLook::SmoothScroll::limit]{};
            int count=scrollback.page(selected,n.page,ids);
            lastScroll=scrollback.offset;
            if(messageAnimation==4 && !settings && !lastScroll){
                for(int j=0;j<count && j<chatLook::SmoothScroll::limit;++j)
                    smooth.add(scrollback.lines[ids[j]].received,now);
                if(smooth.count)count=scrollback.page(selected,n.page+smooth.count,ids);
            }
            scrollRange=scrollback.scrollRange(n.page,rangeNeeded);
            for(int pass=n.mode==2?1:0;pass>=0;--pass) {
                for(int j=0;j<count;j++){
                    const auto& item=scrollback.lines[ids[j]];
                    const auto& e=item.entry;
                    if(!e.type) continue;
                    const auto first=vertices.size(),firstUrl=urls.size();
                    float x=45.f+offset,y=float(n.bottom-8-pitch*(j+1));
                    if(n.timestamps && e.time>0){
                        __time64_t timestamp=e.time;
                        tm local{};char text[20]{};
                        if(!_localtime64_s(&local,&timestamp)){
                            strftime(text,sizeof text,"%H:%M:%S  ",&local);
                            span(text,x,y,0xff92969c,pass!=0);
                        }
                    }
                    if(iconMask) {
                        auto mark=e.type!=2 && !e.prefix[0]?badge(e.message(),e.color):Badge::None;
                        int id=iconIndex(mark,item.mask,iconMask);
                        if(id>=0) {
                            char glyph=char(messageIcons[id].glyph);
                            span(std::string_view(&glyph,1),x,y,messageIcons[id].color,pass!=0,true);
                            x+=3;
                        }
                    }
                    if(e.prefix[0]){span(e.sender(),x,y,e.prefixColor,pass!=0);x+=advance[32];}
                    message(e.message(),x,y,pitch,e.color,pass!=0);
                    if(messageAnimation && messageAnimation!=4 && !settings && !lastScroll && item.received &&
                       now-item.received<chatLook::duration && first<vertices.size()){
                        arrivals.push_back({first,vertices.size(),pass?size_t(-1):rows.size(),
                            firstUrl,urls.size(),item.received,vertices[first].col>>24});
                    }
                    if(!pass) rows.push_back({{40+offset,LONG(y),LONG(x+4),LONG(y+pitch)},ids[j]});
                }
            }
            dirty=false;
        }
        if(!arrivals.empty())animate(now);
        int nextShift=smooth.pixels(now,pitch);
        if(nextShift!=shift){
            int dy=nextShift-shift;
            for(auto& v:vertices)v.y+=dy;
            for(auto& row:rows)OffsetRect(&row.bounds,0,dy);
            for(auto& link:urls)OffsetRect(&link.rect,0,dy);
            shift=nextShift;
        }
        // The chat pass starts with scissoring off. Clip only the moving glyphs.
        if(shift){
            clipBottom=n.bottom-8;
            RECT clip{0,4,widthPx,clipBottom};
            dev->SetScissorRect(&clip);
            dev->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE);
        }
        nav::detail::DrawGlyphBatch(dev,texture,vertices);
        if(shift)dev->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
        bar=chatLook::bar(float(n.bottom-12),u,n.page,scrollRange,lastScroll,offset);
        bool expanded=dragging || (canHover && bar.contains(px,py));
        if(chatLook::showBar(scrollbarMode,n.typing || settings,lastScroll,expanded)){
            float width=expanded?std::clamp(11.f*u,8.f,15.f):std::clamp(4.f*u,3.f,7.f);
            float left=bar.center-width*.5f;
            nav::PanelRect(dev,left,bar.top,width,bar.track,width*.5f,expanded?0xb00c0d12:0x600c0d12);
            nav::PanelRect(dev,left,bar.y,width,bar.thumb,width*.5f,dragging?nav::Accent:expanded?0xffffffff:0xdcf5f6fa);
        }
        return true;
    }
} atlas;
