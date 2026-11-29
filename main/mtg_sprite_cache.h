#pragma once
#include <algorithm>
#include <cstdint>

namespace mtg_sprite_cache {
// Store straight RGB with coverage; compose overlapping artwork/text once.
// The destination framebuffer is not part of the cache, so gold trim and
// background stay fixed even while a transparent sprite is moving.
struct Pixel { uint8_t r,g,b,a; };
inline void over(Pixel &d,uint8_t r,uint8_t g,uint8_t b,int a) {
    if(a<=0) return;
    if(a>=255 || !d.a) { d={r,g,b,uint8_t(std::min(a,255))}; return; }
    const unsigned carry=unsigned(d.a)*(255-a);
    const unsigned weight=unsigned(a)*255+carry;
    auto channel=[&](unsigned src,unsigned dst) {
        return uint8_t((src*unsigned(a)*255+dst*carry+weight/2)/weight);
    };
    d={channel(r,d.r),channel(g,d.g),channel(b,d.b),uint8_t((weight+127)/255)};
}
struct Clip { int left,top,right,bottom; }; // exclusive right/bottom
inline Clip visible(int x,int y,int w,int h,Clip limit) {
    return {std::max(x,limit.left),std::max(y,limit.top),
            std::min(x+w,limit.right),std::min(y+h,limit.bottom)};
}
}
