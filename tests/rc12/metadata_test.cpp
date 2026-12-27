// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/image_metadata.h"
#include <cstdio>
#include <cassert>
#pragma comment(lib,"windowscodecs.lib")
using namespace shvi::image_metadata;
int main(){
    constexpr unsigned char gif[]{
        'G','I','F','8','9','a',1,0,1,0,128,0,0,0,0,0,255,255,255,
        0x21,0xf9,4,0,1,0,0,0,0x2c,0,0,0,0,1,0,1,0,0,2,2,0x44,1,0,
        0x21,0xf9,4,0,5,0,0,0,0x2c,0,0,0,0,1,0,1,0,0,2,2,0x4c,1,0,0x3b
    };
    FILE* f=nullptr;
    assert(!fopen_s(&f,"metadata.gif","wb") && f);
    assert(std::fwrite(gif,1,sizeof gif,f)==sizeof gif);
    assert(!std::fclose(f));
    Size size{};
    assert(!read(L"missing-image",4096,size)&&!read(nullptr,4096,size));
    const auto hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    assert(SUCCEEDED(hr));
    assert(read(L"metadata.gif",4096,size)&&size.width==1&&size.height==1);
    assert(size.frames==2 && size.duration==150);
    assert(read(L"metadata.gif",1,size)&&size.frames==1&&!size.duration);
    CoUninitialize();
    std::puts("PASS image header: animated GIF, 100+50 ms delays, bounded tile count, STA and missing file.");
}
