// SPDX-License-Identifier: GPL-3.0-or-later
// Production producer/worker queue and mixed text/sprite/layer publication.
#define main other_style_cases
#include "styles_test.cpp"
#undef main
#include "../../src/core/canvas_polygon.h"
namespace shvi {
namespace image_route { static bool TextureExists(uint32_t n){return n==94;} }
#define SHVIX
#include "../../src/core/vice_shapes.inc"
#undef SHVIX
#define API(name,exported) static_assert(std::is_same_v<decltype(&name),decltype(&::exported)>)
API(shviViceDrawImage,drawImage);API(shviViceDrawImageAdd,drawImageAdd);
API(shviViceDrawImageFrame,drawImageFrame);API(shviViceDrawGradient,drawGradient);
API(shviViceDrawRect,drawRect);API(shviViceDrawLine,drawLine);API(shviViceDrawPoly,drawPoly);
API(shviViceClipEnd,clipEnd);API(shviViceClipBegin,clipBegin);
#undef API
using Shape=draw::Item::Kind;
static void mixed(){
    dispatch=true;
    const int layer=shvi::layerBegin(0);
    CHECK(layer>0);
    shviViceDrawLine(0,0,1,1,0,0x55ff88ff);
    shvi::layerEnd();
    shviViceDrawRect(0,0,1,1,1);
    std::thread part([&]{
        shviViceClipEnd();
        shviViceClipBegin(.1f,.2f,.3f,.4f);
        shviViceDrawRect(.1f,.2f,.6f,.4f,2);
        shviViceClipBegin(NAN,0,1,1);
        shviViceDrawImage(94,0,0,1,-1,.5f);
        shviViceClipEnd();
        shviViceDrawImageAdd(94,0,0,1,1,UINT32_MAX);
        shviViceDrawText("edge",.4f,.5f,.05f,UINT32_MAX,1);
        shvi::layerDraw(layer,.1f,.2f);
        // No final clipEnd. Publication closes just this worker's scope.
    });part.join();
    CHECK(draw::List().Pending()==1);
    std::thread twoShapes([&]{
        ownerToken=&two;
        shviViceDrawImageFrame(94,3,0,0,1,1,1);
        shviViceDrawImageFrame(94,-1,0,0,1,1,1);
        shviViceDrawImage(222,0,0,1,1,1);
        shviViceDrawGradient(.1f,.5f,.3f,.1f,1,22,1,0,0);
        float v[]{-77,0,1,0,.1f,.5f};
        shviViceDrawPoly(v,3,7);
        v[0]=INFINITY;shviViceDrawPoly(v,3,8);
        shviViceDrawPoly(nullptr,4,9);shviViceDrawLine(0,0,0,NAN,0,11);
        shviViceDrawRect(0,0,1,1,0);shviViceDrawRect(0,0,1,INFINITY,1);
    });twoShapes.join();
    shviViceDrawRect(.1f,.2f,.5f,.5f,3);
    auto frame=tick();
    const auto& a=*frame;
    CHECK(a.size()==13);
    CHECK(a[0].rgba==1&&a[1].kind==Shape::ClipPush&&a[2].rgba==2);
    CHECK(a[3].kind==Shape::ClipPush&&a[3].w==1.f&&a[3].scale<0);
    CHECK(a[4].kind==Shape::Image&&a[4].texture==94&&a[4].rgba==0xffffff80);
    CHECK(a[5].kind==Shape::ClipPop&&a[6].kind==Shape::Image&&a[6].texture!=94);
    CHECK(a[7].kind==Shape::Line&&a[7].x==.1f&&a[7].h==1.2f);
    CHECK(a[8].kind==Shape::ClipPop&&a[9].imageFrame==3);
    CHECK(a[10].kind==Shape::Gradient&&a[10].tr==22&&a[10].bl==1);
    CHECK(a[11].kind==Shape::Polygon&&a[11].points[0]==-77&&a[12].rgba==3);
    CHECK(tick()->empty());
    std::thread stale([]{shviViceDrawRect(0,0,1,1,2);});stale.join();
    std::thread keep([]{ownerToken=&two;shviViceDrawRect(0,0,1,1,3);});keep.join();
    vice_layers::removeOwner(&one);vice_styles::removeOwner(&one);
    frame=tick();CHECK(frame->size()==1&&frame->front().rgba==3);
    std::thread swap([]{
        shviViceDrawRect(0,0,1,1,1);
        shviViceDrawText("resize",0,0,.02f,UINT32_MAX,1);
    });swap.join();
    ++overlay::screen.generation;CHECK(tick()->empty());
    g->retiring.store(&one);
    std::thread denied([]{shviViceDrawRect(0,0,1,1,1);});denied.join();
    g->retiring.store(nullptr);CHECK(tick()->empty());
    std::thread full([]{
        shviViceClipBegin(0,0,1,1);
        for(int i=0;i<10000;++i)shviViceDrawRect(0,0,1,1,1);
    });full.join();
    frame=tick();
    CHECK(frame->size()==8192&&frame->front().kind==Shape::ClipPush&&frame->back().kind==Shape::ClipPop);
    std::thread next([]{shviViceDrawRect(0,0,1,1,1);});next.join();
    CHECK(tick()->size()==1);
    vice_layers::reset(true);vice_styles::reset(true);
    CHECK(overlay::live.empty());
}
}
int main(){shvi::mixed();std::puts("PASS isolated draw workers, nested clips, mixed layer/text, retirement, resize and saturation");return 0;}
