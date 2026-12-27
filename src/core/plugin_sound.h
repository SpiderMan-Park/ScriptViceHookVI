// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <xaudio2.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>
#include <cstring>
#include <limits>
#include <mutex>
#include <memory>
#include <string>
#include <string_view>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <condition_variable>
#include <shvi/sound.h>
#include "sound_media.h"
namespace shvi {
class PluginSound {
public:
    using Point=shvi_sound_point_v1;
    struct Source {
        Point point{};
        float range{};
        float gain{};
        bool spatial()const noexcept {return range>0.f;}
        static bool finite(Point p) noexcept {
            return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
        }
        bool move(Point p) noexcept {
            if(!spatial()||!finite(p))return false;
            point=p;return true;
        }
        float heard(const Point* camera)const noexcept {
            if(!spatial())return gain;
            if(!camera||!finite(*camera))return 0.f;
            const double x=double(point.x)-camera->x;
            const double y=double(point.y)-camera->y;
            const double z=double(point.z)-camera->z;
            const double meters=std::sqrt(x*x+y*y+z*z);
            return meters<range?gain*static_cast<float>(1.-meters/range):0.f;
        }
    };
    static float volume(float gain) noexcept {return gain>0.f?(std::min)(gain,1.f):0.f;}
    static void ClearError() noexcept {lastError="";}
    static int Fail(const char* literal) noexcept {lastError=literal;return 0;}
    static int Error(char* out,int cap) noexcept {
        const auto size=std::strlen(lastError);
        if(out&&cap>0){
            auto n=(std::min)(size,size_t(cap-1));
            std::memcpy(out,lastError,n);out[n]=0;
        }
        return static_cast<int>(size);
    }
private:
    static inline thread_local const char* lastError="";
    struct Clip {
        std::vector<BYTE> bytes;
        WAVEFORMATEX fmt{};
        size_t offset{},length{};
    };
    using Sample=std::shared_ptr<const Clip>;
    struct Cached {
        void* owner;
        std::wstring file;
        Sample clip;
    };
    // Only explicit load-time requests are retained. Owner removal releases
    // the map's refs; all voices retain their data until DestroyVoice returns.
    std::vector<Cached> cache;
    Sample cached(void* owner,std::wstring_view file) const {
        for(const auto& e:cache)if(e.owner==owner&&e.file==file)return e.clip;
        return {};
    }
    struct Decode {
        std::filesystem::path root,path;
        std::atomic_bool cancel{};
        bool claimed{};
    };
    struct Track {
        void* owner{};
        int id{};
        uint32_t epoch{};
        bool loop{},direct{},failed{};
        uint64_t lastSample{};
        float lastLevel{};
        Source source{};
        std::shared_ptr<Decode> job;
        IXAudio2SourceVoice* voice{};
        Sample clip;
        UINT32 channels{};
        std::array<float,4> original{};
        bool captured{};
        void release(){
            if(job){job->cancel.store(true);job.reset();}
            if(voice){voice->DestroyVoice();voice=nullptr;}
            channels=0;captured=false;original={};
            epoch=0;loop=direct=failed=false;source={};lastSample=0;lastLevel=0;
            owner=nullptr;id=0;clip.reset();
        }
    };
    std::array<Track,16> tracks{};
    std::mutex gate;
    std::atomic_bool hasVoices{};
    std::thread worker;
    bool closing{};
    std::condition_variable wake;
    int serial{};
    IXAudio2* device{};
    IXAudio2MasteringVoice* master{};
    void shutdown(){
        if(master){master->DestroyVoice();master=nullptr;}
        if(device){device->Release();device=nullptr;}
    }
    // Both callers hold gate. Do not create a source voice until play.
    bool readyDevice(){
        if(device&&master)return true;
        // An ASI's thread may not have entered COM. Mastering voice
        // creation queries an MMDevice endpoint. Balance only our own
        // apartment reference on this thread, including already-MTA callers.
        struct ComScope {
            HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
            ~ComScope(){if(SUCCEEDED(result))CoUninitialize();}
        } com;
        if(FAILED(com.result)&&com.result!=RPC_E_CHANGED_MODE)return false;
        if(!device&&FAILED(XAudio2Create(&device,0,XAUDIO2_DEFAULT_PROCESSOR)))return false;
        if(!master&&FAILED(device->CreateMasteringVoice(&master))){shutdown();return false;}
        return true;
    }
    static bool inside(const std::filesystem::path& base,const std::filesystem::path& path){
        auto a=base.begin(),b=path.begin();
        for(;a!=base.end();++a,++b)if(b==path.end()||_wcsicmp(a->c_str(),b->c_str()))return false;
        return b!=path.end();
    }
    static bool active(Track& track){
        if(!track.voice)return false;
        XAUDIO2_VOICE_STATE state{};track.voice->GetState(&state,XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return state.BuffersQueued!=0;
    }
    // XAudio2 stores all input weights for output d at d*sourceChannels.
    // Scale the original destination rows, never a previously panned mix.
    // Keep the other side and all source-to-destination relationships intact.
    int pan(Track& track,float balance){
        if(!master||!(balance>=-1.f&&balance<=1.f)||
           (track.channels!=1&&track.channels!=2))return 0;
        XAUDIO2_VOICE_DETAILS layout{};
        master->GetVoiceDetails(&layout);
        DWORD mask{};
        if(layout.InputChannels!=2||FAILED(master->GetChannelMask(&mask))||
           mask!=(SPEAKER_FRONT_LEFT|SPEAKER_FRONT_RIGHT))return 0;
        if(!track.captured){
            if(balance==0.f)return 1;
            track.voice->GetOutputMatrix(master,track.channels,2,track.original.data());
            track.captured=true;
        }
        auto matrix=track.original;
        const float left=balance>0.f?1.f-balance:1.f;
        const float right=balance<0.f?1.f+balance:1.f;
        for(UINT32 s=0;s<track.channels;++s){
            matrix[s]*=left;
            matrix[track.channels+s]*=right;
        }
        return SUCCEEDED(track.voice->SetOutputMatrix(master,track.channels,2,matrix.data()));
    }
public:
    ~PluginSound(){
        {
            std::lock_guard lock(gate);
            closing=true;
            for(auto& track:tracks)track.release();
        }
        wake.notify_one();
        if(worker.joinable())worker.join();
        shutdown();
    }
    static bool parse(const std::vector<BYTE>& bytes,WAVEFORMATEX& fmt,size_t& offset,size_t& length){
        if(bytes.size()<44||std::memcmp(bytes.data(),"RIFF",4)||std::memcmp(bytes.data()+8,"WAVE",4))return false;
        auto get=[&](size_t at){uint32_t n=0;std::memcpy(&n,bytes.data()+at,4);return n;};
        if(get(4)!=bytes.size()-8)return false;
        fmt={};offset=length=0;
        for(size_t i=12;i+8<=bytes.size();){
            const auto* key=bytes.data()+i;
            const size_t n=get(i+4);i+=8;
            if(n>bytes.size()-i)return false;
            if(!std::memcmp(key,"fmt ",4)){
                if(n<16||fmt.wFormatTag)return false;
                std::memcpy(&fmt,bytes.data()+i,16);
            }else if(!std::memcmp(key,"data",4)){if(offset)return false;offset=i;length=n;}
            i+=n+(n&1);
        }
        return fmt.wFormatTag==WAVE_FORMAT_PCM&&(fmt.nChannels==1||fmt.nChannels==2)&&fmt.wBitsPerSample==16&&
            fmt.nSamplesPerSec>=8000&&fmt.nSamplesPerSec<=96000&&fmt.nBlockAlign==fmt.nChannels*2&&
            fmt.nAvgBytesPerSec==fmt.nBlockAlign*fmt.nSamplesPerSec&&length>0&&length%fmt.nBlockAlign==0;
    }
    bool Prepare(){
        std::lock_guard lock(gate);
        return readyDevice();
    }
private:
    static std::filesystem::path fileInRoot(const std::filesystem::path& root,
                                            const std::filesystem::path& path,bool direct){
        namespace fs=std::filesystem;
        if(root.empty()||path.empty()||path.relative_path().native().find(L':')!=std::wstring::npos)return {};
        if((path.has_root_directory()||path.has_root_name())&&
           (!direct||!path.is_absolute()||_wcsicmp(path.root_name().c_str(),root.root_name().c_str())))return {};
        if(!direct&&_wcsicmp(path.extension().c_str(),L".wav"))return {};
        if(direct){
            bool supported=false;
            for(auto ext:{L".wav",L".mp3",L".wma",L".flac",L".m4a",L".aac"})
                if(!_wcsicmp(path.extension().c_str(),ext)){supported=true;break;}
            if(!supported)return {};
        }
        auto base=fs::canonical(root);
        auto src=fs::canonical(base/path);
        if(!inside(base,src)||!fs::is_regular_file(src))return {};
        return src;
    }
    static Sample readPcm(const std::filesystem::path& src){
        namespace fs=std::filesystem;
        auto size=fs::file_size(src);if(size<44||size>4*1024*1024)return {};
        std::vector<BYTE> bytes(size);
        std::ifstream fin(src,std::ios::binary);
        if(!fin.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(size)))return {};
        WAVEFORMATEX fmt{};size_t offset=0,length=0;
        if(!parse(bytes,fmt,offset,length))return {};
        return std::make_shared<const Clip>(Clip{std::move(bytes),fmt,offset,length});
    }
    static Sample readClip(const std::filesystem::path& root,const wchar_t* file){
        auto src=fileInRoot(root,file,false);
        return src.empty()?Sample{}:readPcm(src);
    }
    static Sample decode(sound_media::Reader& reader,const Decode& task){
        if(task.cancel.load())return {};
        const auto src=fileInRoot(task.root,task.path,true);
        if(src.empty()||task.cancel.load())return {};
        if(!_wcsicmp(src.extension().c_str(),L".wav")){
            if(auto clip=readPcm(src))return clip;
        }
        Clip out;
        if(!reader.decode(src.c_str(),task.cancel,out.fmt,out.bytes))return {};
        out.length=out.bytes.size();
        return std::make_shared<const Clip>(std::move(out));
    }
    // The worker owns only file data. An owner, focus change or a reused
    // slot can cancel the job. Only the tick may commit a decoded clip.
    void decodeLoop(){
        sound_media::Reader reader;
        std::unique_lock lock(gate);
        while(!closing){
            Track* target=nullptr;
            for(auto& t:tracks)if(t.job&&!t.job->claimed){target=&t;break;}
            if(!target){wake.wait(lock);continue;}
            auto job=target->job;
            job->claimed=true;
            lock.unlock();
            Sample clip;
            try{clip=decode(reader,*job);}catch(...){}
            lock.lock();
            if(job!=target->job||job->cancel.load())continue;
            target->job.reset();
            target->clip=std::move(clip);
            target->failed=!target->clip;
        }
    }
    bool start(Track& t,const Point* camera){
        if(!t.clip||!device||FAILED(device->CreateSourceVoice(&t.voice,&t.clip->fmt)))return false;
        t.channels=t.clip->fmt.nChannels;
        XAUDIO2_BUFFER buf{};
        buf.AudioBytes=static_cast<UINT32>(t.clip->length);
        buf.pAudioData=t.clip->bytes.data()+t.clip->offset;
        buf.Flags=XAUDIO2_END_OF_STREAM;
        buf.LoopCount=t.loop?XAUDIO2_LOOP_INFINITE:0;
        if(FAILED(t.voice->SetVolume(t.source.heard(camera)))||
           FAILED(t.voice->SubmitSourceBuffer(&buf))||FAILED(t.voice->Start())){
            t.voice->DestroyVoice();t.voice=nullptr;
            return false;
        }
        return true;
    }
    static bool pending(const Track& t) noexcept {return t.job||(!t.voice&&t.clip&&!t.failed);}
    Track* reserve(){
        Track* done=nullptr;
        for(auto& t:tracks){
            if(!t.owner)return &t;
            if(!pending(t)&&!active(t)&&(!done||t.id<done->id))done=&t;
        }
        return done;
    }
    // Under gate. The serial never wraps, so delayed queries cannot land
    // on a later owner. Completed slots are reused only under pressure.
    int begin(void* owner,uint32_t epoch,Source source,bool loop,Sample clip,std::shared_ptr<Decode> task,bool direct){
        if(closing||serial==INT_MAX)return Fail("audio session closed or token limit reached");
        auto* slot=reserve();
        if(!slot)return Fail("all audio voices are busy");
        if(!readyDevice())return Fail("XAudio2 output unavailable");
        if(task&&!worker.joinable()){
            try{worker=std::thread([this]{decodeLoop();});}
            catch(...){return Fail("cannot start audio decoder");}
        }
        auto& t=*slot;
        t.release();
        t.owner=owner;t.epoch=epoch;t.source=source;t.loop=loop;t.direct=direct;
        t.clip=std::move(clip);t.job=std::move(task);
        if(t.job)wake.notify_one();
        else if(!start(t,nullptr)){t.release();return Fail("XAudio2 refused clip");}
        hasVoices.store(true);
        return t.id=++serial;
    }
public:
    bool Preload(void* owner,const std::filesystem::path& root,const wchar_t* file){
        if(!owner||!file||!*file||wcsnlen_s(file,1024)>=1024)return false;
        const std::wstring key(file);
        {
            std::lock_guard lock(gate);
            if(cached(owner,key))return true;
            if(cache.size()>=64)return false;
        }
        auto clip=readClip(root,key.c_str());
        if(!clip)return false;
        std::lock_guard lock(gate);
        if(cached(owner,key))return true;
        size_t total=clip->bytes.size();
        for(const auto& e:cache)total+=e.clip->bytes.size();
        if(cache.size()>=64 || total>32u*1024*1024)return false;
        cache.push_back({owner,key,std::move(clip)});
        return true;
    }
    int Play(void* owner,const std::filesystem::path& root,const wchar_t* file,float gain,bool loop,bool* hit=nullptr,
             const Point* point=nullptr,float range=0.f,uint32_t epoch=0,bool direct=false){
        ClearError();
        if(hit)*hit=false;
        if(!owner||!file||!*file||wcsnlen_s(file,1024)>=1024)return Fail("empty or invalid audio path");
        if(direct)gain=volume(gain);
        if(!(gain>=0.f&&gain<=1.f))return Fail("volume outside [0,1]");
        if(point&&(!Source::finite(*point)||!(range>0.f&&std::isfinite(range))))return Fail("invalid position or range");
        Source source{point?*point:Point{},point?range:0.f,gain};
        std::unique_lock lock(gate);
        auto clip=cached(owner,file);
        if(hit)*hit=bool(clip);
        std::shared_ptr<Decode> task;
        if(!clip){
            lock.unlock();
            try{
                if(direct){
                    auto path=fileInRoot(root,file,true);
                    if(path.empty())return Fail("expected a supported local sound in the plugin directory");
                    task=std::make_shared<Decode>();
                    task->root=root;
                    task->path=std::move(path);
                }else{
                    clip=readClip(root,file);
                    if(!clip)return Fail("expected a local PCM16 mono or stereo WAV");
                }
            }catch(...){return Fail("audio file unavailable");}
            lock.lock();
        }
        return begin(owner,epoch,source,loop,std::move(clip),std::move(task),direct);
    }
    // SHVI keeps its original boolean query. The ViceHook export identifies
    // a missing token separately from a token that has ended or failed.
    int Access(void* owner,int id,int op,float gain=0,uint64_t* position=nullptr,float* level=nullptr,
               bool direct=false,const Point* point=nullptr){
        const int missing=(direct&&op==2)?-1:0;
        if(!owner||id<=0)return missing;
        std::lock_guard lock(gate);
        for(auto& t:tracks)if(t.id==id&&t.owner==owner){
            if(op==0){t.release();return 1;}
            const bool playing=pending(t)||active(t);
            if(!direct&&!playing){t.release();return 0;}
            if(op==2&&!position&&!level)return playing?1:0;
            if(op==5)return point&&t.source.move(*point);
            if(op==1){
                if(direct)gain=volume(gain);
                if(!(gain>=0&&gain<=1))return 0;
                if(!t.source.spatial()&&t.voice&&FAILED(t.voice->SetVolume(gain)))return 0;
                t.source.gain=gain;
                return 1;
            }
            if(op==6||op==2){
                XAUDIO2_VOICE_STATE status{};
                if(t.voice)t.voice->GetState(&status);
                if(position)*position=t.voice?status.SamplesPlayed:t.lastSample;
                if(level){
                    if(t.voice)t.voice->GetVolume(level);
                    else *level=t.source.spatial()?t.lastLevel:t.source.gain;
                }
                return 1;
            }
            if(!t.voice)return 0;
            if(op==3)return pan(t,gain);
            if(op==4)return gain>=.5f&&gain<=2.f&&SUCCEEDED(t.voice->SetFrequencyRatio(gain));
            return 0;
        }
        return missing;
    }
    bool NeedsTick()const noexcept {return hasVoices.load();}
    bool NeedsListener(){
        std::lock_guard lock(gate);
        for(auto& t:tracks)if(t.source.spatial()&&(pending(t)||active(t)))return true;
        return false;
    }
    void Update(uint32_t epoch,const Point* listener){
        std::lock_guard lock(gate);
        bool busy=false;
        for(auto& t:tracks){
            if(!t.owner)continue;
            if(!epoch||(t.epoch&&t.epoch!=epoch)){t.release();continue;}
            if(t.job){busy=true;continue;}
            if(t.failed)continue;
            if(!t.voice&&t.clip){
                if(!start(t,listener)){
                    t.failed=true;t.clip.reset();continue;
                }
            }
            if(!active(t)){
                if(!t.direct){t.release();continue;}
                if(t.voice){
                    // A completed direct id can still be queried until its
                    // slot is reused. Never keep its decoded PCM around.
                    XAUDIO2_VOICE_STATE status{};t.voice->GetState(&status);
                    t.lastSample=status.SamplesPlayed;t.voice->GetVolume(&t.lastLevel);
                    t.voice->DestroyVoice();t.voice=nullptr;t.clip.reset();
                }
                continue;
            }
            busy=true;
            if(t.source.spatial()&&FAILED(t.voice->SetVolume(t.source.heard(listener))))t.release();
        }
        hasVoices.store(busy);
    }
    void StopAll(){
        std::lock_guard lock(gate);
        for(auto& t:tracks)t.release();
        hasVoices.store(false);
    }
    void RemoveOwner(void* owner){
        std::lock_guard lock(gate);
        bool retained=false;
        for(auto& t:tracks)if(t.owner==owner)t.release();else if(t.owner)retained=true;
        std::erase_if(cache,[&](const auto& e){return e.owner==owner;});
        if(!retained)shutdown();
    }
};
}
