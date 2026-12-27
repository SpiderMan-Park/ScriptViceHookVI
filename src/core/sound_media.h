// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Optional Windows media reader. The PCM path has no Media Foundation
// dependency and works on N editions. Only the sound worker enters COM.
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <atomic>
#include <bit>
#include <vector>
#include <cstdint>
#include <cstring>
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace shvi::sound_media {
struct Reader {
    using Buffer = std::vector<BYTE>;
    static constexpr size_t limit = 128u * 1024u * 1024u;

    Reader()=default;
    Reader(const Reader&)=delete;
    Reader& operator=(const Reader&)=delete;
    ~Reader(){
        if(started)stop();
        if(readers)FreeLibrary(readers);
        if(platform)FreeLibrary(platform);
        if(com)CoUninitialize();
    }
    bool decode(const wchar_t* file,const std::atomic_bool& cancelled,
                WAVEFORMATEX& fmt,Buffer& pcm){
        using Microsoft::WRL::ComPtr;
        if(cancelled.load()||!initialize())return false;
        ComPtr<IMFByteStream> input;
        ComPtr<IMFSourceReader> source;
        ComPtr<IMFMediaType> target,actual;
        constexpr DWORD stream=static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
        if(FAILED(openFile(MF_ACCESSMODE_READ,MF_OPENMODE_FAIL_IF_NOT_EXIST,
                           MF_FILEFLAGS_NONE,file,input.GetAddressOf()))||
           FAILED(createReader(input.Get(),nullptr,source.GetAddressOf()))||
           FAILED(mediaType(target.GetAddressOf()))||
           FAILED(target->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio))||
           FAILED(target->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM))||
           FAILED(target->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16))||
           FAILED(source->SetCurrentMediaType(stream,nullptr,target.Get()))||
           FAILED(source->GetCurrentMediaType(stream,actual.GetAddressOf())))return false;
        UINT32 channels{},rate{},bits{},block{};
        if(FAILED(actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS,&channels))||
           FAILED(actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,&rate))||
           FAILED(actual->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,&bits))||
           FAILED(actual->GetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,&block))||
           (channels!=1&&channels!=2)||bits!=16||block!=2*channels||
           rate<8000||rate>192000)return false;
        fmt={WAVE_FORMAT_PCM,static_cast<WORD>(channels),rate,rate*block,static_cast<WORD>(block),16,0};
        pcm.clear();
        unsigned stalled{};
        while(!cancelled.load()){
            DWORD flags{};
            ComPtr<IMFSample> sample;
            if(FAILED(source->ReadSample(stream,0,nullptr,&flags,nullptr,sample.GetAddressOf()))||
               (flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)))return false;
            const auto before=pcm.size();
            if(sample){
                ComPtr<IMFMediaBuffer> data;
                DWORD count{};
                if(FAILED(sample->ConvertToContiguousBuffer(data.GetAddressOf()))||
                   FAILED(data->GetCurrentLength(&count))||count>limit-before)return false;
                if(count){
                    // Allocate before locking the Media Foundation buffer.
                    pcm.resize(before+count);
                    BYTE* ptr{};
                    DWORD available{};
                    if(FAILED(data->Lock(&ptr,nullptr,&available)))return false;
                    const bool ok=ptr&&available==count;
                    if(ok)std::memcpy(pcm.data()+before,ptr,count);
                    if(FAILED(data->Unlock())||!ok)return false;
                }
            }
            if(flags&MF_SOURCE_READERF_ENDOFSTREAM)return !pcm.empty()&&pcm.size()%block==0;
            if(pcm.size()!=before)stalled=0;
            else if(++stalled>128)return false;
        }
        return false;
    }
private:
    bool tried{},com{},started{};
    HMODULE platform{},readers{};
    decltype(&MFShutdown) stop{};
    decltype(&MFCreateFile) openFile{};
    decltype(&MFCreateMediaType) mediaType{};
    decltype(&MFCreateSourceReaderFromByteStream) createReader{};
    template<class F> static F resolve(HMODULE lib,const char* name) noexcept {
        return std::bit_cast<F>(GetProcAddress(lib,name));
    }
    bool initialize(){
        if(tried)return started;
        tried=true;
        com=SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
        if(!com)return false;
        platform=LoadLibraryExW(L"mfplat.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        readers=LoadLibraryExW(L"mfreadwrite.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!platform||!readers)return false;
        auto start=resolve<decltype(&MFStartup)>(platform,"MFStartup");
        stop=resolve<decltype(stop)>(platform,"MFShutdown");
        openFile=resolve<decltype(openFile)>(platform,"MFCreateFile");
        mediaType=resolve<decltype(mediaType)>(platform,"MFCreateMediaType");
        createReader=resolve<decltype(createReader)>(readers,"MFCreateSourceReaderFromByteStream");
        started=start&&stop&&openFile&&mediaType&&createReader&&SUCCEEDED(start(MF_VERSION,MFSTARTUP_LITE));
        return started;
    }
};
} // namespace shvi::sound_media
