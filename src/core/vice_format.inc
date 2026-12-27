// SPDX-License-Identifier: GPL-3.0-or-later
// Native SHVI canvas uses normalized UVs. The public ViceHook API receives
// pixel coordinates. Resolve the owner in the entry point, not in a thunk.
SHVIX int shviVicePixels(const uint32_t* bgra,int w,int h) try {
    const auto id=image_route::Pixels(canvasOwner(_ReturnAddress()),0,bgra,w,h);
    return id?int(id):-1;
}catch(...){return -1;}
SHVIX void shviViceReleaseTexture(int id) try {
    if(id<=0)return;
    auto* owner=canvasOwner(_ReturnAddress());
    if(vice_backend_draw::active())vice_backend_draw::DropDecoded(owner,uint32_t(id));
    else overlay::DropDecoded(owner,uint32_t(id));
}catch(...){}
SHVIX BOOL shviViceImageInfo(int id,int* w,int* h,int* frames,int* duration) try {
    if(id<=0)return FALSE;
    int width{},height{};
    const bool ok=vice_backend_draw::active()
        ?vice_backend_draw::ImageSize(uint32_t(id),width,height,frames,duration)
        :overlay::HeaderSize(uint32_t(id),width,height,frames,duration);
    if(!ok)return FALSE;
    if(w)*w=width;
    if(h)*h=height;
    return TRUE;
}catch(...){return FALSE;}
#include "vice_shapes.inc"
SHVIX void shviViceImagePart(int id,float sx,float sy,float sw,float sh,float x,float y,float w,float h,float opacity) try {
    if(id<=0||!vice_shapes::coordinates({x,y,w,h})||!std::isfinite(opacity)||w<=0||opacity<=0||
       !image_route::TextureExists(uint32_t(id)))return;
    int width{},height{};
    // Enqueuing the first draw triggers the normal bounded asynchronous
    // decoder. Do not open a file synchronously on every draw call.
    if(!image_route::ImageSize(uint32_t(id),width,height,nullptr,nullptr))return;
    vice_values::Crop crop;
    if(!vice_values::region(sx,sy,sw,sh,width,height,crop))return;
    draw::Item item;
    item.kind=draw::Item::Kind::Image;item.texture=uint32_t(id);
    item.x=x;item.y=y;item.w=w;item.h=h;
    item.u0=crop.u;item.v0=crop.v;item.u1=crop.u+crop.du;item.v1=crop.v+crop.dv;
    if(!(item.u1>item.u0&&item.v1>item.v0))return;
    item.rgba=0xffffff00u|uint32_t((std::min)(1.f,opacity)*255.f+.5f);
    if(item.rgba&255u)vice_shapes::emit(_ReturnAddress(),std::move(item));
}catch(...){}
#include "vice_sdf.inc"
