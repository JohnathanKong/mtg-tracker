#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace mtg_menu_slide {
constexpr int kWidth=360;
constexpr int64_t kDurationUs=180000;
// The first visible deck frame is already moving, not a duplicate of
// the outgoing screen. Subsequent frames use a monotonic elapsed clock.
constexpr int64_t kFirstMotionUs=36000;
struct Source { int x; bool outgoing; };
// Shift is signed destination displacement. At the edges the outgoing
// image fills the complementary space without stretching or duplication.
constexpr Source sourceAt(int x,int shift) {
    const int source=x-shift;
    return source<0 ? Source{source+kWidth,true} :
           source>=kWidth ? Source{source-kWidth,true} : Source{source,false};
}
inline void copySpan(uint16_t *dst,const uint16_t *incoming,
                     const uint16_t *outgoing,int x,int length,int shift) {
    if(length<=0) return;
    const int end=x+length;
    // Positive shift: outgoing on the left. Negative shift: outgoing on
    // the right. At most one boundary can occur in a single scanline.
    const int boundary=shift>=0?shift:kWidth+shift;
    const int split=std::clamp(boundary,x,end);
    if(split>x) {
        const auto s=sourceAt(x,shift);
        std::memcpy(dst+x,(s.outgoing?outgoing:incoming)+s.x,
                    std::size_t(split-x)*sizeof(uint16_t));
    }
    if(end>split) {
        const auto s=sourceAt(split,shift);
        std::memcpy(dst+split,(s.outgoing?outgoing:incoming)+s.x,
                    std::size_t(end-split)*sizeof(uint16_t));
    }
}
inline float progress(int64_t elapsedUs) {
    return std::clamp(float(elapsedUs)/float(kDurationUs),0.0f,1.0f);
}
inline float ease(float p) {
    p=std::clamp(p,0.0f,1.0f);
    return p*p*(3.0f-2.0f*p);
}
// A sliding overlay, NOT a push transition. The dashboard stays at
// exactly the same coordinates. Only the menu translates upward.
// Return the first covered row; rows above it are unchanged on the LCD.
inline int upwardOverlay(uint16_t *dst,const uint16_t *dashboard,
                         const uint16_t *menu,int width,int height,int moved) {
    moved=std::clamp(moved,0,height);
    const int top=height-moved;
    const std::size_t remaining=std::size_t(top)*width;
    const std::size_t entering=std::size_t(moved)*width;
    if(remaining) std::memcpy(dst,dashboard,remaining*sizeof(uint16_t));
    if(entering) std::memcpy(dst+remaining,menu,entering*sizeof(uint16_t));
    return top;
}
// LCD RAM is updated in strips, not atomically. An upward transition
// must send the entering bottom edge first, not wipe down from the top.
struct Band { int start,end; };
constexpr Band upwardBand(int end,int maxRows,int top=0) {
    return {std::max(top,end-maxRows),end};
}
inline int offset(int64_t elapsedUs,int direction) {
    if(elapsedUs>=kDurationUs) return 0;
    if(elapsedUs<=0) return direction*kWidth;
    const float eased=ease(progress(elapsedUs));
    return direction*int((1.0f-eased)*kWidth+0.5f);
}
}
