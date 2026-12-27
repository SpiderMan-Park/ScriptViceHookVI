// SPDX-License-Identifier: GPL-3.0-or-later
// Use exactly the actual style pool, layer recorder, pixel store fixture and
// owner checks used in the text renderer. No graphics driver is required.
#include <bit>
#define main other_style_cases
#include "styles_test.cpp"
#undef main
namespace shvi {
namespace overlay {
struct PixelSource {
    std::shared_ptr<const std::vector<uint8_t>> rgba;
    uint64_t revision;
    int w,h;
};
static PixelSource src;
static PixelSource PixelSnapshot(void* owner,uint32_t id) {
    return owner==&one&&id==9000u?src:PixelSource{};
}
static void set(std::initializer_list<int> mask,int w,int h) {
    auto bytes=std::make_shared<std::vector<uint8_t>>();
    for(auto a:mask)bytes->insert(bytes->end(),{0,0,0,uint8_t(a)});
    src={bytes,src.revision+1,w,h};
}
}
#define SHVIX
#include "../../src/core/vice_sdf.inc"
#undef SHVIX
static_assert(std::is_same_v<decltype(&drawImagePartSdf),decltype(&::drawImagePartSdf)>);
static void verifyField(){
    using namespace overlay;
    set({0,255,0,255},2,2);
    using vice_sdf::raster;
    const auto white=0xffffffffu;
    const auto result=raster(src,{0,0,2,2,1},3,2);
    CHECK(result.size()==6 && result[0]>>24==0 && result[2]==white && result[3]>>24==0);
    CHECK((result[1]>>24)==128 && result[1]==result[4]);
    auto tiny=raster(src,{0,0,1,2,1},64,1);
    CHECK(tiny.size()==64 && std::all_of(tiny.begin(),tiny.end(),[](auto c){return (c>>24)==0;}));
    CHECK(raster(src,{.5f,0,2,2,1},1,1).empty());
    CHECK(raster(src,{0,0,2,2,-1},1,1).empty());
    CHECK(raster(src,{0,0,2,2,NAN},1,1).empty());
    CHECK(raster(src,{0,0,2,2,1},2049,1).empty());
    auto broken=src;broken.w++;
    CHECK(raster(broken,{0,0,2,2,1},3,2).empty());
    // Middle row interpolation, edge saturation and one-pixel output.
    set({0,0,255,255},2,2);
    CHECK((raster(src,{0,0,2,2,1},1,1)[0]>>24)==128);
    CHECK(raster(src,{0,1,2,1,1},1,1)[0]==white);
    auto draw=[](float x=.1f,uint32_t color=0xfedcba80u){
        shvi::drawImagePartSdf(9000,0,0,2,2,x,.2f,.25f,.2f,color,2);
    };
    dispatch=true;
    ownerToken=&two;draw();ownerToken=&one;draw(.1f,0u);
    screen.attached=false;draw();screen.attached=true;
    draw(NAN);g_pluginsRun=false;draw();g_pluginsRun=true;
    CHECK(!uploads);
    draw();draw(.4f,0x123456ffu);
    auto list=tick();
    CHECK(list&&list->size()==2&&uploads==1);
    CHECK(list->front().texture==list->back().texture && list->front().rgba==0xfedcba80u);
    CHECK(list->back().x==.4f && list->back().rgba==0x123456ffu);
    auto id=list->front().texture;
    CHECK(live.at(id).w==320&&live.at(id).h==144);
    CHECK((live.at(id).pixels.front()>>24)==0&&live.at(id).pixels.back()==white);
    std::thread off([&]{draw();});off.join();
    CHECK(tick()->at(0).texture==id && uploads==1);
    set({255,255,0,0},2,2);
    draw();list=tick();
    CHECK(list->size()==1&&list->at(0).texture!=id&&uploads==2);
    CHECK(live.at(list->at(0).texture).pixels.front()==white);
    screen.width=1024;draw();list=tick();
    CHECK(uploads==3 && live.at(list->at(0).texture).w==256);
    int layer=shvi::layerBegin(0);CHECK(layer>0);
    draw();shvi::layerEnd();shvi::layerDraw(layer,.2f,0);
    list=tick();
    CHECK(list->size()==1&&std::abs(list->at(0).x-.3f)<1e-5f);
    shvi::layerFree(layer);vice_layers::removeOwner(&one);
    vice_styles::removeOwner(&one);
    CHECK(live.empty()&&frees==uploads&&!vice_styles::used);
}
}
int main(){shvi::verifyField();std::puts("PASS signed-distance coverage, atlas crop, tint, revision and ownership");return 0;}
