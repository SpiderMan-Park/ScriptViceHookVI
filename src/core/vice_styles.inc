// SPDX-License-Identifier: GPL-3.0-or-later
// ViceHook 0.35 text styles. DirectWrite produces a CPU coverage image on
// the submitting thread. No renderer, plugin, COM or game pointer is recorded
// in a layer. A texture id is immutable and retired by the ordinary overlay.
#pragma comment(lib,"dwrite.lib")
namespace vice_styles {
template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
#include "vice_font_faces.inc"
struct Style {
    uint32_t size;
    int font;
    float textSize;
    uint32_t rgba,rgbaBottom;
    float outline;
    uint32_t outlineRgba;
    float shadowX,shadowY,shadowBlur;
    uint32_t shadowRgba;
    float tracking;
    int noKerning,align,fit;
    float lineSpacing;
    bool operator==(const Style&) const=default;
};
static_assert(sizeof(Style)==64 && offsetof(Style,lineSpacing)==60);
static bool readStyle(const Style* in,Style& out) noexcept {
    if(!in)return false;
    __try {
        uint32_t n{};
        std::memcpy(&n,in,4);
        if(n<8)return false;
        out={};
        std::memcpy(&out,in,(std::min)(size_t(n&~3u),sizeof(Style)));
        out.size=sizeof(Style);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
static size_t copyText(const char* src,char (&out)[4097]) noexcept {
    if(!src)return 0;
    __try{
        const size_t n=strnlen_s(src,sizeof(out));
        if(!n||n==sizeof(out))return 0;
        std::memcpy(out,src,n);out[n]=0;return n;
    }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
struct Sprite {
    int w{},h{};
    float dx{},dy{};
    std::vector<uint32_t> bgra;
};
// No COM apartment or UI thread required. This renderer is borrowed
// synchronously by IDWriteTextLayout::Draw and owns its private DIB.
struct Writer final: IDWriteTextRenderer {
    Ptr<IDWriteBitmapRenderTarget1> target;
    Ptr<IDWriteRenderingParams> params;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=__uuidof(IUnknown)&&id!=__uuidof(IDWriteTextRenderer)&&
           id!=__uuidof(IDWritePixelSnapping))return E_NOINTERFACE;
        *out=static_cast<IDWriteTextRenderer*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return 2;}
    ULONG STDMETHODCALLTYPE Release() override{return 1;}
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*,BOOL* v) override{*v=FALSE;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*,DWRITE_MATRIX* m) override{
        *m={1,0,0,1,0,0};return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*,FLOAT* v) override{*v=1.f;return S_OK;}
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*,FLOAT x,FLOAT y,DWRITE_MEASURING_MODE mode,
            const DWRITE_GLYPH_RUN* run,const DWRITE_GLYPH_RUN_DESCRIPTION*,IUnknown*) override {
        return target->DrawGlyphRun(x,y,mode,run,params.Get(),RGB(255,255,255),nullptr);
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*,FLOAT,FLOAT,const DWRITE_UNDERLINE*,IUnknown*) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*,FLOAT,FLOAT,const DWRITE_STRIKETHROUGH*,IUnknown*) override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*,FLOAT,FLOAT,IDWriteInlineObject*,BOOL,BOOL,IUnknown*) override{
        return E_NOTIMPL;
    }
    bool mask(IDWriteFactory* dw,IDWriteTextLayout* layout,int w,int h,float x,float y,std::vector<uint8_t>& a){
        Ptr<IDWriteGdiInterop> gdi;
        Ptr<IDWriteBitmapRenderTarget> bitmap;
        if(FAILED(dw->GetGdiInterop(&gdi)) ||
           FAILED(gdi->CreateBitmapRenderTarget(nullptr,UINT(w),UINT(h),&bitmap)) ||
           FAILED(bitmap.As(&target)) || FAILED(target->SetPixelsPerDip(1.f)) ||
           FAILED(target->SetTextAntialiasMode(DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE)) ||
           FAILED(dw->CreateCustomRenderingParams(2.2f,0,0,DWRITE_PIXEL_GEOMETRY_FLAT,
                       DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,&params)))return false;
        HDC dc=target->GetMemoryDC();
        DIBSECTION dib{};
        if(!dc||GetObjectW(GetCurrentObject(dc,OBJ_BITMAP),sizeof(dib),&dib)!=sizeof(dib) ||
           !dib.dsBm.bmBits || dib.dsBm.bmBitsPixel!=32 || dib.dsBm.bmWidthBytes<w*4 ||
           dib.dsBm.bmHeight<h)return false;
        auto* const bits=static_cast<uint8_t*>(dib.dsBm.bmBits);
        const size_t stride=size_t(dib.dsBm.bmWidthBytes);
        std::memset(bits,0,stride*h);
        if(FAILED(layout->Draw(nullptr,this,x,y)) || !GdiFlush())return false;
        for(int i=0;i<h;++i){
            auto* row=bits+stride*(dib.dsBmih.biHeight<0?i:dib.dsBm.bmHeight-1-i);
            for(int j=0;j<w;++j)a[size_t(i)*w+j]=row[j*4+1];
        }
        return true;
    }
};
static bool makeLayout(IDWriteFactory* dw,const Style& s,const std::wstring& text,float px,
                       float width,Ptr<IDWriteTextLayout1>& layout,DWRITE_TEXT_METRICS& metrics,
                       const fonts::Face& custom){
    struct Face {const wchar_t* name;DWRITE_FONT_WEIGHT weight;DWRITE_FONT_STRETCH stretch;};
    static constexpr Face faces[]={
        {L"Segoe UI",DWRITE_FONT_WEIGHT_SEMI_BOLD,DWRITE_FONT_STRETCH_NORMAL},
        {L"Impact",DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STRETCH_NORMAL},
        {L"Bahnschrift",DWRITE_FONT_WEIGHT_BOLD,DWRITE_FONT_STRETCH_CONDENSED},
        {L"Bahnschrift",DWRITE_FONT_WEIGHT_SEMI_BOLD,DWRITE_FONT_STRETCH_SEMI_CONDENSED},
        {L"Bahnschrift",DWRITE_FONT_WEIGHT_LIGHT,DWRITE_FONT_STRETCH_NORMAL},
        {L"Georgia",DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STRETCH_NORMAL}
    };
    const auto& face=faces[s.font>=0&&s.font<6?s.font:0];
    Ptr<IDWriteTextFormat> fmt;
    Ptr<IDWriteTextLayout> raw;
    const DWRITE_TEXT_RANGE all{0,UINT32(text.size())};
    const auto& family=custom.family;
    if(FAILED(dw->CreateTextFormat(family?family->name.c_str():face.name,
                                 family?family->collection.Get():nullptr,
                                 family?custom.weight:face.weight,family?custom.style:DWRITE_FONT_STYLE_NORMAL,
                                 family?DWRITE_FONT_STRETCH_NORMAL:face.stretch,
                                 px,L"en-us",&fmt)) ||
       FAILED(fmt->SetWordWrapping(width>0 && (s.fit==1||s.fit==2)?
                                   DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP)) ||
       FAILED(dw->CreateTextLayout(text.data(),all.length,fmt.Get(),width>0?width:65536.f,65536.f,&raw)) ||
       FAILED(raw.As(&layout)) || FAILED(layout->SetPairKerning(!s.noKerning,all)) ||
       FAILED(layout->SetCharacterSpacing(0,s.tracking*px,0,all)) ||
       FAILED(layout->GetMetrics(&metrics)) || !metrics.lineCount || metrics.lineCount>512)return false;
    if(s.lineSpacing>0 && s.lineSpacing!=1){
        std::vector<DWRITE_LINE_METRICS> lines(metrics.lineCount);
        UINT32 n{};
        if(FAILED(layout->GetLineMetrics(lines.data(),metrics.lineCount,&n))||!n ||
           FAILED(layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                   lines[0].height*s.lineSpacing,lines[0].baseline)))return false;
    }
    if(width<=0 && FAILED(layout->SetMaxWidth((std::max)(1.f,metrics.widthIncludingTrailingWhitespace))))return false;
    if(FAILED(layout->SetTextAlignment(s.align==1?DWRITE_TEXT_ALIGNMENT_CENTER:
                                      s.align==2?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING)))return false;
    return SUCCEEDED(layout->GetMetrics(&metrics)) && std::isfinite(metrics.width) &&
           std::isfinite(metrics.widthIncludingTrailingWhitespace) &&
           std::isfinite(metrics.height) && std::isfinite(metrics.left);
}
// Two chamfer passes give a rounded alpha outline in linear time, including
// fractional coverage. A moving average softens the shadow independently.
static void expand(std::vector<uint8_t>& a,int w,int h,float radius){
    std::vector<float> d(a.size());
    for(size_t i=0;i<a.size();++i)d[i]=a[i]?1.f-a[i]/255.f:radius+2.f;
    for(int step:{1,-1}){
        for(int y=step>0?0:h-1;y>=0&&y<h;y+=step)for(int x=step>0?0:w-1;x>=0&&x<w;x+=step){
            const int i=y*w+x,j=i-step*w;
            auto& v=d[i];
            if(x-step>=0&&x-step<w)v=(std::min)(v,d[i-step]+1);
            if(y-step<0||y-step>=h)continue;
            v=(std::min)(v,d[j]+1);
            if(x>0)v=(std::min)(v,d[j-1]+1.414214f);
            if(x+1<w)v=(std::min)(v,d[j+1]+1.414214f);
        }
    }
    for(size_t i=0;i<a.size();++i)a[i]=uint8_t(255.f*std::clamp(1+radius-d[i],0.f,1.f)+.5f);
}
static void soften(std::vector<uint8_t>& a,int w,int h,int radius){
    std::vector<uint8_t> b(a.size());
    auto pass=[](const auto& from,auto& to,int n,int lines,int step,int stride,int r){
        const int count=2*r+1;
        for(int row=0;row<lines;++row){
            const int base=row*stride;
            int sum=0;
            for(int i=-r;i<n;++i){
                if(i+r<n)sum+=from[base+(i+r)*step];
                if(i>r)sum-=from[base+(i-r-1)*step];
                if(i>=0)to[base+i*step]=uint8_t((sum+r)/count);
            }
        }
    };
    for(int k=0;k<3;++k)if(const int r=(radius+k)/3){
        pass(a,b,w,h,1,w,r);
        pass(b,a,h,w,w,1,r);
    }
}
static uint32_t gradient(uint32_t top,uint32_t bottom,int y,int span){
    if(!bottom||span<=0)return top;
    uint32_t color=0;
    y=std::clamp(y,0,span);
    for(unsigned shift=0;shift<32;shift+=8){
        const unsigned a=(top>>shift)&255u,b=(bottom>>shift)&255u;
        color|=((a*(span-y)+b*y+span/2)/span)<<shift;
    }
    return color;
}
// Source is straight 0xRRGGBBAA, destination is the host's straight BGRA8.
static void over(uint32_t& dest,uint32_t src,unsigned coverage){
    const unsigned a=((src&255)*coverage+127)/255;
    if(!a)return;
    const unsigned b=((dest>>24)*(255-a)+127)/255;
    uint32_t v=(a+b)<<24;
    for(unsigned shift=0;shift<24;shift+=8){
        const unsigned c=(src>>(shift+8))&255u,p=(dest>>shift)&255u;
        v|=((c*a+p*b+(a+b)/2)/(a+b))<<shift;
    }
    dest=v;
}
constexpr size_t maxArea=1024*1024,maxCache=24*maxArea,maxPictures=160;
static bool decode(std::string_view utf8,std::wstring& text){
    if(utf8.empty() || utf8.size()>4096)return false;
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(utf8.size()),nullptr,0);
    if(count<=0)return false;
    text.resize(size_t(count));
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(utf8.size()),text.data(),count)==count;
}
struct Extent {float width{},height{};};
static bool raster(const Style& s,std::string_view utf8,float w,float h,float screenH,Sprite& result,
                   const fonts::Face& custom={},Extent* measure=nullptr){
    std::wstring text;
    if(!(s.textSize>0) || s.textSize*screenH>2048 || std::abs(s.tracking)>64 ||
       s.lineSpacing>64 || !decode(utf8,text))return false;
    Ptr<IDWriteFactory> dw;
    if(custom.family)dw=custom.family->dw.Get();
    else if(FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(dw.GetAddressOf()))))return false;
    Ptr<IDWriteTextLayout1> layout;
    DWRITE_TEXT_METRICS m{};
    const int full=(std::max)(6,int(s.textSize*screenH+.5f));
    if(!makeLayout(dw.Get(),s,text,float(full),w,layout,m,custom))return false;
    if(s.fit==2 && h>0 && m.height>h && full>6){
        int l=6,r=full-1;
        while(l<r){
            const int mid=(l+r+1)/2;
            if(!makeLayout(dw.Get(),s,text,float(mid),w,layout,m,custom))return false;
            if(m.height>h)r=mid-1;else l=mid;
        }
        if(!makeLayout(dw.Get(),s,text,float(l),w,layout,m,custom))return false;
    }
    if(measure){*measure={m.widthIncludingTrailingWhitespace,m.height};return true;}
    DWRITE_OVERHANG_METRICS overhang{};
    if(!(m.height>0&&m.width>0&&m.width<=4096.f)||FAILED(layout->GetOverhangMetrics(&overhang)))return false;
    const bool shadow=(s.shadowRgba&255)!=0;
    const bool stroke=(s.outlineRgba&255)!=0&&s.outline>0;
    const float outline=stroke?(std::min)(16.f,s.outline*screenH):0.f;
    const int blur=shadow?int(std::clamp(s.shadowBlur*screenH,0.f,32.f)+.5f):0;
    if(shadow && (std::abs(s.shadowX*screenH)>4096 || std::abs(s.shadowY*screenH)>4096))return false;
    const int sx=shadow?int(std::round(s.shadowX*screenH)):0;
    const int sy=shadow?int(std::round(s.shadowY*screenH)):0;
    const int pad=2+blur+int(std::ceil(outline));
    // Origin and box alignment are in layout coordinates. Reserve overhang
    // for italic/curved glyphs without allocating a full viewport billboard.
    const float clipH=h>0?(std::min)(h,m.height):m.height;
    if(clipH>4096 || !std::isfinite(m.widthIncludingTrailingWhitespace))return false;
    const float left=(std::min)(m.left,-overhang.left);
    const float right=(std::max)(m.left+m.width,m.layoutWidth+overhang.right);
    const float top=(std::min)(0.f,-overhang.top);
    const float bottom=h>0?clipH:(std::max)(m.height,m.layoutHeight+overhang.bottom);
    if(!(right>left && right-left<=4096 && bottom>top && bottom-top<=4096))return false;
    const float x=float(pad+(std::max)(0,-sx))-std::floor(left);
    const float y=float(pad+(std::max)(0,-sy))-std::floor(top);
    const int nx=int(std::ceil(right)+x)+pad+(std::max)(0,sx);
    const int ny=int(std::ceil(bottom)+y)+pad+(std::max)(0,sy);
    if(nx<=0||ny<=0||nx>4096||ny>4096||size_t(nx)*ny>maxArea)return false;
    std::vector<uint8_t> fill(size_t(nx)*ny);
    Writer writer;
    if(!writer.mask(dw.Get(),layout.Get(),nx,ny,x,y,fill))return false;
    if(h>0 && h<m.height){
        const int limit=std::clamp(int(std::ceil(y+h)),0,ny);
        std::fill(fill.begin()+size_t(limit)*nx,fill.end(),uint8_t{});
    }
    const auto first=std::find_if(fill.begin(),fill.end(),[](uint8_t c){return c!=0;});
    if(first==fill.end())return false;
    const int lo=int(first-fill.begin())/nx;
    const int hi=int(std::find_if(fill.rbegin(),fill.rend(),[](uint8_t c){return c!=0;}).base()-fill.begin()-1)/nx;
    std::vector<uint8_t> edge,shade;
    if(stroke){edge=fill;expand(edge,nx,ny,outline);}
    if(shadow){shade=stroke?edge:fill;if(blur)soften(shade,nx,ny,blur);}
    result.bgra.resize(fill.size());
    for(int i=0;i<ny;++i){
        const auto color=gradient(s.rgba,s.rgbaBottom,i-lo,hi-lo);
        for(int j=0;j<nx;++j){
            const int k=i*nx+j;
            auto& dst=result.bgra[k];
            if(shadow&&i>=sy&&i-sy<ny&&j>=sx&&j-sx<nx)
                over(dst,s.shadowRgba,shade[(i-sy)*nx+j-sx]);
            if(stroke)over(dst,s.outlineRgba,edge[k]);
            over(dst,color,fill[k]);
        }
    }
    const float anchor=s.align==1?.5f:s.align==2?1.f:0.f;
    result.dx=-x-(w>0?0:m.layoutWidth*anchor);result.dy=-y;
    result.w=nx;result.h=ny;
    return true;
}
struct Key {
    int style;
    uint32_t width,height;
    float w,h;
    std::string text;
    // >=0 styled text, -1 plain text, -2 reserved for the SDF renderer.
    int font{},pixels{},align{};
    bool operator==(const Key&) const=default;
};
struct Metric {void* owner;Key key;Extent extent;};
struct Lease {void* owner;Style value;};
struct Recording {
    uint64_t ticket{};
    std::weak_ptr<const vice_layers::Batch> published;
};
struct Picture {
    Key key;
    void* owner;
    uint32_t id{};
    size_t bytes{};
    float dx{},dy{},w{},h{};
    uint64_t last{};
    std::map<int,Recording> recordings;
};
static std::mutex mu;
static std::map<int,Lease> styles;
static std::vector<Picture> cache;
static std::vector<fonts::Slot> faces;
static std::vector<Metric> metrics;
static size_t replaceMetric{};
static int nextFace=fonts::first;
static unsigned loadingFonts{},measuring{};
static std::atomic<uint64_t> ownerEpoch{};
static int next{};
static size_t used{};
static uint64_t serial{};
static uint64_t resetEpoch{};
static unsigned misses{},inflight{};
static std::chrono::steady_clock::duration coldTime{};
static bool available(){
    return vice_layers::enabled();
}
static bool live(void* owner){
    return owner&&available()&&g->retiring.load()!=owner;
}
// Resolve from the export's actual caller every time. In particular, a
// worker must never inherit an earlier fiber's owner or a retired registration.
static void* directCaller(void* site){
    HMODULE m=site?ModuleOf(site):nullptr;
    return m&&KnownPlugin(m)?m:nullptr;
}
static fonts::Face resolve(void* owner,int& id){
    if(id>=fonts::first)for(const auto& entry:faces)
        if(entry.owner==owner && entry.id==id)return entry.face;
    if(id<0||id>5)id=0;
    return {};
}
static int makeFont(void* site,const char* source,int weight,bool italic){
    const auto generation=ownerEpoch.load();
    if(!available()||weight<0||weight>999||!fonts::supported())return -1;
    auto* owner=directCaller(site);
    char input[4097];
    const auto n=copyText(source,input);
    std::wstring name;
    fonts::Source src;
    if(!owner||!n||!decode({input,n},name)||!fonts::identify(std::move(name),g->pluginDir,src))return -1;
    std::shared_ptr<fonts::Family> family;
    std::unique_lock lock(mu);
    auto existing=[&](){
        for(const auto& entry:faces)if(entry.owner==owner && entry.src.file==src.file &&
                fonts::same(entry.src.name,src.name)){
            family=entry.face.family;
            if(entry.weight==weight && entry.italic==italic)return entry.id;
        }
        return -1;
    };
    auto freeBytes=[](){
        size_t total=0;
        for(auto i=faces.begin();i!=faces.end();++i)
            if(std::none_of(faces.begin(),i,[&](const auto& entry){return entry.face.family==i->face.family;}))
                total+=i->face.family->size;
        return fonts::totalLimit-total;
    };
    if(generation!=ownerEpoch.load()||!live(owner))return -1;
    if(const int id=existing();id>=0)return id;
    if(loadingFonts>=2||faces.size()>=64||nextFace==INT_MAX)return -1;
    const auto allowance=freeBytes();
    const bool fresh=!family;
    if(fresh)family=std::make_shared<fonts::Family>();
    ++loadingFonts;
    lock.unlock();
    bool ok=false;
    fonts::Face face{};
    try{
        if(!fresh || family->load(src,allowance)){
            face={family,DWRITE_FONT_WEIGHT(weight?weight:family->weight),
                  italic?DWRITE_FONT_STYLE_ITALIC:DWRITE_FONT_STYLE_NORMAL};
            ok=face.check();
        }
    }catch(...){}
    lock.lock();--loadingFonts;
    if(!ok||generation!=ownerEpoch.load()||!live(owner))return -1;
    if(const int id=existing();id>=0)return id;
    // A parallel first registration may have won. Do not publish a face
    // verified against a different file snapshot.
    if(family!=face.family||faces.size()>=64||nextFace==INT_MAX||(fresh&&family->size>freeBytes()))return -1;
    faces.push_back({owner,nextFace,std::move(src),weight,italic,std::move(face)});
    return nextFace++;
}
static int create(void* site,const Style* src){
    const auto generation=ownerEpoch.load();
    Style s{};
    if(!available()||!readStyle(src,s))return -1;
    for(float f:{s.textSize,s.outline,s.shadowX,s.shadowY,s.shadowBlur,s.tracking,s.lineSpacing})
        if(!std::isfinite(f))return -1;
    auto* owner=directCaller(site);
    std::lock_guard lock(mu);
    if(!live(owner)||generation!=ownerEpoch.load())return -1;
    for(const auto& [id,entry]:styles)if(entry.owner==owner && entry.value==s)return id;
    if(styles.size()>=256 || next==INT_MAX)return -1;
    styles.emplace(next,Lease{owner,s});
    return next++;
}
static void retire(const Picture& p) noexcept {
    used-=p.bytes;
    try{overlay::FreeImage(p.owner,p.id);}catch(...){/* final owner cleanup retries */}
}
static void removeOwner(void* owner) noexcept {
    std::array<std::shared_ptr<fonts::Family>,64> release;
    size_t count{};
    std::lock_guard lock(mu);
    ++ownerEpoch;
    std::erase_if(faces,[&](auto& entry){
        if(entry.owner!=owner)return false;
        release[count++]=std::move(entry.face.family);return true;
    });
    std::erase_if(metrics,[=](const auto& m){return m.owner==owner;});
    std::erase_if(styles,[=](const auto& entry){return entry.second.owner==owner;});
    std::erase_if(cache,[=](const auto& p){
        if(p.owner!=owner)return false;
        retire(p);return true;
    });
}
static void reset(bool latch) noexcept {
    std::vector<fonts::Slot> release;
    std::lock_guard lock(mu);
    ++resetEpoch;misses=0;coldTime={};
    if(latch){
        ++ownerEpoch;metrics.clear();faces.swap(release);
        for(auto& p:cache)retire(p);
        styles.clear();cache.clear();
    }
}
// Only inspect recordings when the cache has to shed a cold image. A panel
// can outlive the last direct call, including during re-recording.
static bool pinned(Picture& p){
    if(p.recordings.empty())return false;
    std::lock_guard guard(vice_layers::mu);
    for(auto it=p.recordings.begin();it!=p.recordings.end();){
        auto& mark=it->second;
        if(!mark.published.expired()||vice_layers::drafts.contains(mark.ticket))return true;
        const auto layer=vice_layers::layers.find(it->first);
        if(mark.ticket && layer!=vice_layers::layers.end()&&layer->second.owner==p.owner){
            const auto& batch=layer->second.committed;
            if(batch && std::any_of(batch->items.begin(),batch->items.end(),[&](const auto& i){
                return i.kind==draw::Item::Kind::Image&&i.texture==p.id;
            })){
                mark.ticket=0;mark.published=batch;
                return true;
            }
        }
        it=p.recordings.erase(it);
    }
    return false;
}
static bool room(size_t bytes){
    while(used+bytes>maxCache || cache.size()>=maxPictures){
        auto old=cache.end();
        for(auto it=cache.begin();it!=cache.end();++it){
            if(serial-it->last<=2 || (old!=cache.end()&&old->last<=it->last) || pinned(*it))continue;
            old=it;
        }
        if(old==cache.end())return false;
        retire(*old);cache.erase(old);
    }
    return true;
}
static void flush() noexcept {
    std::lock_guard lock(mu);
    ++serial;misses=0;coldTime={};
    // Amortize background reclamation. Leave the front and staging ticks
    // intact and never scan unrelated layer commands just to age a label.
    for(auto it=cache.begin();it!=cache.end();++it)if(serial-it->last>120 && !pinned(*it)){
        retire(*it);cache.erase(it);break;
    }
}
static void submit(Picture& p,float x,float y,uint32_t tint,overlay::DrawSize screen){
    if(!screen.width||!screen.height||screen!=overlay::GetDrawSize())return;
    draw::Item item;
    item.kind=draw::Item::Kind::Image;
    item.texture=p.id;item.rgba=tint;
    item.x=x+p.dx;item.y=y+p.dy;item.w=p.w;item.h=p.h;
    p.last=serial;
    if(vice_layers::local.ticket){
        if(vice_layers::local.owner!=p.owner)return;
        {
            std::lock_guard guard(vice_layers::mu);
            const auto draft=vice_layers::drafts.find(vice_layers::local.ticket);
            if(draft==vice_layers::drafts.end())return;
            const int id=draft->second.id;
            if(p.recordings.size()>=vice_layers::maxLayers&&!p.recordings.contains(id)){
                std::erase_if(p.recordings,[](const auto& q){return !vice_layers::layers.contains(q.first);});
                if(p.recordings.size()>=vice_layers::maxLayers)return;
            }
            p.recordings[id]=Recording{draft->first,{}};
        }
        draw::List().AddShape(std::move(item));
    }else if(CanDispatch())draw::List().AddShape(std::move(item));
    else vice_layers::post(p.owner,std::move(item),vice_layers::viewKey(screen));
}
static int pixels(float size,float viewport) noexcept {
    if(!(size>0.f) || !std::isfinite(size) || size*viewport>2048.f)return 0;
    return (std::max)(6,int(size*viewport+.5f));
}
static float measure(void* site,const char* utf8,float size,int font,bool height){
    const auto generation=ownerEpoch.load();
    if(!available())return 0;
    auto* owner=directCaller(site);
    if(!owner)return 0;
    char copy[4097];
    const auto len=copyText(utf8,copy);
    if(!len)return 0;
    const auto screen=overlay::GetDrawSize();
    if(!screen.width||!screen.height)return 0;
    const float sw=float(screen.width),sh=float(screen.height);
    const int px=pixels(size,sh);
    if(!px)return 0;
    std::unique_lock lock(mu);
    if(generation!=ownerEpoch.load()||!live(owner)||screen!=overlay::GetDrawSize())return 0;
    const auto face=resolve(owner,font);
    Key key{-1,screen.width,screen.height,0,0,std::string(copy,len),font,px};
    auto value=[&](const Extent& e){return height?e.height/sh:e.width/sw;};
    for(const auto& m:metrics)if(m.owner==owner && m.key==key)return value(m.extent);
    if(measuring>=4)return 0;
    const auto epoch=resetEpoch;
    ++measuring;
    lock.unlock();
    Style spec{};
    spec.font=font;spec.textSize=float(px)/sh;
    Sprite unused;
    Extent e;
    bool ok=false;
    try{ok=raster(spec,key.text,0,0,sh,unused,face,&e);}catch(...){}
    lock.lock();--measuring;
    if(!ok || generation!=ownerEpoch.load()||epoch!=resetEpoch||!live(owner) ||
       screen!=overlay::GetDrawSize())return 0;
    Metric m{owner,std::move(key),e};
    if(metrics.size()<256)metrics.push_back(std::move(m));
    else metrics[(replaceMetric++)%metrics.size()]=std::move(m);
    return value(e);
}
static void drawStyled(void* site,const char* utf8,float x,float y,float w,float h,int style,
                       float size=0,int font=0,int align=0,uint32_t tint=UINT32_MAX){
    const auto generation=ownerEpoch.load();
    if(style< -1 || !available()||!g_pluginsRun.load()||!(tint&255) ||
       !(std::abs(x)<=1e6f&&std::abs(y)<=1e6f&&std::isfinite(w)&&std::isfinite(h)))return;
    void* owner=directCaller(site);
    if(!owner)return;
    char copy[4097];
    const size_t len=copyText(utf8,copy);
    if(!len)return;
    const auto screen=overlay::GetDrawSize();
    if(!screen.width||!screen.height)return;
    const float sw=float(screen.width),sh=float(screen.height);
    Key key{style,screen.width,screen.height,(std::max)(0.f,w)*sw,(std::max)(0.f,h)*sh,std::string(copy,len)};
    if(!(key.w<=65536 && key.h<=65536))return;
    std::unique_lock lock(mu);
    if(!live(owner)||generation!=ownerEpoch.load()||screen!=overlay::GetDrawSize())return;
    Style spec{};
    if(style<0){
        key.pixels=pixels(size,sh);
        if(!key.pixels)return;
        spec.textSize=float(key.pixels)/sh;
        spec.font=font;
        spec.align=key.align=align==1||align==2?align:0;
        spec.rgba=UINT32_MAX; // per-draw tint does not need another glyph upload
    }else{
        const auto it=styles.find(style);
        if(it==styles.end()||it->second.owner!=owner)return;
        spec=it->second.value;
    }
    const auto face=resolve(owner,spec.font);
    key.font=spec.font;
    auto hit=[&](){
        for(auto& p:cache)if(p.owner==owner&&p.key==key){submit(p,x,y,tint,screen);return true;}
        return false;
    };
    // The SDK requests synchronous rasterization on the caller's thread.
    // Limit further cold work after a slow call. Cached labels still draw;
    // there is no sleep, worker wait, or retry loop on the game thread.
    if(hit() || misses>=16 || inflight>=3 || coldTime>=std::chrono::milliseconds(4))return;
    if(!(spec.textSize>0) || !((spec.rgba|spec.rgbaBottom|spec.outlineRgba|spec.shadowRgba)&255))return;
    const auto epoch=resetEpoch, tick=serial;
    ++inflight;++misses;
    lock.unlock();
    const auto start=std::chrono::steady_clock::now();
    Sprite sprite;
    bool ok=false;
    try{ok=raster(spec,key.text,key.w,key.h,sh,sprite,face);}catch(...){}
    lock.lock();--inflight;
    if(epoch!=resetEpoch||generation!=ownerEpoch.load()||screen!=overlay::GetDrawSize())return;
    if(tick==serial)coldTime+=std::chrono::steady_clock::now()-start;
    if(!ok||!live(owner)||!g_pluginsRun.load()||(style>=0&&!styles.contains(style))||hit())return;
    const auto bytes=sprite.bgra.size()*4;
    if(!room(bytes))return;
    cache.reserve(maxPictures);
    Picture p{std::move(key),owner,0,bytes,sprite.dx/sw,sprite.dy/sh,sprite.w/sw,sprite.h/sh,serial,{}};
    cache.push_back(std::move(p));
    try{cache.back().id=overlay::Pixels(owner,0,sprite.bgra.data(),sprite.w,sprite.h);}
    catch(...){cache.pop_back();throw;}
    if(!cache.back().id){cache.pop_back();return;}
    used+=bytes;
    submit(cache.back(),x,y,tint,screen);
}
}
static int ViceStylesFeature(std::string_view key){
    if(key=="createFont")return vice_styles::available()&&vice_styles::fonts::supported()?1:0;
    if(key!="textStyleCreate" && key!="drawTextStyled" && key!="drawText" &&
       key!="drawTextFont" && key!="getTextHeight" && key!="getTextWidth" &&
       key!="getTextWidthFont")return -1;
    return vice_styles::available()?1:0;
}
SHVIX int textStyleCreate(const vice_styles::Style* style) try {
    return vice_styles::create(_ReturnAddress(),style);
}catch(...){return -1;}
SHVIX void drawTextStyled(const char* utf8,float x,float y,float w,float h,int style) try {
    if(style>=0)vice_styles::drawStyled(_ReturnAddress(),utf8,x,y,w,h,style);
}catch(...){}
// Routed only by the private ViceHook forwarder. The SHVI canvas keeps its
// original font numbers, measurements and script dispatch contract.
SHVIX int shviViceCreateFont(const char* source,int weight,BOOL italic) try {
    return vice_styles::makeFont(_ReturnAddress(),source,weight,italic!=FALSE);
}catch(...){return -1;}
SHVIX void shviViceDrawText(const char* text,float x,float y,float size,uint32_t rgba,int align) try {
    vice_styles::drawStyled(_ReturnAddress(),text,x,y,0,0,-1,size,0,align,rgba);
}catch(...){}
SHVIX void shviViceDrawTextFont(const char* text,float x,float y,float size,uint32_t rgba,int align,int font) try {
    vice_styles::drawStyled(_ReturnAddress(),text,x,y,0,0,-1,size,font,align,rgba);
}catch(...){}
SHVIX float shviViceGetTextWidth(const char* text,float size) try {
    return vice_styles::measure(_ReturnAddress(),text,size,0,false);
}catch(...){return 0;}
SHVIX float shviViceGetTextWidthFont(const char* text,float size,int font) try {
    return vice_styles::measure(_ReturnAddress(),text,size,font,false);
}catch(...){return 0;}
SHVIX float shviViceGetTextHeight(const char* text,float size,int font) try {
    return vice_styles::measure(_ReturnAddress(),text,size,font,true);
}catch(...){return 0;}
