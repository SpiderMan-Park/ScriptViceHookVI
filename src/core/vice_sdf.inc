// SPDX-License-Identifier: GPL-3.0-or-later
// Distance-field sprites share the canvas' bounded image pool. The sampled
// alpha is independent of tint, and a changed source always receives a new key.
namespace vice_sdf {
struct Region {float x,y,w,h,spread;};
static bool valid(const overlay::PixelSource& src,Region r){
    if(!src.rgba||!src.revision||src.w<1||src.h<1||src.w>4096||src.h>4096||
       src.rgba->size()!=4u*size_t(src.w)*src.h)return false;
    return r.x>=0&&r.y>=0&&r.w>0&&r.h>0&&r.spread>0&&std::isfinite(r.spread)&&
           r.x<src.w&&r.y<src.h&&r.x+r.w<=float(src.w)&&r.y+r.h<=float(src.h);
}
// Convert a single texel-centred axis to clamped bilinear weights. Crop at
// the ink box, not at the whole atlas, to avoid colour from nearby glyphs.
struct Axis {int a,b;float weight;};
static Axis locate(float first,float span,int limit,int sample,int count){
    const float high=(std::min)(float(limit-1),(std::max)(first,first+span-1));
    const float v=std::clamp(first+(float(sample)+.5f)*(span/float(count))-.5f,
                             (std::min)(first,high),high);
    const int low=int(v);
    return {low,(std::min)(low+1,limit-1),v-float(low)};
}
static std::vector<uint32_t> raster(const overlay::PixelSource& src,Region r,int w,int h){
    if(!valid(src,r)||w<1||h<1||w>2048||h>2048)return {};
    const double edge=(2.*double(r.spread))/(std::max)(double(r.w)/w,double(r.h)/h);
    if(!std::isfinite(edge))return {};
    const float inv=float((std::min)(edge,1.e12));
    std::vector<Axis> xs;
    xs.reserve(w);
    for(int x=0;x<w;++x)xs.push_back(locate(r.x,r.w,src.w,x,w));
    std::vector<uint32_t> pixels(size_t(w)*h);
    const auto* alpha=src.rgba->data()+3;
    for(int row=0;row<h;++row){
        const auto y=locate(r.y,r.h,src.h,row,h);
        auto* result=pixels.data()+size_t(row)*w;
        const auto* top=alpha+size_t(y.a)*src.w*4;
        const auto* bottom=alpha+size_t(y.b)*src.w*4;
        for(const auto x:xs){
            const int a=x.a*4,b=x.b*4;
            const float t=float(top[a])+x.weight*float(int(top[b])-int(top[a]));
            const float u=float(bottom[a])+x.weight*float(int(bottom[b])-int(bottom[a]));
            const float d=(t+y.weight*(u-t)-127.5f)*(1.f/255.f);
            const float z=std::clamp(.5f+d*inv,0.f,1.f);
            // The renderer expects straight alpha. Multiplying colour on the
            // CPU as well as in the ImGui blend darkens the edge twice.
            *result++=(uint32_t(255.f*z*z*(3.f-2.f*z)+.5f)<<24)|0xffffffu;
        }
    }
    return pixels;
}
static void draw(void* caller,int tex,Region source,float x,float y,float w,float h,uint32_t tint){
    namespace s=vice_styles;
    if(tex<=0||!(tint&255u)||!s::available()||!g_pluginsRun.load()||
       !(w>0&&h>0&&w<=1e6f&&h<=1e6f&&std::abs(x)<=1e6f&&std::abs(y)<=1e6f))return;
    const auto lifetime=s::ownerEpoch.load();
    auto* owner=canvasOwner(caller);
    if(!owner)return;
    const auto screen=overlay::GetDrawSize();
    if(!screen.width||!screen.height)return;
    auto measure=[](float fraction,uint32_t extent){
        return std::clamp(int((std::min)(fraction*float(extent)+.5f,2048.f)),1,2048);
    };
    const int n=measure(w,screen.width),m=measure(h,screen.height);
    const auto image=overlay::PixelSnapshot(owner,uint32_t(tex));
    if(!valid(image,source))return;
    const uint32_t params[]{uint32_t(tex),uint32_t(image.revision),uint32_t(image.revision>>32),
        std::bit_cast<uint32_t>(source.x),std::bit_cast<uint32_t>(source.y),
        std::bit_cast<uint32_t>(source.w),std::bit_cast<uint32_t>(source.h),
        std::bit_cast<uint32_t>(source.spread)};
    s::Key key{-2,uint32_t(n),uint32_t(m),w,h,
               std::string(reinterpret_cast<const char*>(params),sizeof params)};
    std::unique_lock lock(s::mu);
    auto reused=[&](){
        for(auto& item:s::cache)if(item.owner==owner&&item.key==key){
            s::submit(item,x,y,tint,screen);return true;
        }
        return false;
    };
    if(lifetime!=s::ownerEpoch.load()||screen!=overlay::GetDrawSize()||!s::live(owner)||reused()||s::misses>=16||s::inflight>=3||
       s::coldTime>=std::chrono::milliseconds(4))return;
    const auto epoch=s::resetEpoch,frame=s::serial;
    ++s::misses;++s::inflight;
    lock.unlock();
    const auto start=std::chrono::steady_clock::now();
    std::vector<uint32_t> bitmap;
    try{bitmap=raster(image,source,n,m);}catch(...){}
    lock.lock();--s::inflight;
    if(epoch!=s::resetEpoch||lifetime!=s::ownerEpoch.load())return;
    if(frame==s::serial)s::coldTime+=std::chrono::steady_clock::now()-start;
    if(bitmap.empty()||!g_pluginsRun.load()||!s::live(owner)||screen!=overlay::GetDrawSize()||
       overlay::PixelSnapshot(owner,uint32_t(tex)).rgba!=image.rgba||reused())return;
    const auto bytes=bitmap.size()*sizeof(uint32_t);
    if(!s::room(bytes))return;
    s::cache.reserve(s::maxPictures);
    s::cache.push_back({std::move(key),owner,0,bytes,0,0,w,h,s::serial,{}});
    auto& picture=s::cache.back();
    try{picture.id=overlay::Pixels(owner,0,bitmap.data(),n,m);}catch(...){s::cache.pop_back();throw;}
    if(!picture.id){s::cache.pop_back();return;}
    s::used+=bytes;
    s::submit(picture,x,y,tint,screen);
}
}
SHVIX void drawImagePartSdf(int texture,float sx,float sy,float sw,float sh,
                           float x,float y,float w,float h,uint32_t rgba,float spread)try{
    vice_sdf::draw(_ReturnAddress(),texture,{sx,sy,sw,sh,spread},x,y,w,h,rgba);
}catch(...){}
