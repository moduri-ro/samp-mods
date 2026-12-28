#include "CopyRequest.h"
#include "RightPress.h"
namespace tabClicks {
HWND window{};
RECT strip{},popup{},suggestions{},field{};
bool accepting=false;
RightPress rightPress;
CopyRequest copy;
std::string contextText;
POINT contextPoint{};
bool waitingForLayout=false;
POINT earlyClick{};
RECT contextButton{},openButton{},linkButton{},colorButton{},insertButton{},ignoreButton{};
char contextColor[8]{};
std::string contextURL;
bool dismissEscape=false;
bool copyLine(HWND hwnd,const std::string& text) {
    int length=MultiByteToWideChar(CP_ACP,0,text.c_str(),-1,nullptr,0);
    if(length<2) return false;
    auto block=GlobalAlloc(GMEM_MOVEABLE,length*sizeof(wchar_t));
    if(!block) return false;
    auto dst=static_cast<wchar_t*>(GlobalLock(block));
    if(!dst){GlobalFree(block);return false;}
    int written=MultiByteToWideChar(CP_ACP,0,text.c_str(),-1,dst,length);
    GlobalUnlock(block);
    if(written && OpenClipboard(hwnd)){
        bool ok=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,block);
        CloseClipboard();
        if(ok) return true;
    }
    GlobalFree(block);
    return false;
}
POINT point{};
bool pending=false,captured=false,active=false;
int count=0,key=0,choice=-1;
float sx{},sy{};
float grip=0;
bool ownsCapture=false;
void stopDrag(){
    atlas.dragging=false;
    bool release=ownsCapture;
    ownsCapture=false;
    if(release && window && GetCapture()==window)ReleaseCapture();
}
void pumpCopy(HWND hwnd){
    copy.pump(GetTickCount64(),[&](const std::string& text){return copyLine(hwnd,text);});
}
bool chooseAction(POINT p){
    const auto now=GetTickCount64();
    if(PtInRect(&contextButton,p))copy.start(contextText,now);
    else if(!contextURL.empty() && PtInRect(&ignoreButton,p)){
        links::ignored.add(contextURL);
        dirty=true;
        save();
    }
    else if(showCopyColor && PtInRect(&colorButton,p))copy.start(contextColor,now);
    else if(showInsert && PtInRect(&insertButton,p)){
        Native live{};
        if(!window || window!=GetForegroundWindow() || settings || !active ||
           !captureNative(live) || !live.typing || live.edit!=current.edit ||
           (GetKeyState(VK_CONTROL)&0x8000))return false;
        // Feed printable characters through the native editor at its selection.
        // Clear the popup before synchronous WM_CHAR re-enters the subclass.
        auto text=insertText(contextText);
        contextText.clear();
        choice=-1;
        for(unsigned char c:text)SendMessageA(window,WM_CHAR,c,1);
    }
    else if(PtInRect(&linkButton,p))copy.start(contextURL,now);
    else return false;
    return true;
}
void traceRight(const char* source,const char* result,POINT p,int row=-1){
    static int remaining=300;
    if(ini.empty() || remaining<=0)return;
    --remaining;
    if(auto f=fopen((ini.substr(0,ini.size()-3)+"log").c_str(),"a")){
        fprintf(f,"%lu right %s %s client=%ld,%ld pixel=%ld,%ld row=%d typing=%d active=%d drawn=%d\n",
            GetTickCount(),source,result,p.x,p.y,LONG(p.x*sx*composerScale),LONG(p.y*sy*composerScale),
            row,int(current.typing),int(active),int(drewChat));
        fclose(f);
    }
}
bool openRow(POINT p,bool right,const char* source){
    if(PtInRect(&popup,p) || PtInRect(&suggestions,p) || PtInRect(&field,p) || PtInRect(&strip,p)){
        if(right)traceRight(source,"control",p);
        return false;
    }
    POINT pixel{LONG(p.x*sx*composerScale),LONG(p.y*sy*composerScale)};
    int row=atlas.rowAt(pixel);
    if(row<0 || row>=int(scrollback.lines.size())){
        if(right)traceRight(source,"miss",p);
        return false;
    }
    auto url=atlas.urlAt(pixel);
    if(!right && url.empty())return false;
    const auto& entry=scrollback.lines[row].entry;
    contextText=channels::copyText(entry);
    contextURL=url;
    picker=false;
    sprintf_s(contextColor,"#%06X",unsigned(entry.color&0xffffff));
    contextPoint=p;
    waitingForLayout=false;
    contextButton=openButton=linkButton=colorButton=insertButton=ignoreButton={};
    if(right)traceRight(source,contextText.empty()?"empty":"opened",p,row);
    return !contextText.empty();
}
bool resolveRight(const char* source){
    if(!drewChat || sx<=0 || sy<=0){
        traceRight(source,"waiting-frame",rightPress.point);
        return false;
    }
    rightPress.queued=false;
    rightPress.handled=openRow(rightPress.point,true,source);
    if(!rightPress.handled)contextText.clear();
    return rightPress.handled;
}
void pollRight(bool down,POINT p){
    bool edge=rightPress.sample(down,p,GetTickCount64());
    if(rightPress.queued && drewChat)resolveRight(edge?"poll":"deferred");
}
void resetFrame() {
    strip=popup=suggestions=field={};
    count=0;
    active=false;
}
void cancelInput() {
    if(!contextText.empty())traceRight("dismiss","cancel",contextPoint);
    stopDrag();
    copy.text.clear();
    pendingVerb.clear();
    contextText.clear();
    dismissEscape=pending=captured=accepting=false;
    rightPress={};
    choice=-1;
    key=0;
    resetFrame();
}
LRESULT CALLBACK handle(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    if(msg==WM_CAPTURECHANGED || msg==WM_NCDESTROY)stopDrag();
    if(msg==WM_KILLFOCUS || msg==WM_CANCELMODE || (msg==WM_ACTIVATEAPP && !wp))
        cancelInput();
    if(((msg>=WM_MOUSEFIRST && msg<=WM_MOUSELAST) || (msg>=WM_KEYFIRST && msg<=WM_KEYLAST))
       && GetForegroundWindow()!=hwnd)
        return DefSubclassProc(hwnd,msg,wp,lp);
    if(msg==WM_KEYDOWN && wp==VK_ESCAPE)pendingVerb.clear();
    if(atlas.dragging && (msg==WM_MOUSEMOVE || msg==WM_LBUTTONUP)){
        if(current.typing && !settings && chatEnabled && !FrontEndMenuManager.m_bMenuActive)
            scrollback.offset=atlas.bar.offset(short(HIWORD(lp))*sy*composerScale,grip);
        if(msg==WM_LBUTTONUP || !(wp&MK_LBUTTON))stopDrag();
        return 0;
    }
    if(keywordEditor::handle(hwnd,msg,wp)) return 0;
    if(chatEnabled && drewChat && !settings && !picker && current.mode &&
       GetForegroundWindow()==hwnd && !FrontEndMenuManager.m_bMenuActive){
        int delta=0;
        if(msg==WM_MOUSEWHEEL && current.typing) delta=GET_WHEEL_DELTA_WPARAM(wp)>0?3:-3;
        if(msg==WM_KEYDOWN && (wp==VK_PRIOR || wp==VK_NEXT) &&
           (current.typing || !SampUtils::IsInputActive())) delta=wp==VK_PRIOR?current.page:-current.page;
        if(delta){
            contextText.clear();
            scrollback.offset=std::clamp(scrollback.offset+delta,0,Scrollback::limit);
            return 0;
        }
    }
    bool right=msg==WM_RBUTTONDOWN || msg==WM_RBUTTONDBLCLK;
    bool left=msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK;
    if((right || msg==WM_RBUTTONUP) && chatEnabled && current.typing && current.mode &&
       !settings && !FrontEndMenuManager.m_bMenuActive && !atlas.dragging){
        POINT p{short(LOWORD(lp)),short(HIWORD(lp))};
        if(right){
            // A polled press can precede its delayed Windows message.
            if(rightPress.held && rightPress.handled && !contextText.empty() &&
               rightPress.point.x==p.x && rightPress.point.y==p.y && msg!=WM_RBUTTONDBLCLK)return 0;
            rightPress.begin(p,GetTickCount64());
            if(resolveRight(msg==WM_RBUTTONDBLCLK?"double":"down"))return 0;
        }else{
            if(rightPress.release(p,GetTickCount64()))resolveRight("up-only");
            if(rightPress.handled)return 0;
        }
    }
    if(left && contextText.empty() && active && current.typing && drewChat && !settings){
        POINT p{short(LOWORD(lp)),short(HIWORD(lp))};
        if(!PtInRect(&popup,p) && !PtInRect(&suggestions,p) && !PtInRect(&field,p) && !PtInRect(&strip,p)){
            float px=p.x*sx*composerScale,py=p.y*sy*composerScale;
            if(left && !picker && atlas.bar.range && atlas.bar.contains(px,py)){
                grip=atlas.bar.grab(py);
                if(GetCapture()!=hwnd){
                    SetCapture(hwnd);
                    ownsCapture=GetCapture()==hwnd;
                }
                atlas.dragging=true;
                scrollback.offset=atlas.bar.offset(py,grip);
                return 0;
            }
            if(openRow(p,false,"link")){
                captured=true;
                return 0;
            }
        }
    }
    if(wp==VK_ESCAPE && msg==WM_KEYUP && dismissEscape){dismissEscape=false;return 0;}
    if(!contextText.empty()) {
        if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK) {
            POINT p{short(LOWORD(lp)),short(HIWORD(lp))};
            // A fast click before drawContext publishes its rectangles must not dismiss the menu.
            captured=true;
            if(IsRectEmpty(&contextButton)){earlyClick=p;waitingForLayout=true;return 0;}
            bool open=!chooseAction(p) && !contextURL.empty() && PtInRect(&openButton,p);
            contextText.clear();
            pumpCopy(hwnd);
            if(open && links::destination(contextURL)==contextURL){
                std::wstring target(contextURL.begin(),contextURL.end());
                ShellExecuteW(hwnd,L"open",target.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            }
            return 0;
        }
        if(msg==WM_KEYDOWN && wp==VK_ESCAPE) {
            contextText.clear();
            dismissEscape=true;
            return 0;
        }
        if(msg==WM_KEYDOWN || msg==WM_MOUSEWHEEL || right){
            traceRight("dismiss",msg==WM_KEYDOWN?"key":right?"right":"wheel",contextPoint);
            contextText.clear();
        }
    }
    if(wp==VK_RETURN && accepting) {
        if(msg==WM_KEYUP){accepting=false;return 0;}
        if(msg==WM_CHAR || msg==WM_KEYDOWN) return 0;
    }
    if(msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK) {
        POINT p{short(LOWORD(lp)),short(HIWORD(lp))};
        if(PtInRect(&strip,p) || PtInRect(&popup,p) || PtInRect(&suggestions,p)) {
            point=p;
            pending=captured=true;
            return 0;
        }
        picker=false;
        if(PtInRect(&field,p)) {
            // Map the custom field back to the native edit control.
            int y=LONG((current.rect.top+current.rect.bottom)*.5f/(sy*composerScale));
            int x=std::clamp(int(p.x*sx*composerScale),int(current.rect.left)+2,int(current.rect.right)-2);
            return DefSubclassProc(hwnd,msg,wp,MAKELPARAM(int(x/(sx*composerScale)),y));
        }
    }
    if(msg==WM_LBUTTONUP && captured){captured=false;return 0;}
    if(active && current.typing && !settings && !(GetKeyState(VK_CONTROL)&0x8000)) {
        if(msg==WM_KEYDOWN && wp==VK_RETURN && choice>=0 && choice<count && !picker) {
            Native live{};
            if(captureNative(live) && live.typing && live.caret==live.anchor &&
               !wcscmp(live.text,current.text) && live.caret==int(wcslen(live.text)) && composerOptions::Matches(live.text).count) {
                accepting=true;
                key=VK_RETURN;
                return 0;
            }
        }
        if(wp==VK_RETURN && ((msg==WM_KEYDOWN && !(lp&(1L<<30))) ||
           (msg==WM_CHAR && pendingVerb.name.empty()))){
            Native live{};
            if(captureNative(live) && live.typing){
                pendingVerb.begin(live.text,GetTickCount());
                if(scrollback.offset){scrollback.offset=0;dirty=true;}
            }
        }
        if(msg==WM_KEYDOWN && (wp==VK_TAB || (count && (wp==VK_UP || wp==VK_DOWN)))) {
            key=int(wp);
            return 0;
        }
        if(msg==WM_CHAR && wp==VK_TAB) return 0;
    }
    if(msg==WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd,handle,id);
        window=nullptr;
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
void detach() {
    stopDrag();
    if(window) RemoveWindowSubclass(window,handle,1);
    window=nullptr;
    pending=captured=false;
    key=0;
}
void attach(HWND hwnd) {
    if(window==hwnd) return;
    detach();
    if(SetWindowSubclass(hwnd,handle,1,0)) window=hwnd;
}
RECT bounds(float x,float y,float w,float h) {
    return {LONG(x/sx),LONG(y/sy),LONG(ceilf((x+w)/sx)),LONG(ceilf((y+h)/sy))};
}
// Only complete the visible command at the end of the edit box. Never submit.
bool replaceCommand(std::string_view command) {
    if(!window || window!=GetForegroundWindow() || (GetKeyState(VK_CONTROL)&0x8000)) return false;
    Native live{};
    if(!captureNative(live) || !live.typing || live.edit!=current.edit ||
       wcscmp(current.text,live.text) || live.caret!=live.anchor || live.caret!=int(wcslen(live.text))) return false;
    int same=0;
    while(same<live.caret && same<int(command.size()) && live.text[same]==command[same]) ++same;
    for(int i=same;i<live.caret;i++) SendMessageW(window,WM_CHAR,VK_BACK,1);
    for(size_t i=same;i<command.size();i++) SendMessageW(window,WM_CHAR,command[i],1);
    return true;
}
}
