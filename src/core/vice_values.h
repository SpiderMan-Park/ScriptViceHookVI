// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace shvi::vice_values {
// In the public contract 2/3 are individual accounts. The legacy "bank"
// and "total" getters cannot answer those queries.
constexpr int bucket(int account) noexcept { return account==0?0:account==1?2:-1; }
struct alignas(16) ReturnArea {
    std::uint64_t words[16]{};
    template<std::size_t N> std::uint64_t* assign(const std::uint64_t (&src)[N]) noexcept {
        static_assert(N<=16);
        std::copy_n(src,N,words);
        std::fill(words+N,words+16,0ull);
        return words;
    }
};
struct Crop { float u{},v{},du{},dv{}; };
inline bool region(float x,float y,float w,float h,int width,int height,Crop& out) noexcept {
    if(width<=0||height<=0||!(x>=0&&y>=0&&w>0&&h>0)||
       !(double(x)+w<=width&&double(y)+h<=height))return false;
    out={x/float(width),y/float(height),w/float(width),h/float(height)};
    return out.du>0&&out.dv>0;
}
constexpr std::uint64_t inventoryTask=0x8DD851918FCDCCA4ull;
constexpr std::array<std::uint64_t,9> grant(std::uint64_t a,std::uint64_t b,
                                           std::uint32_t id,int n,bool weapon) noexcept {
    return {a,b,0,0,id,weapon?0xffffffff00000002ull:((std::uint64_t(std::uint32_t(n))<<32)|1ull),
            0xe4df46d500000000ull,0,0};
}
constexpr bool received(bool weapon,int before,int after,bool had,bool has) noexcept {
    return (has && (weapon || !had)) || (before>=0 && after>before);
}
} // namespace shvi::vice_values
