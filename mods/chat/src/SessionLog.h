// Append received chat entries, including PMs. Drafts are never read here.
struct SessionLog {
    HANDLE file=INVALID_HANDLE_VALUE;
    bool failed=false;
    void close(){
        if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
        file=INVALID_HANDLE_VALUE;
        failed=false;
    }
    bool open(){
        wchar_t documents[MAX_PATH]{};
        if(FAILED(SHGetFolderPathW(nullptr,CSIDL_PERSONAL,nullptr,SHGFP_TYPE_CURRENT,documents))) return false;
        std::wstring dir=std::wstring(documents)+L"\\GTA San Andreas User Files\\SAMP\\chatlog";
        return openIn(dir);
    }
    bool openIn(const std::wstring& dir){
        if(!CreateDirectoryW(dir.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS) return false;
        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t stamp[48]{};
        swprintf_s(stamp,L"\\%04d-%02d-%02d %02d-%02d-%02d",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
        for(int i=1;i<=100;++i){
            auto path=dir+stamp+(i==1?L"":L" ("+std::to_wstring(i)+L")")+L".txt";
            file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file!=INVALID_HANDLE_VALUE) return true;
            if(GetLastError()!=ERROR_FILE_EXISTS) break;
        }
        return false;
    }
    void write(const std::string& data){
        if(data.empty() || failed) return;
        DWORD bytes=0;
        if((file==INVALID_HANDLE_VALUE && !open()) ||
           !WriteFile(file,data.data(),DWORD(data.size()),&bytes,nullptr) || bytes!=data.size()){
            close();failed=true;
        }
    }
    static void format(std::string& batch,const Entry& entry){
        __time64_t stamp=entry.time>0?entry.time:_time64(nullptr);
        tm local{};
        char time[16]{};
        if(!_localtime64_s(&local,&stamp)) strftime(time,sizeof time,"[%H:%M:%S] ",&local);
        batch+=time;
        if(entry.prefix[0]){batch+=entry.sender();batch+=' ';}
        batch+=entry.message();
        batch+="\r\n";
    }
} sessionLog;
Scrollback scrollback;
void updateHistory(const History& next,uintptr_t address,ULONGLONG received=0){
    bool changed=owner!=address;
    int added=changed?100:Scrollback::added(snapshot,next);
    if(!added) return;
    if(changed){
        sessionLog.close();
        scrollback.reset();
    }
    std::string batch;
    for(int i=100-added;i<100;++i){
        auto& e=next.lines[i];
        if(!e.type) continue;
        if(scrollback.append(e,added==100?0:received)){
            sessionLog.write(batch);
            batch.clear();
            sessionLog.close();
        }
        if(saveLogs && !resumeWithoutLogging) SessionLog::format(batch,e);
    }
    sessionLog.write(batch);
    if(!next.lines[99].type && snapshot.lines[99].type){
        scrollback.reset();
        sessionLog.close();
    }
    resumeWithoutLogging=false;
    dirty=true;
    snapshot=next;
    owner=address;
}
