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
// Compose an upward screen transition from immutable cached frames.
// moved=0 shows the dashboard; moved=height shows the menu. No pixels
// from outside either screen can enter the destination buffer.
inline void upward(uint16_t *dst,const uint16_t *outgoing,
                   const uint16_t *incoming,int width,int height,int moved) {
    moved=std::clamp(moved,0,height);
    const std::size_t remaining=std::size_t(height-moved)*width;
    const std::size_t entering=std::size_t(moved)*width;
    if(remaining) std::memcpy(dst,outgoing+std::size_t(moved)*width,
                             remaining*sizeof(uint16_t));
    if(entering) std::memcpy(dst+remaining,incoming,entering*sizeof(uint16_t));
}
// LCD RAM is updated in strips, not atomically. An upward transition
// must send the entering bottom edge first, not wipe down from the top.
struct Band { int start,end; };
constexpr Band upwardBand(int end,int maxRows) {
    return {std::max(0,end-maxRows),end};
}
inline int offset(int64_t elapsedUs,int direction) {
    if(elapsedUs>=kDurationUs) return 0;
    if(elapsedUs<=0) return direction*kWidth;
    const float eased=ease(progress(elapsedUs));
    return direction*int((1.0f-eased)*kWidth+0.5f);
}
}
