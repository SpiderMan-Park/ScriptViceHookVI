// SPDX-License-Identifier: GPL-3.0-or-later
// Included in namespace shvi. Owned plugin files only. No game natives.
// Cache reads are synchronous on first use. Subsequent timestamp checks
// are demand driven, and disk writes are coalesced on one host worker.
namespace vice_config {
using Text=std::string_view;
using Wide=std::wstring_view;
using U=std::uint64_t;
constexpr size_t maxIni=4u<<20,maxLog=1u<<20;
constexpr Text bom="\xef\xbb\xbf";

static bool validUtf8(Text s){
    return s.empty()||(s.size()<=maxIni&&s.find('\0')==Text::npos&&
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0)>0);
}
static std::wstring widen(Text value){
    if(value.empty()||value.size()>4096)return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0);
    if(n<=0)return {};
    std::wstring w(size_t(n),L'\0');
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),w.data(),n)!=n)return {};
    return w;
}
static int copy(Text value,char* out,int cap){
    if(out&&cap>0){
        size_t bytes=(std::min)(size_t(cap-1),value.size());
        while(bytes&&bytes<value.size()&&(static_cast<unsigned char>(value[bytes])&0xc0)==0x80)--bytes;
        if(bytes)std::memmove(out,value.data(),bytes);
        out[bytes]=0;
    }
    return int(value.size());
}
static bool same(Wide a,Wide b){
    return a.size()==b.size()&&(a.empty()||CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL);
}
static bool component(Wide part){
    if(part.empty()||part.size()>220||part.front()==L'.'||part.back()==L'.'||part.back()==L' '||
       part.find_first_of(L"<>:\"/\\|?*~")!=Wide::npos)return false;
    for(auto c:part)if(c<32)return false;
    auto stem=part.substr(0,part.find(L'.'));
    while(!stem.empty()&&stem.back()==L' ')stem.remove_suffix(1);
    for(const auto* dev:{L"CON",L"AUX",L"PRN",L"NUL",L"CLOCK$",L"CONIN$",L"CONOUT$"})
        if(same(stem,dev))return false;
    if(stem.size()==4&&(same(stem.substr(0,3),L"COM")||same(stem.substr(0,3),L"LPT"))&&
       Wide(L"0123456789\u00b9\u00b2\u00b3").find(stem[3])!=Wide::npos)return false;
    return true;
}
static bool allowed(Wide owner,Wide name,bool logFile){
    if(!component(owner)||name.empty()||name.size()>750)return false;
    const auto ext=logFile?L".log":L".ini";
    const auto first=name.find(L'\\');
    if(first!=Wide::npos&&!same(owner,name.substr(0,first)))return false;
    while(name.find(L'\\')!=Wide::npos){
        const auto at=name.find(L'\\');
        if(!component(name.substr(0,at)))return false;
        name.remove_prefix(at+1);
    }
    if(!component(name)||name.size()<=4||!same(name.substr(name.size()-4),ext))return false;
    const auto stem=name.substr(0,name.size()-4);
    if(first==Wide::npos&&!same(owner,stem))return false;
    for(auto reserved:{L"ViceHook",L"ViceMenu",L"ScriptHookVI",L"ScriptViceHookVI",L"shvi",L"shvi-vodka",L"manifest"})
        if(same(stem,reserved)||same(owner,reserved))return false;
    if(stem.size()>=9&&same(stem.substr(stem.size()-9),L".manifest"))return false;
    return !logFile||stem.size()<4||!same(stem.substr(stem.size()-4),L".old");
}
struct Handle {
    HANDLE h{INVALID_HANDLE_VALUE};
    Handle()=default;
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    Handle(Handle&& other) noexcept:h(std::exchange(other.h,INVALID_HANDLE_VALUE)){}
    ~Handle(){reset();}
    void reset(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=INVALID_HANDLE_VALUE;}
    explicit operator bool()const{return h!=INVALID_HANDLE_VALUE;}
};
static bool info(const Handle& f,BY_HANDLE_FILE_INFORMATION& meta,bool directory=false){
    if(!f||GetFileType(f.h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(f.h,&meta))return false;
    const auto flags=meta.dwFileAttributes;
    return !(flags&(FILE_ATTRIBUTE_DEVICE|FILE_ATTRIBUTE_REPARSE_POINT))&&
        bool(flags&FILE_ATTRIBUTE_DIRECTORY)==directory&&(directory||meta.nNumberOfLinks==1);
}
// Guard every directory component for the duration of the operation.
// Reject UNC/device namespaces. No directory traversal through junctions.
struct Parents {
    std::vector<Handle> locks;
    bool pin(const std::wstring& path){
        if(path.size()<5||path.size()>=1000||path[1]!=L':'||path[2]!=L'\\'||
           path.find(L':',2)!=Wide::npos||path.find(L'/')!=Wide::npos)return false;
        wchar_t drive[]{path[0],L':',L'\\',0};
        const auto type=GetDriveTypeW(drive);
        if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE&&type!=DRIVE_RAMDISK)return false;
        for(size_t off=3;;){
            const auto sep=path.find(L'\\',off);
            if(sep==Wide::npos)return true;
            if(sep==off||path.compare(off,sep-off,L".")==0||path.compare(off,sep-off,L"..")==0)return false;
            auto& f=locks.emplace_back();
            f.h=CreateFileW(path.substr(0,sep).c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            BY_HANDLE_FILE_INFORMATION stat{};
            if(!info(f,stat,true))return false;
            off=sep+1;
        }
    }
};
struct Stamp {
    U file{},time{},size{};
    bool operator==(const Stamp&)const=default;
};
static Stamp stamp(const BY_HANDLE_FILE_INFORMATION& info){
    auto join=[](DWORD high,DWORD low){return U(high)<<32|low;};
    return {join(info.nFileIndexHigh,info.nFileIndexLow),
            join(info.ftLastWriteTime.dwHighDateTime,info.ftLastWriteTime.dwLowDateTime),
            join(info.nFileSizeHigh,info.nFileSizeLow)};
}
enum class Result { ok, busy, denied };
struct Image {Stamp stamp;std::string text;};
static Result snapshot(const std::wstring& path,Image& img,const Stamp* known=nullptr){
    Handle in;
    in.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                     FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(!in){
        const auto err=GetLastError();
        if(err==ERROR_FILE_NOT_FOUND){img={};return Result::ok;}
        return err==ERROR_SHARING_VIOLATION?Result::busy:Result::denied;
    }
    BY_HANDLE_FILE_INFORMATION stat{};
    if(!info(in,stat))return Result::denied;
    img.stamp=stamp(stat);
    if(known&&img.stamp==*known)return Result::ok;
    if(img.stamp.size>maxIni)return Result::denied;
    img.text.resize(size_t(img.stamp.size));
    DWORD got{};
    if(!img.text.empty()&&(!ReadFile(in.h,img.text.data(),DWORD(img.text.size()),&got,nullptr)||
                          got!=img.text.size()))return Result::busy;
    return validUtf8(img.text)?Result::ok:Result::denied;
}
static bool renameFile(Handle& src,const std::wstring& name,bool replace){
    const auto bytes=DWORD(name.size()*sizeof(wchar_t));
    const auto total=DWORD(sizeof(FILE_RENAME_INFO))+bytes;
    std::vector<uint64_t> buffer((total+7u)/8u);
    auto* change=reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    change->ReplaceIfExists=replace?TRUE:FALSE;
    change->FileNameLength=bytes;
    std::memcpy(change->FileName,name.data(),bytes);
    return SetFileInformationByHandle(src.h,FileRenameInfo,change,total)!=FALSE;
}
static bool save(const std::wstring& path,Text text,const Stamp& expected,Stamp& written){
    static std::atomic<U> generation{};
    const auto temp=path+L".w"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(++generation);
    Handle out;
    out.h=CreateFileW(temp.c_str(),GENERIC_WRITE|FILE_READ_ATTRIBUTES|DELETE,0,nullptr,CREATE_NEW,
                      FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION meta{};
    if(!info(out,meta))return false;
    struct Discard{
        HANDLE h;
        ~Discard(){if(h){FILE_DISPOSITION_INFO d{TRUE};SetFileInformationByHandle(h,FileDispositionInfo,&d,sizeof d);}}
    } discard{out.h};
    DWORD n{};
    if(!WriteFile(out.h,text.data(),DWORD(text.size()),&n,nullptr)||n!=text.size()||!FlushFileBuffers(out.h))return false;
    Image check;
    if(snapshot(path,check,&expected)!=Result::ok||!(expected==check.stamp))return false;
    if(!renameFile(out,path,expected.file!=0))return false;
    discard.h=nullptr;
    if(!info(out,meta))return false;
    written=stamp(meta);
    return true;
}
static bool append(const std::wstring& path,Text lines){
    Parents parents;
    if(!parents.pin(path))return false;
    Handle file;
    BY_HANDLE_FILE_INFORMATION stat{};
    auto open=[&](){
        file.h=CreateFileW(path.c_str(),FILE_APPEND_DATA|FILE_READ_ATTRIBUTES|DELETE,FILE_SHARE_READ,
                           nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        return info(file,stat);
    };
    if(!open())return false;
    if(stamp(stat).size>maxLog){
        auto old=path.substr(0,path.size()-4)+L".old.log";
        Handle prior;
        prior.h=CreateFileW(old.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                            OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(prior?!info(prior,stat):GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
        if(!renameFile(file,old,true))return false;
        file.reset();
        if(!open())return false;
    }
    DWORD n{};
    return WriteFile(file.h,lines.data(),DWORD(lines.size()),&n,nullptr)&&n==lines.size();
}

static Text strip(Text s){
    const auto a=s.find_first_not_of(" \t\r\n");
    return a==Text::npos?s.substr(s.size()):s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);
}
static bool eq(Text a,Text b){
    if(a==b)return true;
    if(a.size()>256||b.size()>256)return false;
    return same(widen(a),widen(b));
}
static size_t comment(Text s){
    for(size_t i=1;i<s.size();++i)if(s[i]==';'&&(s[i-1]==' '||s[i-1]=='\t'))return i;
    return s.size();
}
struct Edit {
    std::string section,key;
    std::optional<std::string> value;
    bool valid()const{
        auto plain=[](Text s){return strip(s)==s&&s.find_first_of("\r\n")==Text::npos&&validUtf8(s);};
        return section.size()<=256&&key.size()<=256&&plain(section)&&plain(key)&&!key.empty()&&
            section!="?"&&section.find(']')==Text::npos&&key.find('=')==Text::npos&&
            Text(";#[").find(key.front())==Text::npos&&(!value||(plain(*value)&&comment(*value)==value->size()));
    }
};
struct Span {size_t start,end;};
struct Match {
    size_t insert{Text::npos};
    std::optional<Span> found;
    std::vector<Span> erase;
};
static Match locate(Text text,Text section,Text key,bool erase=false){
    Match result;
    size_t offset=text.starts_with(bom)?bom.size():0;
    bool current=section.empty();
    if(current)result.insert=offset;
    while(offset<text.size()){
        const size_t start=offset;
        const auto lf=text.find('\n',start);
        offset=lf==Text::npos?text.size():lf+1;
        auto row=strip(text.substr(start,offset-start));
        if(row.empty()||row.front()=='#'||row.front()==';')continue;
        if(row.front()=='['){
            auto end=row.rfind(']');
            auto tail=end==Text::npos?Text{}:strip(row.substr(end+1));
            current=end!=Text::npos&&end>1&&(tail.empty()||tail.front()==';'||tail.front()=='#')&&
                eq(strip(row.substr(1,end-1)),section);
            if(current)result.insert=offset;
            continue;
        }
        if(!current)continue;
        const auto delimiter=row.find('=');
        if(!delimiter||delimiter==Text::npos)continue;
        result.insert=offset;
        if(!eq(strip(row.substr(0,delimiter)),key))continue;
        const auto raw=row.substr(delimiter+1);
        const auto value=strip(raw.substr(0,comment(raw)));
        const auto begin=size_t(value.data()-text.data());
        result.found=Span{begin,begin+value.size()};
        if(erase)result.erase.push_back({start,offset});
    }
    return result;
}
static std::optional<std::string> readValue(Text text,Text section,Text key){
    auto match=locate(text,section,key);
    if(!match.found)return {};
    const auto [a,b]=*match.found;
    return std::string(text.substr(a,b-a));
}
static bool edit(std::string& text,const Edit& change){
    if(!change.valid())return false;
    auto match=locate(text,change.section,change.key,!change.value);
    if(!change.value){
        std::string filtered;
        size_t from=0;
        for(auto [a,b]:match.erase){
            filtered.append(text,from,a-from);
            from=b;
        }
        if(from){filtered.append(text,from);text.swap(filtered);}
        return true;
    }
    if(match.found){
        const auto [a,b]=*match.found;
        const bool gap=a==b&&a<text.size()&&text[a]==';'&&a&&
            (text[a-1]==' '||text[a-1]=='\t')&&!change.value->empty();
        if(text.size()-(b-a)+change.value->size()+size_t(gap)>maxIni)return false;
        text.replace(a,b-a,*change.value);
        if(gap)text.insert(a+change.value->size()," ");
        return true;
    }
    const size_t lf=text.find('\n');
    const std::string newline=lf==Text::npos||(lf&&text[lf-1]=='\r')?"\r\n":"\n";
    size_t position=match.insert==Text::npos?text.size():match.insert;
    std::string add;
    if(position&&position!=(text.starts_with(bom)?bom.size():0)&&text[position-1]!='\n')add+=newline;
    if(match.insert==Text::npos)add+="["+change.section+"]"+newline;
    add+=change.key+"="+*change.value+newline;
    if(text.size()+add.size()>maxIni)return false;
    text.insert(position,add);
    return true;
}
static std::optional<int64_t> integer(Text text){
    const bool neg=text.starts_with('-');
    if(neg||text.starts_with('+'))text.remove_prefix(1);
    const bool hex=text.starts_with("0x")||text.starts_with("0X");
    if(hex)text.remove_prefix(2);
    if(text.empty())return {};
    U magnitude{};
    const auto end=text.data()+text.size();
    auto r=std::from_chars(text.data(),end,magnitude,hex?16:10);
    if(r.ec!=std::errc{}||r.ptr!=end||magnitude>U(INT64_MAX)+U(neg))return {};
    if(magnitude>U(INT64_MAX))return INT64_MIN;
    return neg?-int64_t(magnitude):int64_t(magnitude);
}
static float decimal(Text text,float fallback){
    if(auto n=integer(text))return float(*n);
    if(text.starts_with("+-"))return fallback;
    if(text.starts_with('+'))text.remove_prefix(1);
    if(text.empty())return fallback;
    float value{};
    const char* end=text.data()+text.size();
    const auto r=std::from_chars(text.data(),end,value,std::chars_format::general);
    return r.ec==std::errc{}&&r.ptr==end&&std::isfinite(value)?value:fallback;
}
static int boolean(Text s,int fallback){
    if(s=="1"||eq(s,"true")||eq(s,"on"))return TRUE;
    if(s=="0"||eq(s,"false")||eq(s,"off"))return FALSE;
    return fallback;
}
struct PathOrder {
    bool operator()(const std::wstring& a,const std::wstring& b)const{
        return CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_LESS_THAN;
    }
};

class Store {
    struct File {
        std::mutex first;
        bool loaded{},refused{};
        Image disk;
        std::string view;
        std::vector<Edit> edits;
        int version{};
        U nextCheck{},due{};
        bool refresh{};
    };
    struct Lines {
        std::string text;
        unsigned omitted{};
        U due{};
    };
    std::mutex lock;
    bool closing{};
    std::condition_variable wake;
    std::map<std::wstring,std::shared_ptr<File>,PathOrder> configs;
    std::map<std::wstring,Lines,PathOrder> logs;
    std::thread worker;
    std::shared_ptr<File> file(const std::wstring& path){
        std::shared_ptr<File> f;
        {
            std::lock_guard hold(lock);
            const auto found=configs.find(path);
            if(found!=configs.end())f=found->second;
            else{
                if(configs.size()>=64)return {};
                f=std::make_shared<File>();
                configs.emplace(path,f);
            }
            if(f->loaded){
                const auto now=GetTickCount64();
                if(now>=f->nextCheck){
                    f->nextCheck=now+250;
                    f->refresh=true;
                    wake.notify_one();
                }
                return f;
            }
        }
        // Only contenders for the very first read block on that read.
        std::lock_guard first(f->first);
        if(!f->loaded){
            Parents chain;
            Image img;
            const auto loaded=chain.pin(path)?snapshot(path,img):Result::denied;
            std::lock_guard hold(lock);
            f->loaded=true;f->refused=loaded!=Result::ok;
            if(!f->refused){f->disk=std::move(img);f->view=f->disk.text;}
            f->nextCheck=GetTickCount64()+250;
        }
        return f;
    }
    void process(const std::wstring& path,File& f,bool write,std::unique_lock<std::mutex>& hold){
        f.refresh=false;
        const auto before=f.disk.stamp;
        const bool checkOnly=!write&&!f.refused;
        auto batch=write?f.edits:std::vector<Edit>{};
        if(write)f.due=0;
        hold.unlock();
        Image current;
        bool saved=false;
        Stamp written{};
        std::string merged;
        Result status=Result::busy;
        try{
            Parents parents;
            if(!parents.pin(path))status=Result::denied;
            else{
                status=snapshot(path,current,checkOnly?&before:nullptr);
                if(status==Result::ok&&write){
                    merged=current.text;
                    bool fits=true;
                    for(const auto& e:batch)if(!edit(merged,e)){fits=false;break;}
                    if(fits)saved=save(path,merged,current.stamp,written);
                }
            }
        }catch(...){status=Result::busy;}
        hold.lock();
        if(status==Result::ok&&checkOnly&&before==current.stamp)return;
        if(status!=Result::ok){
            if(status==Result::denied)f.refused=true;
            if(write&&!closing&&status==Result::busy)f.due=GetTickCount64()+1000;
            return;
        }
        if(current.text!=f.disk.text||f.refused)f.version=f.version==INT_MAX?1:f.version+1;
        f.refused=false;
        if(saved){
            f.disk={written,std::move(merged)};
            f.edits.erase(f.edits.begin(),f.edits.begin()+batch.size());
        }else f.disk=std::move(current);
        f.view=f.disk.text;
        for(const auto& e:f.edits)if(!edit(f.view,e)){f.refused=true;break;}
        if(!closing&&!f.edits.empty()&&!f.due&&!f.refused)
            f.due=GetTickCount64()+(write?1000:200);
    }
    void run(){
        std::unique_lock hold(lock);
        for(;;){
            const auto now=GetTickCount64();
            U next=UINT64_MAX;
            bool didWork=false;
            for(auto& [path,f]:configs){
                if(!f->loaded)continue;
                const bool write=f->due&&(closing||now>=f->due);
                if(write||f->refresh){process(path,*f,write,hold);didWork=true;}
                else if(f->due)next=(std::min)(next,f->due);
            }
            for(auto& [path,queue]:logs){
                if(!queue.due)continue;
                if(!closing&&now<queue.due){next=(std::min)(next,queue.due);continue;}
                std::string lines;
                lines.swap(queue.text);
                const auto omitted=std::exchange(queue.omitted,0u);
                queue.due=0;
                hold.unlock();
                try{
                    if(omitted)lines+="[modLog] "+std::to_string(omitted)+" lines omitted\r\n";
                    if(!append(path,lines))SHVI_LOG("modLog: unavailable or disallowed plugin log");
                }catch(...){}
                hold.lock();
                didWork=true;
            }
            if(didWork)continue;
            if(closing)return;
            if(next==UINT64_MAX)wake.wait(hold);
            else wake.wait_for(hold,std::chrono::milliseconds(next-now));
        }
    }
public:
    Store():worker([this]{try{run();}catch(...){std::lock_guard hold(lock);closing=true;}}){}
    Store(const Store&)=delete;
    Store& operator=(const Store&)=delete;
    ~Store(){
        {std::lock_guard hold(lock);closing=true;}
        wake.notify_one();
        worker.join();
    }
    std::optional<std::string> get(const std::wstring& path,Text section,Text key){
        auto f=file(path);
        std::lock_guard hold(lock);
        if(!f||f->refused||key.empty())return {};
        return readValue(f->view,section,key);
    }
    int version(const std::wstring& path){
        auto f=file(path);
        std::lock_guard hold(lock);
        return f?f->version:0;
    }
    bool set(const std::wstring& path,Edit change){
        if(!change.valid())return false;
        auto f=file(path);
        std::lock_guard hold(lock);
        if(!f||f->refused||closing||f->edits.size()>=512)return false;
        if(readValue(f->view,change.section,change.key)==change.value)return true;
        std::string text=f->view;
        if(!edit(text,change))return false;
        f->edits.push_back(std::move(change));f->view.swap(text);
        if(!f->due)f->due=GetTickCount64()+200;
        wake.notify_one();
        return true;
    }
    bool line(const std::wstring& path,Text text){
        if(text.size()>maxLog||!validUtf8(text))return false;
        SYSTEMTIME time{};GetLocalTime(&time);
        char date[36]{};
        std::snprintf(date,sizeof date,"[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
                  time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
        while(!text.empty()&&(text.back()=='\r'||text.back()=='\n'))text.remove_suffix(1);
        std::string msg=date;msg+=text;msg+="\r\n";
        if(msg.size()>maxLog)return false;
        std::lock_guard hold(lock);
        if(closing||(logs.size()>=64&&!logs.contains(path)))return false;
        auto& q=logs[path];
        if(q.omitted||q.text.size()+msg.size()>maxLog){
            if(q.omitted!=UINT_MAX)++q.omitted;
            return false;
        }
        q.text+=msg;
        if(!q.due)q.due=GetTickCount64()+120;
        wake.notify_one();
        return true;
    }
};

// The automatic host is pinned for process lifetime. A callback host
// explicitly withdraws services and flushes outside DllMain. In-flight calls
// keep only host-owned state and copies of text, never plugin memory.
static std::shared_ptr<Store>* registry{};
static void shutdown(){
    std::shared_ptr<Store>* retired{};
    {std::lock_guard guard(serviceMutex);retired=std::exchange(registry,nullptr);}
    delete retired;
}
struct Session{
    std::shared_ptr<Store> store;
    std::wstring path;
    explicit operator bool()const noexcept{return !!store;}
};
static Session openSession(void* caller,const char* in,bool logFile){
    const auto plugin=ModuleOf(caller);
    if(!plugin)return {};
    wchar_t name[1024]{};
    const DWORD count=GetModuleFileNameW(plugin,name,1024);
    if(!count||count>=1024)return {};
    auto base=Wide(name,count);
    const auto slash=base.find_last_of(L"\\/");
    if(slash!=Wide::npos)base.remove_prefix(slash+1);
    if(base.size()<=4||!same(base.substr(base.size()-4),L".asi"))return {};
    base.remove_suffix(4);
    std::wstring relative;
    if(in){
        auto n=strnlen_s(in,4097);
        if(!n||n>4096)return {};
        relative=widen(Text(in,n));
        std::replace(relative.begin(),relative.end(),L'/',L'\\');
    }else relative=std::wstring(base)+(logFile?L".log":L".ini");
    if(!allowed(base,relative,logFile))return {};
    std::lock_guard guard(serviceMutex);
    if(!servicesVisible||!g||g->guard.Latched()||!KnownPlugin(plugin))return {};
    auto path=g->pluginDir+L"\\"+relative;
    if(path.size()>=1000)return {};
    if(!registry)registry=new std::shared_ptr<Store>(std::make_shared<Store>());
    return {*registry,std::move(path)};
}
static std::optional<std::string> lookup(void* caller,const char* in,const char* section,const char* key){
    try{
        if(!key||strnlen_s(key,257)>256||(section&&strnlen_s(section,257)>256))return {};
        auto s=openSession(caller,in,false);
        if(s)return s.store->get(s.path,section?section:"",key);
    }catch(...){}
    return {};
}
static int read(void* caller,const char* in,const char* section,const char* key,const char* def,char* out,int cap){
    const auto value=lookup(caller,in,section,key);
    if(value)return copy(*value,out,cap);
    if(def)return copy(def,out,cap);
    if(out&&cap>0)*out=0;
    return -1;
}
static BOOL write(void* caller,const char* in,const char* section,const char* key,const char* value){
    try{
        if(!key||strnlen_s(key,257)>256||(section&&strnlen_s(section,257)>256)||
           (value&&strnlen_s(value,maxIni+1)>maxIni))return FALSE;
        auto s=openSession(caller,in,false);
        if(!s)return FALSE;
        Edit change{section?section:"",key,{}};
        if(value)change.value=value;
        return s.store->set(s.path,std::move(change))?TRUE:FALSE;
    }catch(...){return FALSE;}
}
static int version(void* caller,const char* in){
    try{auto s=openSession(caller,in,false);return s?s.store->version(s.path):0;}
    catch(...){return 0;}
}
static BOOL logLine(void* caller,const char* in,const char* value){
    try{
        if(!value||strnlen_s(value,maxLog+1)>maxLog)return FALSE;
        auto s=openSession(caller,in,true);
        return s&&s.store->line(s.path,value)?TRUE:FALSE;
    }catch(...){return FALSE;}
}
} // namespace vice_config
SHVIX int configGetInt(const char* section,const char* key,int def){
    const auto text=vice_config::lookup(_ReturnAddress(),nullptr,section,key);
    if(!text)return def;
    const auto n=vice_config::integer(*text);
    return n&&*n>=INT_MIN&&*n<=INT_MAX?int(*n):def;
}
SHVIX float configGetFloat(const char* section,const char* key,float def){
    const auto text=vice_config::lookup(_ReturnAddress(),nullptr,section,key);
    return text?vice_config::decimal(*text,def):def;
}
SHVIX BOOL configGetBool(const char* section,const char* key,BOOL def){
    try{
        const auto text=vice_config::lookup(_ReturnAddress(),nullptr,section,key);
        return text?vice_config::boolean(*text,def):def;
    }catch(...){return def;}
}
SHVIX int configGetString(const char* section,const char* key,const char* def,char* out,int cap){
    return vice_config::read(_ReturnAddress(),nullptr,section,key,def,out,cap);
}
SHVIX BOOL configSet(const char* section,const char* key,const char* value){
    return vice_config::write(_ReturnAddress(),nullptr,section,key,value);
}
SHVIX int configVersion(){return vice_config::version(_ReturnAddress(),nullptr);}
SHVIX BOOL modLog(const char* utf8){return vice_config::logLine(_ReturnAddress(),nullptr,utf8);}
SHVIX int configGetStringIn(const char* iniPath,const char* section,const char* key,const char* def,char* out,int cap){
    return vice_config::read(_ReturnAddress(),iniPath?iniPath:"",section,key,def,out,cap);
}
SHVIX BOOL configSetIn(const char* iniPath,const char* section,const char* key,const char* value){
    return iniPath&&vice_config::write(_ReturnAddress(),iniPath,section,key,value);
}
SHVIX int configVersionIn(const char* iniPath){
    return iniPath?vice_config::version(_ReturnAddress(),iniPath):0;
}
SHVIX BOOL modLogIn(const char* logPath,const char* utf8){
    return logPath&&vice_config::logLine(_ReturnAddress(),logPath,utf8);
}
SHVIX int getLogPath(char* out,int cap){
    try{
        std::lock_guard guard(serviceMutex);
        if(servicesVisible&&g&&!g->guard.Latched()&&!g->adapter&&!g->portable){
            const auto& dir=g->host.shviDir;
            const auto* file=g->viceHost?L"\\shvi-vice.log":
                g->family==runner::Family::Vodka?L"\\shvi-vodka.log":L"\\shvi.log";
            return vice_config::copy(Narrow(dir+file),out,cap);
        }
    }catch(...){}
    if(out&&cap>0)*out=0;
    return 0;
}
