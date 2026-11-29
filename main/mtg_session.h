#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
namespace mtg_session {
constexpr int64_t kDimAfterUs=180000000;
constexpr unsigned kBrightDuty=210;
constexpr unsigned kDimDuty=53;
constexpr bool dimmed(int64_t now,int64_t lastInput) {
    return now>=lastInput && now-lastInput>=kDimAfterUs;
}
constexpr uint32_t elapsedSeconds(uint32_t saved,int64_t started,int64_t now) {
    const uint64_t extra=started>0 && now>=started?uint64_t(now-started)/1000000u:0;
    return static_cast<uint32_t>(std::min<uint64_t>(uint64_t(saved)+extra,
        std::numeric_limits<uint32_t>::max()));
}
constexpr bool lost(int life,int poison,const int *damage,int count) {
    if(life<=0 || poison>=10) return true;
    for(int i=0;i<count;++i) if(damage[i]>=21) return true;
    return false;
}
// Restrict recoloring to the gold rim of the original transparent chrome.
// Never tint the commander artwork or the gold interior ornaments.
constexpr bool rimGold(int x,int y,uint8_t r,uint8_t g,uint8_t b) {
    const int dx=2*x-359,dy=2*y-359;
    return dx*dx+dy*dy>=328*328 && r>=g && g>=b && int(r)-b>=8;
}
struct RGB {uint8_t r,g,b;};
constexpr RGB redGold(uint8_t r,uint8_t g,uint8_t b) {
    // Retain the original intensity gradients with a saturated red tint.
    return {r,static_cast<uint8_t>(g/4),static_cast<uint8_t>(b/3)};
}
}
