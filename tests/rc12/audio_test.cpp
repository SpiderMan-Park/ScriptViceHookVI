// SPDX-License-Identifier: GPL-3.0-or-later
// CPU-only checks by default. Pass a plugin directory and a PCM16 WAV
// relative to it to exercise real XAudio2 voices at zero volume, offline.
#include "../../src/core/plugin_sound.h"
#include <cstdio>
#include <limits>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#pragma comment(lib, "xaudio2.lib")

using Audio=shvi::PluginSound;
using Point=Audio::Point;
static_assert(sizeof(Point)==16&&offsetof(Point,z)==8);
static_assert(offsetof(shvi_sound_v1,preload)==72);
static_assert(offsetof(shvi_sound_v1,play_at)==80&&sizeof(shvi_sound_v1)==104);
#define CHECK(expr) do {if(!(expr)){std::fprintf(stderr,"audio check failed at %d: %s\n",__LINE__,#expr);return 1;}}while(false)

int wmain(int argc,wchar_t** argv){
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const Point eye{1,2,3,123},bad{nan,2,3,0};
    Audio::Source local{{},0,.85f},world{eye,10.f,.8f};
    CHECK(!local.spatial()&&!local.move(eye)&&local.heard(nullptr)==.85f);
    CHECK(world.spatial()&&world.heard(nullptr)==0&&world.heard(&eye)==.8f);
    CHECK(world.move({4,6,3,0})&&std::abs(world.heard(&eye)-.4f)<.00001f);
    CHECK(!world.move(bad)&&world.heard(&bad)==0&&std::abs(world.heard(&eye)-.4f)<.00001f);
    CHECK(world.move({1,2,13,0})&&world.heard(&eye)==0);
    CHECK(world.move({1,2,-8,0})&&world.heard(&eye)==0);
    CHECK(world.move({1,2,1,0})&&std::abs(world.heard(&eye)-.64f)<.00001f);
    CHECK(Audio::volume(nan)==0&&Audio::volume(3.f)==1&&Audio::volume(-1.f)==0);

    Audio mixer;
    int a=0,b=0;
    CHECK(!mixer.NeedsTick()&&!mixer.NeedsListener());
    CHECK(mixer.Access(&a,14,2)==0&&mixer.Access(&a,14,2,0,nullptr,nullptr,true)==-1);
    CHECK(!mixer.Play(&a,{},L"bogus.wav",.5f,false,nullptr,&eye,0.f,7,true));
    char err[5]={'x','x','x','x','x'};
    const int len=Audio::Error(err,sizeof err);
    CHECK(len>4&&err[4]==0&&len==Audio::Error(nullptr,0));
    bool independent=false;
    std::thread other([&]{
        independent=Audio::Error(nullptr,0)==0;
        Audio::Fail("worker");
        independent=independent&&Audio::Error(nullptr,0)==6;
    });
    other.join();
    CHECK(independent&&len==Audio::Error(nullptr,0));
    CHECK(!mixer.Play(&a,{},L"bogus.wav",.5f,false,nullptr,&bad,20.f,7,true));
    CHECK(!mixer.Play(&a,{},L"bogus.wav",.5f,false,nullptr,&eye,nan,7,true));
    CHECK(!mixer.Play(&a,{},L"bogus.wav",nan,false));
    CHECK(!mixer.Play(&a,{},L"https://invalid.local/a.wav",.2f,false,nullptr,&eye,1,7,true));
    mixer.StopAll();
    if(argc>=3){
        const auto root=std::filesystem::path(argv[1]);
        const auto file=argv[2];
        CHECK(mixer.Preload(&a,root,file)&&mixer.Preload(&a,root,file));
        bool hit=false;
        const int worldId=mixer.Play(&a,root,file,0,true,&hit,&eye,5,9,true);
        if(!worldId){char reason[240]{};Audio::Error(reason,sizeof reason);std::fprintf(stderr,"XAudio2 check: %s\n",reason);}
        CHECK(worldId>0&&hit&&mixer.NeedsTick()&&mixer.NeedsListener());
        CHECK(Audio::Error(nullptr,0)==0);
        CHECK(!mixer.Access(&b,worldId,0));
        CHECK(mixer.Access(&a,worldId,5,0,nullptr,nullptr,true,&eye));
        mixer.Update(9,&eye);
        float level=1;
        CHECK(mixer.Access(&a,worldId,6,0,nullptr,&level,true)&&level==0.f);
        CHECK(mixer.Access(&a,worldId,1,nan,nullptr,nullptr,true));
        CHECK(!mixer.Access(&a,worldId,1,nan));
        const int localId=mixer.Play(&a,root,file,0,true,&hit,nullptr,0,9);
        CHECK(localId>worldId&&hit&&!mixer.Access(&a,localId,5,0,nullptr,nullptr,true,&eye));
        mixer.Update(10,&eye); // crossed a focus loss between callbacks
        CHECK(!mixer.NeedsTick()&&mixer.Access(&a,worldId,2,0,nullptr,nullptr,true)==-1);
        const int repeat=mixer.Play(&a,root,file,0,true,&hit,nullptr,0,10);
        CHECK(repeat>localId&&hit);
        int queued=mixer.Play(&b,root,file,0,true,&hit,&eye,5,10,true);
        CHECK(queued>repeat&&!hit&&mixer.Access(&b,queued,2,0,nullptr,nullptr,true)==1);
        mixer.RemoveOwner(&b);
        mixer.Update(10,&eye);
        CHECK(!mixer.Access(&b,queued,0)&&mixer.Access(&a,repeat,2)==1);
        CHECK(mixer.Access(&a,repeat,0)&&!mixer.Access(&a,repeat,0));
        mixer.RemoveOwner(&a);
        if(argc==4){
            const int media=mixer.Play(&a,root,argv[3],0,true,&hit,&eye,5,11,true);
            CHECK(media>queued&&!hit);
            uint64_t played{};
            for(int retry=0;!played&&retry<150;++retry){
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                mixer.Update(11,&eye);
                CHECK(mixer.Access(&a,media,2,0,nullptr,nullptr,true)==1);
                CHECK(mixer.Access(&a,media,6,0,&played,&level,true)&&level==0.f);
            }
            CHECK(played>0);
            mixer.StopAll();
            CHECK(mixer.Access(&a,media,2,0,nullptr,nullptr,true)==-1);
        }
    }
    std::puts(argc==4?"audio checks, silent XAudio2 lifecycle and worker decode passed":
              argc==3?"audio checks and silent XAudio2 lifecycle passed":"audio CPU checks passed");
    return 0;
}
