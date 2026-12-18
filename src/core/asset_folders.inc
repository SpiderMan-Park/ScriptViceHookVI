// Optional loose game assets. Only the two data trees are visited. No code,
// editor settings or companion files are read from a mod's directory.
template<class F>
void ForEachEntry(const std::wstring& directory,F visit) {
    WIN32_FIND_DATAW entry{};
    Search search{FindFirstFileW((directory+L"\\*").c_str(),&entry)};
    if (search.handle==INVALID_HANDLE_VALUE && GetLastError()==ERROR_FILE_NOT_FOUND) return;
    Require(search.handle!=INVALID_HANDLE_VALUE,SHVI_MOUNT_E_IO,"Cannot enumerate mod directory.");
    do {
        const Wide name=entry.cFileName;
        if (name!=L"." && name!=L"..") visit(name,entry.dwFileAttributes);
    } while (FindNextFileW(search.handle,&entry));
    Require(GetLastError()==ERROR_NO_MORE_FILES,SHVI_MOUNT_E_IO,"Mod enumeration interrupted.");
}

void ReadAssets(Catalog& mod, const std::wstring& dir, const std::string& prefix,
                std::vector<unsigned char>& buffer, unsigned depth=0) {
    Require(depth<14,SHVI_MOUNT_E_LIMIT,"Too many data subdirectories.");
    mod.pins.push_back(Open(dir,true));
    ForEachEntry(dir,[&](Wide name,DWORD attrs) {
        Require(Component(name) && !(attrs&FILE_ATTRIBUTE_REPARSE_POINT),
                SHVI_MOUNT_E_UNSAFE,"Unsafe data path or link.");
        auto key=prefix;
        for (wchar_t ch:name) {
            Require(ch<=127,SHVI_MOUNT_E_UNSAFE,"Expected ASCII game asset names.");
            if (ch>=L'A' && ch<=L'Z') ch+=L'a'-L'A';
            key.push_back(static_cast<char>(ch));
        }
        const auto path=dir+L"\\"+std::wstring(name);
        if (attrs&FILE_ATTRIBUTE_DIRECTORY) {
            Require(prefix!="stream/" && key.size()<SHVI_MOUNT_PATH_CAPACITY &&
                    key.find('.')==std::string::npos,SHVI_MOUNT_E_UNSAFE,"Invalid resource directory.");
            ReadAssets(mod,path,key+"/",buffer,depth+1);
            return;
        }
        if (!VirtualPath(key) || !(game_mount::PlatformTable(key) || game_mount::StreamAsset(key)))
            throw Failure{SHVI_MOUNT_E_UNSAFE,"Unsupported game resource: "+key};
        Require(mod.files.size()<SHVI_MOUNT_MAX_FILES,SHVI_MOUNT_E_LIMIT,"Too many game files.");
        File& file=mod.files.emplace_back();
        file.info.generation=mod.summary.generation;
        file.info.owners=1;
        strcpy_s(file.info.path,key.c_str());
        try {
            mod.pins.push_back(Verify(mod,file,path,buffer));
        } catch (Failure& failure) {
            failure.detail+=" "+key;
            throw;
        }
    });
}

bool Subfolder(const std::wstring& path) {
    const auto attrs=GetFileAttributesW(path.c_str());
    if (attrs==INVALID_FILE_ATTRIBUTES) {
        Require(GetLastError()==ERROR_FILE_NOT_FOUND || GetLastError()==ERROR_PATH_NOT_FOUND,
                SHVI_MOUNT_E_IO,"Cannot inspect resource directory.");
        return false;
    }
    Require((attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))==FILE_ATTRIBUTE_DIRECTORY,
            SHVI_MOUNT_E_UNSAFE,"Expected a local directory without links.");
    return true;
}

void ScanAssets(Catalog& result) {
    Require(result.summary.game_build==profiles::scarlett.build,SHVI_MOUNT_E_BUILD,"Unsupported asset build.");
    Directory root(result.root);
    root.Descend(L"assets");
    result.loose=true;
    result.algorithm=std::make_unique<Algorithm>();
    result.pins=std::move(root.held);
    std::vector<std::wstring> mods;
    ForEachEntry(root.path,[&](Wide name,DWORD attrs) {
        if (!(attrs&FILE_ATTRIBUTE_DIRECTORY) || name.front()==L'.') return;
        Require(mods.size()<4096,SHVI_MOUNT_E_LIMIT,"Too many mod directories.");
        mods.emplace_back(name);
    });
    std::sort(mods.begin(),mods.end());
    struct Owner { size_t index; std::string folder; };
    std::map<std::string,Owner> owners;
    std::vector<unsigned char> buffer(chunkBytes);
    for (const auto& leaf:mods) {
        char label[1024]="(invalid directory)";
        try {
            Require(Component(leaf) && WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,leaf.c_str(),-1,
                    label,sizeof(label),nullptr,nullptr)>0,SHVI_MOUNT_E_UNSAFE,"Invalid mod directory.");
            Catalog mod;
            mod.loose=true;
            mod.summary.generation=result.summary.generation;
            auto dir=root.path+L"\\"+leaf;
            mod.pins.push_back(Open(dir,true));
            const bool nested=Subfolder(dir+L"\\content");
            if (nested) {
                Require(!Subfolder(dir+L"\\platform") && !Subfolder(dir+L"\\stream"),
                        SHVI_MOUNT_E_UNSAFE,"Use one data root per mod.");
                dir+=L"\\content";
                mod.pins.push_back(Open(dir,true));
            }
            mod.algorithm=std::make_unique<Algorithm>();
            if (Subfolder(dir+L"\\platform")) ReadAssets(mod,dir+L"\\platform","platform/",buffer);
            if (Subfolder(dir+L"\\stream")) ReadAssets(mod,dir+L"\\stream","stream/",buffer);
            Require(!mod.files.empty(),SHVI_MOUNT_E_NOT_FOUND,"No supported resources.");
            // Validate the whole folder before exposing any of its files.
            uint64_t addedBytes=0;
            size_t added=0;
            std::set<View> names;
            for (const auto& f:mod.files) {
                const View key=f.info.path;
                Require(names.insert(key).second,SHVI_MOUNT_E_UNSAFE,"Duplicate local game path.");
                const auto it=owners.find(f.info.path);
                if (it==owners.end()) {
                    ++added;
                    addedBytes+=f.info.bytes;
                    continue;
                }
                const auto& other=result.files[it->second.index].info;
                const bool stream=key.starts_with("stream/");
                if (stream || f.info.bytes!=other.bytes || View(f.info.sha256)!=other.sha256)
                    throw Failure{SHVI_MOUNT_E_INTEGRITY,std::string(stream?"Stream conflict: ":"Table conflict: ")+
                        f.info.path+" owned by "+it->second.folder};
            }
            Require(result.files.size()+added<=SHVI_MOUNT_MAX_FILES &&
                    addedBytes<=game_mount::sessionBudget-result.summary.total_bytes,
                    SHVI_MOUNT_E_LIMIT,"Combined resource limit exceeded.");
            for (auto& f:mod.files) {
                auto [it,fresh]=owners.try_emplace(f.info.path,Owner{result.files.size(),label});
                if (!fresh) {
                    ++result.files[it->second.index].info.owners;
                    continue;
                }
                if (View(f.info.path).starts_with("stream/")) ++result.summary.stream_count;
                result.files.push_back(std::move(f));
            }
            result.summary.total_bytes+=addedBytes;
            for (auto& h:mod.pins) result.pins.push_back(std::move(h));
            SHVI_LOG("assets: %s accepted, %zu files, %zu shared",label,mod.files.size(),mod.files.size()-added);
        } catch (const Failure& failure) {
            SHVI_LOG("assets: %s skipped (%d) %s",label,failure.code,failure.detail.c_str());
        }
    }
    std::sort(result.files.begin(),result.files.end(),[](const File& a,const File& b){
        return View(a.info.path)<b.info.path;
    });
    auto& summary=result.summary;
    summary.file_count=static_cast<uint32_t>(result.files.size());
    if (result.files.empty()) {
        summary.scan_status=SHVI_MOUNT_E_NOT_FOUND;
        strcpy_s(summary.detail,"No usable loose resources.");
    } else strcpy_s(summary.detail,"Loose resources from local mod folders.");
}
