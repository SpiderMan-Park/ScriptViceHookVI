// SPDX-License-Identifier: GPL-3.0-or-later
// Included in vice_styles. Only system families and copied local fonts are
// accepted. No system installation, plugin callbacks or external font URLs.
namespace fonts {
constexpr size_t fileLimit=32u<<20, totalLimit=64u<<20;
constexpr int first=64;
static bool same(std::wstring_view a,std::wstring_view b) noexcept {
    return a.size()==b.size() && (a.empty() ||
        CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL);
}
static bool beneath(std::wstring_view path,std::wstring_view folder) noexcept {
    return folder.size()>=3 && path.size()>folder.size() && path[folder.size()]==L'\\' &&
           same(path.substr(0,folder.size()),folder);
}
static bool component(std::wstring_view name) noexcept {
    if(name.empty() || name.size()>255 || name.back()==L'.' || name.back()==L' ' ||
       name.find_first_of(L"*?\"<>:|/\\")!=name.npos)return false;
    for(auto c:name)if(c<32 || c==127)return false;
    auto base=name.substr(0,name.find(L'.'));
    while(!base.empty() && base.back()==L' ')base.remove_suffix(1);
    for(auto bad:{L"CON",L"PRN",L"NUL",L"AUX",L"CONIN$",L"CONOUT$"})if(same(base,bad))return false;
    if(base.size()==4 && (same(base.substr(0,3),L"COM") || same(base.substr(0,3),L"LPT")) &&
       std::wstring_view(L"0123456789\u00b9\u00b2\u00b3").find(base[3])!=name.npos)return false;
    return true;
}
struct Source {
    std::wstring name;
    bool file{},system{};
};
static bool identify(std::wstring name,const std::wstring& folder,Source& out){
    if(name.empty() || name.size()>=1024)return false;
    std::replace(name.begin(),name.end(),L'/',L'\\');
    const auto dot=name.rfind(L'.');
    const auto ext=dot==name.npos?std::wstring_view{}:std::wstring_view(name).substr(dot);
    if(!same(ext,L".ttf") && !same(ext,L".ttc") && !same(ext,L".otf")){
        if(!component(name))return false;
        out={std::move(name),false,false};return true;
    }
    if(name[0]==L'\\')return false;
    if(name.size()<2 || name[1]!=L':'){
        if(folder.empty())return false;
        name=folder+L"\\"+name;
    }
    if(name.size()<5 || name.size()>=1024 || name[1]!=L':' || name[2]!=L'\\' ||
       !((name[0]>=L'A'&&name[0]<=L'Z')||(name[0]>=L'a'&&name[0]<=L'z')))return false;
    for(size_t off=3;;){
        auto end=name.find(L'\\',off);
        if(!component(std::wstring_view(name).substr(off,end-off)))return false;
        if(end==name.npos)break;
        off=end+1;
    }
    wchar_t win[MAX_PATH]{};
    const UINT length=GetWindowsDirectoryW(win,MAX_PATH);
    const bool system=length && length<MAX_PATH && beneath(name,std::wstring(win,length)+L"\\Fonts");
    if(!system&&!beneath(name,folder))return false;
    out={std::move(name),true,system};
    return true;
}
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE p):value(p){}
    Handle(const Handle&)=delete;
    Handle(Handle&& x) noexcept:value(std::exchange(x.value,INVALID_HANDLE_VALUE)){}
    ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
// Check and pin each directory component without following a link, then
// read exactly the validated length by handle. Never give the path to DWrite.
static bool bytes(const Source& src,size_t allowance,std::vector<uint8_t>& data){
    const auto& path=src.name;
    wchar_t drive[]{path[0],L':',L'\\',0};
    if(GetDriveTypeW(drive)!=DRIVE_FIXED)return false;
    std::vector<Handle> pinned;
    for(size_t off=3;;){
        if(pinned.size()>=48)return false;
        const size_t pos=path.find(L'\\',off);
        const bool dir=pos!=path.npos;
        const auto prefix=path.substr(0,pos);
        Handle f(CreateFileW(prefix.c_str(),dir?FILE_READ_ATTRIBUTES:GENERIC_READ,
            dir?FILE_SHARE_READ|FILE_SHARE_WRITE:FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT|(dir?FILE_FLAG_BACKUP_SEMANTICS:FILE_FLAG_SEQUENTIAL_SCAN),nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(f.value==INVALID_HANDLE_VALUE || GetFileType(f.value)!=FILE_TYPE_DISK ||
           !GetFileInformationByHandle(f.value,&info) ||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_DEVICE|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE|
                                   FILE_ATTRIBUTE_RECALL_ON_OPEN|FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) ||
           !!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=dir)return false;
        if(dir){pinned.push_back(std::move(f));off=pos+1;continue;}
        const DWORD n=info.nFileSizeLow;
        if(info.nFileSizeHigh || n<12 || n>fileLimit || n>allowance ||
           (!src.system && info.nNumberOfLinks!=1))return false;
        data.resize(n);
        DWORD got{};
        return ReadFile(f.value,data.data(),n,&got,nullptr) && got==n;
    }
}
struct Family {
    Ptr<IDWriteFactory5> dw;
    Ptr<IDWriteInMemoryFontFileLoader> loader;
    Ptr<IDWriteFontCollection1> collection;
    std::wstring name;
    uint32_t index{};
    size_t size{};
    int weight=400;
    bool registered{};
    ~Family(){
        collection.Reset();
        if(registered)dw->UnregisterFontFileLoader(loader.Get());
    }
    bool load(const Source& src,size_t allowance){
        if(FAILED(DWriteCreateFactory(src.file?DWRITE_FACTORY_TYPE_ISOLATED:DWRITE_FACTORY_TYPE_SHARED,
                            __uuidof(IDWriteFactory5),reinterpret_cast<IUnknown**>(dw.GetAddressOf()))))return false;
        if(!src.file){
            BOOL exists{};
            if(FAILED(dw->GetSystemFontCollection(FALSE,&collection,FALSE)) ||
               FAILED(collection->FindFamilyName(src.name.c_str(),&index,&exists)) || !exists)return false;
            name=src.name;return true;
        }
        std::vector<uint8_t> buffer;
        if(!bytes(src,allowance,buffer) || FAILED(dw->CreateInMemoryFontFileLoader(&loader)) ||
           FAILED(dw->RegisterFontFileLoader(loader.Get())))return false;
        registered=true;
        Ptr<IDWriteFontFile> file;
        // A null owner asks the system loader for its own immutable copy.
        if(FAILED(loader->CreateInMemoryFontFileReference(dw.Get(),buffer.data(),UINT32(buffer.size()),
                                                         nullptr,&file)))return false;
        BOOL supported{};
        DWRITE_FONT_FILE_TYPE type{};
        DWRITE_FONT_FACE_TYPE kind{};
        UINT32 faces{};
        if(FAILED(file->Analyze(&supported,&type,&kind,&faces)) || !supported || !faces || faces>128 ||
           (kind!=DWRITE_FONT_FACE_TYPE_CFF && kind!=DWRITE_FONT_FACE_TYPE_TRUETYPE &&
            kind!=DWRITE_FONT_FACE_TYPE_OPENTYPE_COLLECTION))return false;
        Ptr<IDWriteFontSetBuilder1> builder;
        Ptr<IDWriteFontSet> set;
        if(FAILED(dw->CreateFontSetBuilder(&builder)) || FAILED(builder->AddFontFile(file.Get())) ||
           FAILED(builder->CreateFontSet(&set)) || !set->GetFontCount() ||
           FAILED(dw->CreateFontCollectionFromFontSet(set.Get(),&collection)))return false;
        Ptr<IDWriteFontFamily> family;
        Ptr<IDWriteLocalizedStrings> labels;
        Ptr<IDWriteFont> original;
        UINT32 count{};
        if(FAILED(collection->GetFontFamily(0,&family)) || FAILED(family->GetFont(0,&original)) ||
           FAILED(family->GetFamilyNames(&labels)) || FAILED(labels->GetStringLength(0,&count)) ||
           !count || count>255)return false;
        name.resize(count+1);
        if(FAILED(labels->GetString(0,name.data(),count+1)))return false;
        name.resize(count);
        weight=int(original->GetWeight());size=buffer.size();
        return true;
    }
};
struct Face {
    std::shared_ptr<Family> family;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STYLE style;
    bool check() const{
        Ptr<IDWriteFontFamily> group;
        Ptr<IDWriteFont> selected;
        Ptr<IDWriteFontFace> actual;
        return SUCCEEDED(family->collection->GetFontFamily(family->index,&group)) &&
               SUCCEEDED(group->GetFirstMatchingFont(weight,DWRITE_FONT_STRETCH_NORMAL,style,&selected)) &&
               SUCCEEDED(selected->CreateFontFace(&actual)) && actual->GetGlyphCount()!=0;
    }
};
struct Slot {
    void* owner;
    int id;
    Source src;
    int weight;
    bool italic;
    Face face;
};
static bool supported(){
    static const bool ok=[]{
        Ptr<IDWriteFactory5> dw;
        return SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory5),
                                             reinterpret_cast<IUnknown**>(dw.GetAddressOf())));
    }();
    return ok;
}
} // namespace fonts
