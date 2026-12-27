// Standalone C++20 regression for the ordinary producer and its layer split.
#include "../../src/engine/draw.cpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(expr) do{if(!(expr)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expr);std::exit(1);}}while(0)
using namespace shvi::draw;
using K=Item::Kind;
static void shape(K k){
    Item i;i.kind=k;List().AddShape(std::move(i));
}
static void fill(int n){while(n-->0)shape(K::Line);}
static void text(const char* s){List().AddText(s,0,0,.3f,255,0);}
static int recorded{};
static void capture(Item&&){++recorded;}
static void verify(){
    List().Publish();
    auto frame=List().Front();
    int depth=0,visible=0;
    for(const auto& it:*frame){
        if(it.kind==K::ClipPush)++depth;
        if(it.kind==K::ClipPop)CHECK(--depth>=0);
        if(it.kind==K::Text && it.text=="HUD"){CHECK(depth==0);++visible;}
        if(it.kind==K::Text && it.text=="parent")CHECK(depth==1);
        if(it.kind==K::Text && it.text=="blocked")CHECK(false);
    }
    CHECK(!depth&&visible==1);
}
int main(){
    fill(8191);shape(K::ClipPush);shape(K::ClipPop);text("HUD");verify();
    fill(8190);shape(K::ClipPush);fill(4);shape(K::ClipPop);
    CHECK(List().Pending()==8192);text("HUD");verify();
    fill(8188);shape(K::ClipPush);shape(K::ClipPush);fill(5);
    shape(K::ClipPop);shape(K::ClipPop);CHECK(List().Pending()==8192);text("HUD");verify();
    fill(8190);shape(K::ClipPush);shape(K::ClipPush);text("blocked");
    shape(K::ClipPop);text("parent");shape(K::ClipPop);text("HUD");verify();
    fill(8192);shape(K::ClipPush);shape(K::ClipPush);text("blocked");
    List().RecordTo(capture);shape(K::ClipPush);text("layer");shape(K::ClipPop);
    List().RecordTo(nullptr);CHECK(recorded==3);
    shape(K::ClipPop);text("blocked");shape(K::ClipPop);text("HUD");verify();
    fill(8191);shape(K::ClipPush);List().Clear();text("HUD");verify();
    fill(8191);shape(K::ClipPush);List().PublishShared(std::make_shared<const Frame>());
    text("HUD");verify();
    shape(K::ClipPop);text("HUD");verify();
    fill(8192);fill(128);CHECK(List().Pending()==8192);text("HUD");verify();
    std::puts("PASS clip boundaries, nested refusal, text, recording, clear and publish");
}
