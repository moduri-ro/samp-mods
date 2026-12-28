// Cache a single Unicode line. Upload only when the text changes.
// The same GDI run provides both the pixels and selection/caret positions.
struct Draft {
    IDirect3DTexture9* texture{};
    wchar_t text[257]{};
    int ends[256]{},width{},height{},fontSize{};
    int prefix(int n) const {return n>0?ends[n-1]:0;}
    void clear(){
        if(texture) texture->Release();
        texture=nullptr;
        SecureZeroMemory(text,sizeof text);
    }
    bool update(const wchar_t* value,int length){
        int size=int(16*u+.5f);
        if(!length){text[0]=0;return true;}
        if(texture && size==fontSize && !wcscmp(value,text)) return true;
        text[0]=0;
        HDC dc=CreateCompatibleDC(nullptr);
        if(!dc) return false;
        HFONT font=CreateFontW(-size,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Arial");
        if(!font){DeleteDC(dc);return false;}
        auto previous=SelectObject(dc,font);
        SIZE bounds{};
        int fit=0;
        bool ok=false;
        if(GetTextExtentExPointW(dc,value,length,INT_MAX,&fit,ends,&bounds) && bounds.cy>0){
            int w=bounds.cx+3,h=bounds.cy+2;
            if(!texture || w>width || h!=height){
                clear();
                width=std::max(1024,((w+511)/512)*512);
                height=h;
                dev->CreateTexture(width,height,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture,nullptr);
            }
            BITMAPINFO info{};
            info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
            DWORD* data=nullptr;
            auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,(void**)&data,nullptr,0);
            if(texture && bitmap && data){
                auto old=SelectObject(dc,bitmap);
                memset(data,0,w*h*4);
                SetBkMode(dc,TRANSPARENT);
                SetTextColor(dc,RGB(255,255,255));
                D3DLOCKED_RECT lock{};
                RECT area{0,0,w,h};
                if(TextOutW(dc,0,1,value,length) && SUCCEEDED(texture->LockRect(0,&lock,&area,0))){
                    GdiFlush();
                    for(int j=0;j<h;j++){
                        auto row=(DWORD*)((BYTE*)lock.pBits+j*lock.Pitch);
                        for(int i=0;i<w;i++) row[i]=0xffffff|(data[j*w+i]<<24);
                    }
                    texture->UnlockRect(0);
                    wcscpy_s(text,value);
                    fontSize=size;
                    ok=true;
                }
                SelectObject(dc,old);
            }
            if(bitmap) DeleteObject(bitmap);
        }
        SelectObject(dc,previous);
        DeleteObject(font);
        DeleteDC(dc);
        return ok;
    }
    void paint(float left,float y,int offset,int visible){
        using V=nav::detail::GlyphVtx;
        float x=roundf(left*u)-.5f,t=roundf((y+22)*u-height*.5f)-.5f;
        float a=float(offset)/width,b=float(offset+visible)/width;
        V tl{x,t,0,1,0xffffffff,a,0},tr{x+visible,t,0,1,0xffffffff,b,0};
        V bl{x,t+height,0,1,0xffffffff,a,1},br{x+visible,t+height,0,1,0xffffffff,b,1};
        static std::vector<V> batch;
        batch.assign({tl,tr,bl,bl,tr,br});
        nav::detail::DrawGlyphBatch(dev,texture,batch);
    }
} draft;
