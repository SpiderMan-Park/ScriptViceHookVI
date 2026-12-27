// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "canvas_math.h"
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <algorithm>
#include <climits>

// Read dimensions only on an explicit metadata request, never from Present.
// Keep WIC resources and apartment state private to the requesting thread.
namespace shvi::image_metadata {
struct Size { int width{}, height{}, frames{}, duration{}; };
struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}
};
template<typename T> struct Slot {
    T* p{};
    Slot()=default;
    Slot(const Slot&)=delete;
    Slot& operator=(const Slot&)=delete;
    ~Slot(){if(p)p->Release();}
};
inline UINT field(IWICMetadataQueryReader* m,const wchar_t* key){
    PROPVARIANT v{};
    UINT result{};
    if(m && SUCCEEDED(m->GetMetadataByName(key,&v))){
        if(v.vt==VT_UI1)result=v.bVal;
        else if(v.vt==VT_UI2)result=v.uiVal;
        else if(v.vt==VT_UI4)result=v.ulVal;
    }
    PropVariantClear(&v);
    return result;
}
inline bool read(const wchar_t* path,UINT limit,Size& size) noexcept {
    if(!path||!*path||!limit)return false;
    Apartment ap;
    if(FAILED(ap.hr)&&ap.hr!=RPC_E_CHANGED_MODE)return false;
    Slot<IWICImagingFactory> factory;
    Slot<IWICBitmapDecoder> dec;
    GUID format{};
    UINT count{},width{},height{};
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(&factory.p)))||
       FAILED(factory.p->CreateDecoderFromFilename(path,nullptr,GENERIC_READ,
                           WICDecodeMetadataCacheOnDemand,&dec.p))||
       FAILED(dec.p->GetContainerFormat(&format))||
       FAILED(dec.p->GetFrameCount(&count))||!count)return false;
    int duration{};
    UINT kept=1;
    if(count>1 && IsEqualGUID(format,GUID_ContainerFormatGif)){
        Slot<IWICMetadataQueryReader> meta;
        if(FAILED(dec.p->GetMetadataQueryReader(&meta.p)))return false;
        width=field(meta.p,L"/logscrdesc/Width");
        height=field(meta.p,L"/logscrdesc/Height");
        if(!width||!height||width>limit||height>limit)return false;
        const auto layout=canvas_math::layout(width,height,(std::min)(count,4096u),limit);
        kept=(std::min)({count,layout.capacity(),4096u});
        if(!kept)return false;
        for(UINT i=0;i<kept;++i){
            Slot<IWICBitmapFrameDecode> frame;
            Slot<IWICMetadataQueryReader> fields;
            if(FAILED(dec.p->GetFrame(i,&frame.p))||
               FAILED(frame.p->GetMetadataQueryReader(&fields.p)))return false;
            const UINT ticks=field(fields.p,L"/grctlext/Delay");
            if(ticks>65535)return false;
            const UINT delay=canvas_math::delay(ticks);
            if(delay>UINT(INT_MAX-duration)){kept=i;break;}
            duration+=int(delay);
        }
    }else{
        Slot<IWICBitmapFrameDecode> frame;
        if(FAILED(dec.p->GetFrame(0,&frame.p))||FAILED(frame.p->GetSize(&width,&height))||
           !width||!height||width>limit||height>limit)return false;
    }
    size={int(width),int(height),int(kept),kept>1?duration:0};
    return true;
}
} // namespace shvi::image_metadata
