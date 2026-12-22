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
namespace shvi {
class PluginSound {
    struct Track {
        void* owner{};
        int id{};
        IXAudio2SourceVoice* voice{};
        std::vector<BYTE> samples;
        void release(){
            if(voice){voice->DestroyVoice();voice=nullptr;}
            owner=nullptr;id=0;std::vector<BYTE>().swap(samples);
        }
    };
    std::array<Track,16> tracks{};
    std::mutex gate;
    int serial{};
    IXAudio2* device{};
    IXAudio2MasteringVoice* master{};
    void shutdown(){
        if(master){master->DestroyVoice();master=nullptr;}
        if(device){device->Release();device=nullptr;}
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
public:
    ~PluginSound(){for(auto& track:tracks)track.release();shutdown();}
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
    int Play(void* owner,const std::filesystem::path& root,const wchar_t* file,float gain,bool loop){
        if(!owner||!file||!*file||wcsnlen_s(file,1024)>=1024||!(gain>=0&&gain<=1))return 0;
        namespace fs=std::filesystem;
        fs::path path(file);
        if(root.empty()||path.has_root_directory()||path.has_root_name()||path.native().find(L':')!=std::wstring::npos||
           _wcsicmp(path.extension().c_str(),L".wav"))return 0;
        auto base=fs::canonical(root);
        auto src=fs::canonical(base/path);
        if(!inside(base,src)||!fs::is_regular_file(src))return 0;
        auto size=fs::file_size(src);if(size<44||size>4*1024*1024)return 0;
        std::vector<BYTE> bytes(size);
        std::ifstream fin(src,std::ios::binary);
        if(!fin.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(size)))return 0;
        WAVEFORMATEX fmt{};size_t offset=0,length=0;
        if(!parse(bytes,fmt,offset,length))return 0;
        std::lock_guard lock(gate);
        if(serial==INT_MAX)return 0;
        for(auto& t:tracks){
            if(active(t))continue;
            t.release();
            if(!device&&FAILED(XAudio2Create(&device,0,XAUDIO2_DEFAULT_PROCESSOR)))return 0;
            if(!master&&FAILED(device->CreateMasteringVoice(&master))){shutdown();return 0;}
            if(FAILED(device->CreateSourceVoice(&t.voice,&fmt)))return 0;
            t.samples=std::move(bytes);
            XAUDIO2_BUFFER buf{};buf.AudioBytes=UINT32(length);buf.pAudioData=t.samples.data()+offset;
            buf.Flags=XAUDIO2_END_OF_STREAM;buf.LoopCount=loop?XAUDIO2_LOOP_INFINITE:0;
            if(FAILED(t.voice->SetVolume(gain))||FAILED(t.voice->SubmitSourceBuffer(&buf))||
               FAILED(t.voice->Start())){t.release();return 0;}
            t.owner=owner;return t.id=++serial;
        }
        return 0;
    }
    int Access(void* owner,int id,int op,float gain=0,uint64_t* position=nullptr,float* level=nullptr){
        if(!owner||id<=0)return 0;
        std::lock_guard lock(gate);
        for(auto& t:tracks)if(t.id==id&&t.owner==owner&&t.voice){
            if(op==0){t.release();return 1;}
            if(!active(t)){t.release();return 0;}
            if(op==1)return gain>=0&&gain<=1&&SUCCEEDED(t.voice->SetVolume(gain));
            XAUDIO2_VOICE_STATE status{};t.voice->GetState(&status);
            if(position)*position=status.SamplesPlayed;
            if(level)t.voice->GetVolume(level);
            return 1;
        }
        return 0;
    }
    void RemoveOwner(void* owner){
        std::lock_guard lock(gate);
        bool retained=false;
        for(auto& t:tracks)if(t.owner==owner)t.release();else if(t.voice)retained=true;
        if(!retained)shutdown();
    }
};
}
