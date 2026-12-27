// SPDX-License-Identifier: GPL-3.0-or-later
static bool drawable(std::initializer_list<float> values){
    return vice_layers::paint()&&std::all_of(values.begin(),values.end(),[](float v){return std::abs(v)<=16.f;});
}
SHVIX void drawLine(float x,float y,float endX,float endY,float width,uint32_t color){
    if(!drawable({x,y,endX,endY,width})||width<0||width>1)return;
    draw::Item i;i.kind=draw::Item::Kind::Line;
    i.x=x;i.y=y;i.w=endX;i.h=endY;i.scale=width;i.rgba=color;
    draw::List().AddShape(std::move(i));
}
SHVIX void drawPoly(const float* xy,int count,uint32_t color){
    if(!vice_layers::paint()||!(color&255u)||!canvas_polygon::valid(xy,count))return;
    draw::Item i;i.kind=draw::Item::Kind::Polygon;
    i.points.assign(xy,xy+count*2);i.rgba=color;draw::List().AddShape(std::move(i));
}
SHVIX void clipBegin(float x,float y,float w,float h){
    if(!vice_layers::paint())return;
    draw::Item i;i.kind=draw::Item::Kind::ClipPush;
    if(drawable({x,y,w,h})&&w>0&&h>0){i.x=x;i.y=y;i.w=w;i.h=h;}
    draw::List().AddShape(std::move(i));
}
SHVIX void clipEnd(){
    if(!vice_layers::paint())return;
    draw::Item i;i.kind=draw::Item::Kind::ClipPop;
    draw::List().AddShape(std::move(i));
}
SHVIX void drawTextFont(const char* text,float x,float y,float size,uint32_t color,int align,int font){
    if(!drawable({x,y,size})||!text||size<=0||size>1||strnlen_s(text,4097)>4096)return;
    draw::Text(text,x,y,size/overlay::kTextScale,font,color,align);
}
SHVIX float getTextWidthFont(const char* text,float size,int font){
    return measureLabel(text,size,font);
}
SHVIX float getTextHeight(const char* text,float size,int font){
    if(!text||!g||g->guard.Latched())return 0;
    const auto n=strnlen_s(text,4097);
    if(!n||n>4096||!(size>0&&size<=1))return 0;
    if(vice_backend_draw::active())return vice_backend_draw::height(text,size,font);
    const auto s=overlay::GetStatus();
    if(!s.attached||s.disabled||!s.width||size*float(s.height)<1)return 0;
    return canvas_math::height({text,n},size);
}
static void canvasGradient(float x,float y,float w,float h,uint32_t tl,uint32_t tr,uint32_t br,uint32_t bl,
                           float radius,float line){
    if(!drawable({x,y,w,h,radius,line})||w<=0||h<=0||!((tl|tr|br|bl)&255))return;
    draw::Item i;
    i.kind=draw::Item::Kind::Gradient;
    i.x=x;i.y=y;i.w=w;i.h=h;i.scale=(std::max)(0.f,radius);i.u0=(std::max)(0.f,line);
    i.rgba=tl;i.tr=tr;i.br=br;i.bl=bl;
    draw::List().AddShape(std::move(i));
}
SHVIX void drawGradient(float x,float y,float w,float h,uint32_t from,uint32_t to,int across,float radius,float line){
    canvasGradient(x,y,w,h,from,across?to:from,to,across?from:to,radius,line);
}
SHVIX void drawGradient4(float x,float y,float w,float h,uint32_t tl,uint32_t tr,uint32_t br,uint32_t bl){
    canvasGradient(x,y,w,h,tl,tr,br,bl,0,0);
}
static void* canvasOwner(void* caller){
    auto* owner=FiberScheduler::Owner();if(!owner)owner=ModuleOf(caller);
    return g&&!g->guard.Latched()&&KnownPlugin(static_cast<HMODULE>(owner))?owner:nullptr;
}
SHVIX int createTextureFromPixels(const uint32_t* bgra,int w,int h){
    try{return int(image_route::Pixels(canvasOwner(_ReturnAddress()),0,bgra,w,h));}catch(...){return 0;}
}
SHVIX int setTexturePixels(int id,const uint32_t* bgra,int w,int h){
    try{return id>0&&image_route::Pixels(canvasOwner(_ReturnAddress()),uint32_t(id),bgra,w,h)!=0;}catch(...){return 0;}
}
SHVIX int getImageInfo(int id,int* w,int* h,int* frames,int* duration){
    int width=0,height=0;
    if(id<=0||!image_route::ImageSize(uint32_t(id),width,height,frames,duration))return 0;
    if(w)*w=width;
    if(h)*h=height;
    return 1;
}
SHVIX void preloadTextures(const int* ids,int n){
    try{image_route::Preload(canvasOwner(_ReturnAddress()),ids,n);}catch(...){}
}
SHVIX void drawImageFrame(int id,int frame,float x,float y,float w,float h,float opacity){
    if(id<=0||frame<0||!drawable({x,y,w,h})||w<=0||!(opacity>0)||!std::isfinite(opacity)||
       !image_route::TextureExists(uint32_t(id)))return;
    draw::Item i;
    i.kind=draw::Item::Kind::Image;
    i.texture=uint32_t(id);i.imageFrame=frame;
    i.x=x;i.y=y;i.w=w;i.h=h;
    i.rgba=0xffffff00u|uint32_t((std::min)(1.f,opacity)*255.f+.5f);
    if(i.rgba&255u)draw::List().AddShape(std::move(i));
}
SHVIX void drawImageAdd(int id,float x,float y,float w,float h,uint32_t tint){
    if(id<=0||!drawable({x,y,w,h})||draw::List().ClipDepth()||w<=0||h<=0||!(tint&255u)||!(tint>>8)||
       !image_route::TextureExists(uint32_t(id)))return;
    draw::Item i;
    i.kind=draw::Item::Kind::ImageAdd;
    i.texture=uint32_t(id);i.x=x;i.y=y;i.w=w;i.h=h;i.rgba=tint;
    draw::List().AddShape(std::move(i));
}
SHVIX void releaseTexture(int id){
    try{if(id>0)image_route::FreeImage(canvasOwner(_ReturnAddress()),uint32_t(id));}catch(...){}
}
SHVIX void drawImagePart(int id,float u,float v,float du,float dv,float x,float y,float w,float h,float opacity){
    if(!drawable({u,v,du,dv,x,y,w,h,opacity})||id<=0||opacity<=0||u<0||v<0||du<=0||dv<=0||
        u+du>1.0001f||v+dv>1.0001f||w<=0||h<=0||!image_route::TextureExists(id))return;
    draw::Item i;i.kind=draw::Item::Kind::Image;i.texture=uint32_t(id);
    i.x=x;i.y=y;i.w=w;i.h=h;i.u0=u;i.v0=v;i.u1=u+du;i.v1=v+dv;
    i.rgba=0xffffff00u|uint32_t(std::min(1.f,opacity)*255.f+.5f);
    draw::List().AddShape(std::move(i));
}
static const shvi_canvas_v1 canvasApi={sizeof(shvi_canvas_v1),1,0,drawLine,drawPoly,clipBegin,clipEnd,drawTextFont,
    getTextWidthFont,createTextureFromPixels,setTexturePixels,getImageInfo,releaseTexture,drawImagePart};
