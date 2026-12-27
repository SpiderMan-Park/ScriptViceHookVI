// SPDX-License-Identifier: GPL-3.0-or-later
// WIC supplies a rectangle for each GIF frame. Compose its transparency and
// disposal on the logical canvas before copying the completed frame to a tile.
template<class T>struct GifObject {
    T* p=nullptr;
    ~GifObject(){SafeRelease(p);}
};
UINT GifValue(IWICMetadataQueryReader* r,const wchar_t* key,UINT fallback=0){
    PROPVARIANT v{};
    if(r&&SUCCEEDED(r->GetMetadataByName(key,&v))){
        if(v.vt==VT_UI1)fallback=v.bVal;
        else if(v.vt==VT_UI2)fallback=v.uiVal;
        else if(v.vt==VT_UI4)fallback=v.ulVal;
    }
    PropVariantClear(&v);
    return fallback;
}
UINT GifPlays(IWICMetadataQueryReader* r){
    UINT plays=1;
    PROPVARIANT name{},data{};
    if(SUCCEEDED(r->GetMetadataByName(L"/appext/application",&name))&&
       name.vt==(VT_VECTOR|VT_UI1)&&name.caub.cElems>=11&&
       (!std::memcmp(name.caub.pElems,"NETSCAPE2.0",11)||!std::memcmp(name.caub.pElems,"ANIMEXTS1.0",11))&&
       SUCCEEDED(r->GetMetadataByName(L"/appext/data",&data))&&data.vt==(VT_VECTOR|VT_UI1)&&data.caub.cElems>=4){
        const auto* b=data.caub.pElems;
        if(b[0]==3&&b[1]==1){
            const unsigned repeats=b[2]+256u*b[3];
            plays=repeats?repeats+1:0;
        }
    }
    PropVariantClear(&name);
    PropVariantClear(&data);
    return plays;
}
bool DecodeGif(IWICImagingFactory* wic,IWICBitmapDecoder* dec,UINT count,std::vector<std::uint8_t>& atlas,
               UINT& width,UINT& height,std::shared_ptr<Animation>& animation,size_t budget){
    GifObject<IWICMetadataQueryReader> meta;
    if(FAILED(dec->GetMetadataQueryReader(&meta.p)))return false;
    const auto w=GifValue(meta.p,L"/logscrdesc/Width"),h=GifValue(meta.p,L"/logscrdesc/Height");
    if(!w||!h||w>kMaxTextureSide||h>kMaxTextureSide)return false;
    const auto tiles=canvas_math::layout(w,h,(std::min)(count,4096u),kMaxTextureSide);
    width=tiles.columns*w;
    height=tiles.rows*h;
    const size_t bytes=size_t(width)*height*4;
    if(!bytes||bytes>budget)return false; // bootstrap may retry with full budget
    count=(std::min)({count,tiles.capacity(),4096u});
    auto anim=std::make_shared<Animation>();
    anim->tiles=tiles;
    anim->plays=GifPlays(meta.p);
    atlas.assign(bytes,0);
    std::vector<std::uint8_t> canvas(size_t(w)*h*4),saved,patch;
    UINT total=0;
    for(UINT i=0;i<count;++i){
        GifObject<IWICBitmapFrameDecode> frame;
        GifObject<IWICMetadataQueryReader> fields;
        GifObject<IWICFormatConverter> converter;
        if(FAILED(dec->GetFrame(i,&frame.p))||FAILED(frame.p->GetMetadataQueryReader(&fields.p)))return false;
        const auto x=GifValue(fields.p,L"/imgdesc/Left"),y=GifValue(fields.p,L"/imgdesc/Top");
        const auto disposal=GifValue(fields.p,L"/grctlext/Disposal");
        const auto ticks=GifValue(fields.p,L"/grctlext/Delay");
        if(ticks>65535)return false;
        const auto delay=canvas_math::delay(ticks);
        if(total>UINT(INT_MAX)-delay)break;
        UINT fw{},fh{};
        if(FAILED(frame.p->GetSize(&fw,&fh))||!fw||!fh||x>=w||y>=h||fw>w-x||fh>h-y||
           FAILED(wic->CreateFormatConverter(&converter.p))||
           FAILED(converter.p->Initialize(frame.p,GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,
                                          nullptr,0,WICBitmapPaletteTypeCustom)))return false;
        patch.resize(size_t(fw)*fh*4);
        if(FAILED(converter.p->CopyPixels(nullptr,fw*4,UINT(patch.size()),patch.data())))return false;
        if(disposal==3)saved=canvas;
        for(UINT row=0;row<fh;++row){
            auto* dest=canvas.data()+4u*((row+y)*w+x);
            const auto* source=patch.data()+4u*row*fw;
            for(UINT col=0;col<fw;++col)if(source[4u*col+3])
                std::memcpy(dest+4u*col,source+4u*col,4);
        }
        const auto left=(i%tiles.columns)*w,top=(i/tiles.columns)*h;
        for(UINT row=0;row<h;++row)
            std::memcpy(atlas.data()+4u*((top+row)*width+left),canvas.data()+4u*row*w,4u*w);
        anim->ends.push_back(total+=delay);
        if(disposal==3)saved.swap(canvas);
        else if(disposal==2)for(UINT row=0;row<fh;++row)
            std::memset(canvas.data()+4u*((row+y)*w+x),0,4u*fw);
    }
    if(anim->ends.empty())return false;
    animation=std::move(anim);
    return true;
}
