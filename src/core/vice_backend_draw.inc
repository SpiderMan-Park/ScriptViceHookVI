// SPDX-License-Identifier: GPL-3.0-or-later
// Included once in namespace shvi. This adapter only consumes a published
// SHVI frame. No process discovery, DLL loading, hooks, windows or GPU objects.
namespace vice_backend_draw {
using Color=std::uint32_t;
struct Api {
    void (*drawRect)(float,float,float,float,Color){};
    void (*drawTextFont)(const char*,float,float,float,Color,int,int){};
    float (*getTextWidthFont)(const char*,float,int){};
    float (*getTextHeight)(const char*,float,int){};
    void (*drawLine)(float,float,float,float,float,Color){};
    void (*drawPoly)(const float*,int,Color){};
    void (*drawGradient)(float,float,float,float,Color,Color,int,float,float){};
    void (*clipBegin)(float,float,float,float){};
    void (*clipEnd)(){};
    int (*createTexture)(const char*){};
    int (*createTextureFromPixels)(const Color*,int,int){};
    int (*setTexturePixels)(int,const Color*,int,int){};
    int (*getImageInfo)(int,int*,int*,int*,int*){};
    void (*preloadTextures)(const int*,int){};
    void (*releaseTexture)(int){};
    void (*drawImage)(int,float,float,float,float,float){};
    void (*drawImageFrame)(int,int,float,float,float,float,float){};
    void (*drawImagePart)(int,float,float,float,float,float,float,float,float,float){};
    void (*drawImageAdd)(int,float,float,float,float,Color){};
};
struct Texture {
    void* owner{};
    int host=-1; // zero belongs to the host and is valid
    std::wstring path;
    std::vector<Color> premultiplied;
    struct Variant { Color rgb{};int host=-1;bool stale{}; };
    std::vector<Variant> variants;
    int width{},height{},frames{},duration{};
};
struct Report { unsigned drawn{},unsupported{},missing{}; };
static std::mutex lock;
static std::atomic<bool> enabled{};
static Api api;
static std::map<Color,Texture> textures;
static Color sequence{}; // SHVI never hands a retired local id back to a new owner
static Report report;
static std::uint64_t atBind{},lastSubmission{},publishedAt{};
inline bool active(){return enabled.load(std::memory_order_acquire);}

template<class Resolve>bool bind(Resolve resolve){
    Api a{};
    auto get=[&](auto& slot,const char* name){
        auto fn=resolve(name);
        static_assert(sizeof(fn)==sizeof(slot));
        if(!fn)return false;
        std::memcpy(&slot,&fn,sizeof fn);
        return true;
    };
#define SHVI_DRAW_NEEDS(member) if(!get(a.member,#member))return false
    SHVI_DRAW_NEEDS(drawRect);SHVI_DRAW_NEEDS(drawTextFont);
    SHVI_DRAW_NEEDS(getTextWidthFont);SHVI_DRAW_NEEDS(getTextHeight);
    SHVI_DRAW_NEEDS(drawLine);SHVI_DRAW_NEEDS(drawPoly);SHVI_DRAW_NEEDS(drawGradient);
    SHVI_DRAW_NEEDS(clipBegin);SHVI_DRAW_NEEDS(clipEnd);
    SHVI_DRAW_NEEDS(createTexture);SHVI_DRAW_NEEDS(createTextureFromPixels);
    SHVI_DRAW_NEEDS(setTexturePixels);SHVI_DRAW_NEEDS(getImageInfo);
    SHVI_DRAW_NEEDS(preloadTextures);SHVI_DRAW_NEEDS(releaseTexture);
    SHVI_DRAW_NEEDS(drawImage);SHVI_DRAW_NEEDS(drawImageFrame);
    SHVI_DRAW_NEEDS(drawImagePart);SHVI_DRAW_NEEDS(drawImageAdd);
#undef SHVI_DRAW_NEEDS
    std::lock_guard hold(lock);
    if(active())return false;
    api=a;
    atBind=lastSubmission=draw::List().Generation();
    publishedAt=0;
    enabled.store(true,std::memory_order_release);
    return true;
}
static auto discard(std::map<Color,Texture>::iterator pos){
    const int raw=pos->second.host;
    for(const auto& v:pos->second.variants)api.releaseTexture(v.host);
    auto next=textures.erase(pos);
    // createTexture shares one host id per path, across all owners.
    if(std::none_of(textures.begin(),textures.end(),[=](const auto& pair){return pair.second.host==raw;}))
        api.releaseTexture(raw);
    return next;
}
inline void reset(){
    std::lock_guard hold(lock);
    enabled.store(false,std::memory_order_release);
    while(!textures.empty())discard(textures.begin());
    api={};
    report={};
}
inline void TextureFreeOwner(void* owner){
    std::lock_guard hold(lock);
    for(auto pos=textures.begin();pos!=textures.end();){
        if(pos->second.owner==owner)pos=discard(pos);
        else ++pos;
    }
}
inline bool DropDecoded(void* owner,Color id){
    std::lock_guard hold(lock);
    const auto pos=textures.find(id);
    if(!active()||!owner||pos==textures.end()||owner!=pos->second.owner)return false;
    if(!pos->second.path.empty()){
        api.releaseTexture(pos->second.host);
        pos->second.width=pos->second.height=0;
    }
    return true;
}
inline bool FreeImage(void* owner,Color id){
    std::lock_guard hold(lock);
    const auto pos=textures.find(id);
    if(!owner||pos==textures.end()||owner!=pos->second.owner)return false;
    discard(pos);
    return true;
}
inline bool TextureExists(Color id){
    std::lock_guard hold(lock);
    return active()&&textures.contains(id);
}
inline bool supportsTint(Color id,Color rgba){
    std::lock_guard hold(lock);
    const auto i=textures.find(id);
    return i!=textures.end()&&(!(rgba&255u)||(rgba>>8)==0xffffffu||!i->second.premultiplied.empty());
}
inline Color TextureAdd(const std::wstring& path,void* owner){
    if(path.empty()||path.size()>32767||path.find(L'\0')!=std::wstring::npos)return 0;
    try{
        std::lock_guard hold(lock);
        if(!active())return 0;
        for(const auto& [id,t]:textures)
            if(t.owner==owner&&_wcsicmp(path.c_str(),t.path.c_str())==0)return id;
        if(sequence>=INT_MAX||textures.size()>=4096)return 0;
        const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.data(),int(path.size()),nullptr,0,nullptr,nullptr);
        if(n<=0)return 0;
        std::string utf8(size_t(n),'\0');
        if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path.data(),int(path.size()),utf8.data(),n,nullptr,nullptr)!=n)return 0;
        Texture t;
        t.owner=owner;t.path=path;
        const auto id=++sequence;
        auto& pending=textures.emplace(id,std::move(t)).first->second;
        pending.host=api.createTexture(utf8.c_str());
        if(pending.host<0){textures.erase(id);return 0;}
        return id;
    }catch(...){return 0;}
}
// Straight BGRA in SHVI, premultiplied BGRA in the public host API.
constexpr Color multiply(Color bgra,Color r,Color g,Color b){
    return (bgra&0xff000000u)|((((bgra>>16&255u)*r+127u)/255u)<<16)|
           ((((bgra>>8&255u)*g+127u)/255u)<<8)|(((bgra&255u)*b+127u)/255u);
}
inline Color Pixels(void* owner,Color id,const Color* bgra,int width,int height){
    if(!owner||!bgra||width<1||height<1||width>4096||height>4096||size_t(width)*height>(4u<<20))return 0;
    try{
        const size_t count=size_t(width)*height;
        std::vector<Color> converted(count);
        for(size_t i=0;i<count;++i){
            auto a=bgra[i]>>24;
            converted[i]=multiply(bgra[i],a,a,a);
        }
        std::lock_guard hold(lock);
        if(!active())return 0;
        size_t total=count;
        for(const auto& p:textures)if(p.first!=id)total+=p.second.premultiplied.size();
        if(total>(16u<<20))return 0;
        if(id){
            const auto pos=textures.find(id);
            if(pos==textures.end()||pos->second.owner!=owner||pos->second.premultiplied.empty()||
               !api.setTexturePixels(pos->second.host,converted.data(),width,height))return 0;
        }else{
            if(sequence>=INT_MAX||textures.size()>=4096)return 0;
            id=++sequence;
            auto& pending=textures.try_emplace(id).first->second;
            pending.host=api.createTextureFromPixels(converted.data(),width,height);
            if(pending.host<0){textures.erase(id);return 0;}
        }
        auto& t=textures.at(id);
        t.owner=owner;t.premultiplied=std::move(converted);
        t.width=width;t.height=height;t.frames=1;t.duration=0;
        for(auto& v:t.variants)v.stale=true;
        return id;
    }catch(...){return 0;}
}
static bool info(Texture& t){
    if(t.width>0&&t.height>0)return true;
    int w{},h{},n{},ms{};
    if(!api.getImageInfo(t.host,&w,&h,&n,&ms)||w<=0||h<=0||n<=0||ms<0)return false;
    t.width=w;t.height=h;t.frames=n;t.duration=ms;
    return true;
}
inline bool ImageSize(Color id,int& w,int& h,int* frames=nullptr,int* duration=nullptr){
    std::lock_guard hold(lock);
    const auto p=textures.find(id);
    if(!active()||p==textures.end()||!info(p->second))return false;
    const auto& t=p->second;
    w=t.width;h=t.height;
    if(frames)*frames=t.frames;
    if(duration)*duration=t.duration;
    return true;
}
static void preload(void* owner,const int* ids,int n){
    std::lock_guard hold(lock);
    if(!active())return;
    int batch[64]{},used=0;
    auto add=[&](const Texture& t){
        if(!t.path.empty()&&used<64&&std::find(batch,batch+used,t.host)==batch+used)
            batch[used++]=t.host;
    };
    if(ids){
        for(int i=0;i<n&&used<64;++i){
            auto t=textures.find(Color(ids[i]));
            if(t!=textures.end()&&owner==t->second.owner)add(t->second);
        }
    }else for(const auto& pair:textures)add(pair.second);
    if(used)api.preloadTextures(batch,used);
}
inline void Preload(void* owner,const int* ids,int n){
    if(owner&&ids&&n>0)preload(owner,ids,(std::min)(n,4096));
}
inline void WarmRegisteredImages(){preload(nullptr,nullptr,0);}
// The public host uses 1 for Impact, 2 for a bold condensed face.
constexpr int face(int font){return font==draw::kFontDisplay?1:font==draw::kFontBold?2:0;}
inline float measure(const char* text,float size,int font){
    std::lock_guard hold(lock);
    if(!active()||!text||strnlen_s(text,4097)>4096||!(size>0&&size<=1))return 0;
    return api.getTextWidthFont(text,size,face(font));
}
inline float height(const char* text,float size,int font){
    std::lock_guard hold(lock);
    if(!active()||!text||strnlen_s(text,4097)>4096||!(size>0&&size<=1))return 0;
    return api.getTextHeight(text,size,face(font));
}
static int tint(Texture& t,Color rgb){
    if(rgb==0xffffffu)return t.host;
    if(t.premultiplied.empty())return -1; // no public readback for a file
    auto& cache=t.variants;
    auto pos=std::find_if(cache.begin(),cache.end(),[=](const auto& v){return v.rgb==rgb;});
    if(pos!=cache.end()&&!pos->stale)return pos->host;
    if(pos==cache.end()&&cache.size()>=8)return -1;
    auto px=t.premultiplied;
    for(auto& v:px)v=multiply(v,rgb>>16,rgb>>8&255u,rgb&255u);
    if(pos!=cache.end()){
        if(!api.setTexturePixels(pos->host,px.data(),t.width,t.height))return -1;
        pos->stale=false;
        return pos->host;
    }
    cache.reserve(8);
    const int id=api.createTextureFromPixels(px.data(),t.width,t.height);
    if(id>=0)cache.push_back({rgb,id,false});
    return id;
}
static void image(const draw::Item& i,int clips){
    const auto it=textures.find(i.texture);
    if(it==textures.end()){++report.missing;return;}
    auto& t=it->second;
    if(i.kind==draw::Item::Kind::ImageAdd){
        if(clips||i.h<=0||!(i.rgba&255u)||!(i.rgba>>8))return;
        api.drawImageAdd(t.host,i.x,i.y,i.w,i.h,i.rgba);
        ++report.drawn;
        return;
    }
    const float opacity=float(i.rgba&255u)/255.f;
    if(!opacity){
        // SHVI clients can use a transparent draw as a warm-up request.
        if(!t.path.empty())api.preloadTextures(&t.host,1);
        return;
    }
    const int host=tint(t,i.rgba>>8);
    if(host<0){++report.unsupported;return;}
    if(i.u0!=0||i.v0!=0||i.u1!=1||i.v1!=1){
        if(i.imageFrame>=0){++report.unsupported;return;}
        if(!info(t)){++report.missing;return;}
        const float w=float(t.width),h=float(t.height);
        api.drawImagePart(host,i.u0*w,i.v0*h,(i.u1-i.u0)*w,(i.v1-i.v0)*h,i.x,i.y,i.w,i.h,opacity);
    }else if(i.imageFrame>=0)
        api.drawImageFrame(host,i.imageFrame,i.x,i.y,i.w,i.h,opacity);
    else api.drawImage(host,i.x,i.y,i.w,i.h,opacity);
    ++report.drawn;
}
static void gradient(const draw::Item& i){
    if((i.rgba==i.tr&&i.bl==i.br)||(i.rgba==i.bl&&i.tr==i.br)){
        api.drawGradient(i.x,i.y,i.w,i.h,i.rgba,i.br,int(i.rgba==i.bl),i.scale,i.u0);
    }else{
        // Four independent corners are a SHVI extension. Approximate a
        // bilinear fill by thin horizontal strips of native gradients.
        if(i.scale>0||i.u0>0){++report.unsupported;return;}
        for(unsigned row=0;row<32;++row){
            auto mix=[&](Color a,Color b){
                Color color=0;
                const unsigned k=2*row+1;
                for(unsigned shift=0;shift<32;shift+=8)
                    color|=((((a>>shift)&255u)*(64-k)+((b>>shift)&255u)*k+32)/64)<<shift;
                return color;
            };
            api.drawGradient(i.x,i.y+i.h*float(row)/32.f,i.w,i.h/32.f,mix(i.rgba,i.bl),mix(i.tr,i.br),1,0,0);
        }
    }
    ++report.drawn;
}
inline Report lastReport(){std::lock_guard hold(lock);return report;}
// Call exactly once from the host's script frame, after SHVI publishes.
// ViceHook clears its overlay every frame, so retaining the front list is
// important when the guest driver keeps a frame during a short pause.
inline void submit(){
    if(!active())return;
    std::lock_guard hold(lock);
    if(!active())return;
    report={};
    // A new host session may still see the previous immutable front frame.
    // Never publish it, and expire a stalled guest just as the standalone UI does.
    const auto generation=draw::List().Generation();
    if(generation==atBind)return;
    const auto now=GetTickCount64();
    if(lastSubmission!=generation){lastSubmission=generation;publishedAt=now;}
    else if(now-publishedAt>500)return;
    const auto front=draw::List().Front();
    int clips=0;
    try{
        using Kind=draw::Item::Kind;
        // Child mode does not own the host mask lifetime. Never replay an
        // unexpected masked subtree as visible, unmasked HUD content.
        size_t masks=0;
        for(const auto& i:*front){
            if(masks&&i.kind!=Kind::MaskPush&&i.kind!=Kind::MaskPop&&
               i.kind!=Kind::ClipPush&&i.kind!=Kind::ClipPop)continue;
            switch(i.kind){
            case Kind::MaskPush:++masks;++report.unsupported;break;
            case Kind::MaskPop:if(masks)--masks;break;
            case Kind::ClipPush:api.clipBegin(i.x,i.y,i.w,i.h);++clips;break;
            case Kind::ClipPop:if(clips){--clips;api.clipEnd();}break;
            case Kind::Rect:api.drawRect(i.x,i.y,i.w,i.h,i.rgba);++report.drawn;break;
            case Kind::Line:api.drawLine(i.x,i.y,i.w,i.h,i.scale,i.rgba);++report.drawn;break;
            case Kind::Polygon:
                if(i.points.size()>=6&&i.points.size()<=128&&i.points.size()%2==0){
                    api.drawPoly(i.points.data(),int(i.points.size()/2),i.rgba);++report.drawn;
                }
                break;
            case Kind::Text:
                api.drawTextFont(i.text.c_str(),i.x,i.y,i.scale*overlay::kTextScale,i.rgba,i.align,face(i.font));
                ++report.drawn;break;
            case Kind::Image:case Kind::ImageAdd:image(i,clips);break;
            case Kind::Gradient:gradient(i);break;
            case Kind::MotionBlur:++report.unsupported;break;
            }
        }
    }catch(...){++report.missing;}
    while(clips>0){--clips;api.clipEnd();}
}
} // namespace vice_backend_draw
