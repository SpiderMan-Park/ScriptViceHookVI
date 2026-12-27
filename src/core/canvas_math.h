// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string_view>
#include <algorithm>

namespace shvi::canvas_math {
// The host's ImGui renderer advances by exactly its requested size. A
// terminal newline ends a line but does not create a further empty line.
constexpr float height(std::string_view text,float size) {
    if(text.empty() || !(size>0.f&&size<=1.f))return 0;
    unsigned rows=0;
    bool content=false;
    for(char c:text){
        if(c=='\n'){++rows;content=false;}
        else if(c!='\r')content=true;
    }
    return size*float(rows+unsigned(content||!rows));
}
constexpr float strength(std::uint32_t tint) {
    return float(tint&255u)/128.f;
}
constexpr unsigned delay(unsigned ticks) {
    return ticks<2?100u:ticks*10u;
}
struct Layout {
    unsigned columns{1},rows{1};
    constexpr unsigned capacity() const {return columns*rows;}
};
// Keep complete frames in a bounded tile sheet. First fit, then reduce
// unused space by spreading the frames over a near-square texture.
constexpr Layout layout(unsigned w,unsigned h,unsigned count,unsigned side) {
    if(!w||!h||w>side||h>side||!count)return {0,0};
    const unsigned cols=side/w,rows=side/h;
    count=(std::min)(count,cols*rows);
    Layout result{cols,rows};
    auto best=result.capacity();
    for(unsigned x=1;x<=(std::min)(cols,count);++x){
        const auto y=(count+x-1)/x;
        if(y<=rows&&x*y<=best){result={x,y};best=x*y;}
    }
    return result;
}
struct UV { float u0,v0,u1,v1; };
constexpr UV region(Layout tiles,unsigned frame,unsigned width,unsigned height,UV crop={0,0,1,1}){
    if(!tiles.columns||!tiles.rows||!width||!height)return {};
    if(tiles.capacity()==1)return crop;
    // Sample texel centres at the tile boundary, never the next GIF frame.
    const auto x=float(frame%tiles.columns),y=float(frame/tiles.columns);
    const auto u=[&](float v){return (x+(v*(width-1)+.5f)/width)/tiles.columns;};
    const auto v=[&](float f){return (y+(f*(height-1)+.5f)/height)/tiles.rows;};
    return {u(crop.u0),v(crop.v0),u(crop.u1),v(crop.v1)};
}
// GIF loop extension is a repeat count. No extension means one play.
template<class Ends>
constexpr unsigned frameAt(const Ends& ends,unsigned plays,std::uint64_t elapsed,int frame){
    if(ends.size()<2||!ends.back())return 0;
    if(frame>=0)return unsigned(frame)%unsigned(ends.size());
    if(plays&&elapsed/ends.back()>=plays)return unsigned(ends.size()-1);
    return unsigned(std::upper_bound(ends.begin(),ends.end(),elapsed%ends.back())-ends.begin());
}
}
