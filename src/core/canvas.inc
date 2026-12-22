// SPDX-License-Identifier: GPL-3.0-or-later
static bool drawable(std::initializer_list<float> values){
    return CanDispatch()&&std::all_of(values.begin(),values.end(),[](float v){return std::abs(v)<=16.f;});
}
SHVIX void drawLine(float x,float y,float endX,float endY,float width,uint32_t color){
    if(!drawable({x,y,endX,endY,width})||width<0||width>1)return;
    draw::Item i;i.kind=draw::Item::Kind::Line;
    i.x=x;i.y=y;i.w=endX;i.h=endY;i.scale=width;i.rgba=color;
    draw::List().AddShape(std::move(i));
}
SHVIX void drawPoly(const float* xy,int count,uint32_t color){
    if(!CanDispatch()||!xy||count<3||count>64)return;
    for(int k=0;k<count*2;k++)if(!(std::abs(xy[k])<=16))return;
    draw::Item i;i.kind=draw::Item::Kind::Polygon;
    i.points.assign(xy,xy+count*2);i.rgba=color;draw::List().AddShape(std::move(i));
}
SHVIX void clipBegin(float x,float y,float w,float h){
    if(!CanDispatch()||canvasDepth>=64)return;
    draw::Item i;i.kind=draw::Item::Kind::ClipPush;
    if(drawable({x,y,w,h})&&w>0&&h>0){i.x=x;i.y=y;i.w=w;i.h=h;}
    draw::List().AddShape(std::move(i));++canvasDepth;
}
SHVIX void clipEnd(){
    if(CanDispatch()&&canvasDepth>0)closeClip();
}
SHVIX void drawTextFont(const char* text,float x,float y,float size,uint32_t color,int align,int font){
    if(!drawable({x,y,size})||!text||size<=0||size>1||strnlen_s(text,4097)>4096)return;
    draw::Text(text,x,y,size/overlay::kTextScale,font,color,align);
}
SHVIX float getTextWidthFont(const char* text,float size,int font){
    return measureLabel(text,size,font);
}
static void* canvasOwner(void* caller){
    auto* owner=FiberScheduler::Owner();if(!owner)owner=ModuleOf(caller);
    return g&&!g->guard.Latched()&&KnownPlugin(static_cast<HMODULE>(owner))?owner:nullptr;
}
SHVIX int createTextureFromPixels(const uint32_t* bgra,int w,int h){
    try{return int(overlay::Pixels(canvasOwner(_ReturnAddress()),0,bgra,w,h));}catch(...){return 0;}
}
SHVIX int setTexturePixels(int id,const uint32_t* bgra,int w,int h){
    try{return id>0&&overlay::Pixels(canvasOwner(_ReturnAddress()),uint32_t(id),bgra,w,h)!=0;}catch(...){return 0;}
}
SHVIX int getImageInfo(int id,int* w,int* h,int* frames,int* duration){
    int width=0,height=0;
    if(id<=0||!overlay::ImageSize(uint32_t(id),width,height))return 0;
    if(w)*w=width;
    if(h)*h=height;
    if(frames)*frames=1;
    if(duration)*duration=0;
    return 1;
}
SHVIX void releaseTexture(int id){
    try{if(id>0)overlay::FreeImage(canvasOwner(_ReturnAddress()),uint32_t(id));}catch(...){}
}
SHVIX void drawImagePart(int id,float u,float v,float du,float dv,float x,float y,float w,float h,float opacity){
    if(!drawable({u,v,du,dv,x,y,w,h,opacity})||id<=0||opacity<=0||u<0||v<0||du<=0||dv<=0||
        u+du>1.0001f||v+dv>1.0001f||w<=0||h<=0||!overlay::TextureExists(id))return;
    draw::Item i;i.kind=draw::Item::Kind::Image;i.texture=uint32_t(id);
    i.x=x;i.y=y;i.w=w;i.h=h;i.u0=u;i.v0=v;i.u1=u+du;i.v1=v+dv;
    i.rgba=0xffffff00u|uint32_t(std::min(1.f,opacity)*255.f+.5f);
    draw::List().AddShape(std::move(i));
}
static const shvi_canvas_v1 canvasApi={sizeof(shvi_canvas_v1),1,0,drawLine,drawPoly,clipBegin,clipEnd,drawTextFont,
    getTextWidthFont,createTextureFromPixels,setTexturePixels,getImageInfo,releaseTexture,drawImagePart};
