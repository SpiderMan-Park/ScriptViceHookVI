// SPDX-License-Identifier: GPL-3.0-or-later
// The public drawing API accepts worker submissions. The original SHVI
// functions retain their script-only contract. Copy all arguments before
// returning to the caller, and never ask the renderer to call a plugin.
namespace vice_shapes {
using Item=draw::Item;
using K=Item::Kind;
static bool coordinates(std::initializer_list<float> args){
    return std::all_of(args.begin(),args.end(),[](float f){return std::abs(f)<=1.e6f;});
}
static void emit(void* caller,Item&& item){
    vice_layers::post(canvasOwner(caller),std::move(item));
}
static bool vertices(const float* input,int count,float* copy) noexcept {
    if(!input||count<3||count>canvas_polygon::limit)return false;
    __try{std::memcpy(copy,input,sizeof(float)*size_t(count)*2);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return canvas_polygon::valid(copy,count);
}
static void image(void* caller,int texture,int frame,float x,float y,float w,float h,
                  uint32_t tint,bool add=false){
    if(texture<=0||!(tint&255u)||w<=0||!coordinates({x,y,w,h})||
       (add&&(h<=0||!(tint>>8)))||!image_route::TextureExists(uint32_t(texture)))return;
    Item item;
    item.kind=add?K::ImageAdd:K::Image;item.texture=uint32_t(texture);item.imageFrame=frame;
    item.x=x;item.y=y;item.w=w;item.h=h;item.rgba=tint;
    emit(caller,std::move(item));
}
static uint32_t opacity(float strength){
    return strength>0&&std::isfinite(strength)?
        (0xffffff00u|uint32_t((std::min)(strength,1.f)*255.f+.5f)):0u;
}
}
SHVIX void shviViceDrawImage(int tex,float x,float y,float w,float h,float a) try{
    vice_shapes::image(_ReturnAddress(),tex,-1,x,y,w,h,vice_shapes::opacity(a));
}catch(...){}
SHVIX void shviViceDrawImageFrame(int tex,int frame,float x,float y,float w,float h,float a) try{
    if(frame>=0)vice_shapes::image(_ReturnAddress(),tex,frame,x,y,w,h,vice_shapes::opacity(a));
}catch(...){}
SHVIX void shviViceDrawImageAdd(int tex,float x,float y,float w,float h,uint32_t tint) try{
    vice_shapes::image(_ReturnAddress(),tex,-1,x,y,w,h,tint,true);
}catch(...){}
SHVIX void shviViceDrawRect(float x,float y,float w,float h,uint32_t rgba) try{
    if(!(rgba&255u)||w<=0||h<=0||!vice_shapes::coordinates({x,y,w,h}))return;
    draw::Item item;
    item.kind=draw::Item::Kind::Rect;item.x=x;item.y=y;item.w=w;item.h=h;item.rgba=rgba;
    vice_shapes::emit(_ReturnAddress(),std::move(item));
}catch(...){}
SHVIX void shviViceDrawGradient(float x,float y,float w,float h,uint32_t from,uint32_t to,
                                int across,float radius,float line) try{
    if(!((from|to)&255u)||w<=0||h<=0||!vice_shapes::coordinates({x,y,w,h,radius,line}))return;
    draw::Item item;
    item.kind=draw::Item::Kind::Gradient;item.x=x;item.y=y;item.w=w;item.h=h;
    item.rgba=from;item.tr=across?to:from;item.br=to;item.bl=across?from:to;
    item.scale=(std::max)(0.f,radius);item.u0=(std::max)(0.f,line);
    vice_shapes::emit(_ReturnAddress(),std::move(item));
}catch(...){}
SHVIX void shviViceDrawLine(float x,float y,float ex,float ey,float width,uint32_t color) try{
    if(!(color&255u)||width<0||!vice_shapes::coordinates({x,y,ex,ey,width}))return;
    draw::Item item;
    item.kind=draw::Item::Kind::Line;item.x=x;item.y=y;item.w=ex;item.h=ey;item.rgba=color;item.scale=width;
    vice_shapes::emit(_ReturnAddress(),std::move(item));
}catch(...){}
SHVIX void shviViceDrawPoly(const float* xy,int count,uint32_t color) try{
    float coords[2*canvas_polygon::limit];
    if(!(color&255u)||!vice_shapes::vertices(xy,count,coords))return;
    draw::Item item;
    item.kind=draw::Item::Kind::Polygon;item.points.assign(coords,coords+2*count);item.rgba=color;
    vice_shapes::emit(_ReturnAddress(),std::move(item));
}catch(...){}
SHVIX void shviViceClipBegin(float x,float y,float w,float h) try{
    draw::Item item;
    item.kind=draw::Item::Kind::ClipPush;
    if(!vice_shapes::coordinates({x,y,w,h})){
        // An invalid clip consumes its own end but leaves the parent intact.
        item.w=item.h=1.f;
        item.scale=-1.f;
    }else{
        item.x=x;item.y=y;item.w=(std::max)(0.f,w);item.h=(std::max)(0.f,h);
    }
    vice_shapes::emit(_ReturnAddress(),std::move(item));
}catch(...){}
SHVIX void shviViceClipEnd() try{
    draw::Item item;
    item.kind=draw::Item::Kind::ClipPop;
    vice_shapes::emit(_ReturnAddress(),std::move(item));
}catch(...){}
